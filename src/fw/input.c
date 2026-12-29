// Player input (see input.h).

#include "input.h"

#include <string.h>

#include "hardware/gpio.h"
#include "host/usbh.h"
#include "host/usbh_pvt.h"
#include "pico/time.h"
#include "pio_usb.h"
#include "tusb.h"

#define PIN_USB_DP   1
#define PIN_USB_VBUS 11          // powers the on-board hub and its ports
#define PIN_BTN1     0
#define PIN_BTN2     4
#define PIN_BTN3     5

#define REPOLL_US 100000         // a failing device is polled again after this

// --- events ---

#define NEV 8
static input_event_t events[NEV];
static volatile unsigned ev_head, ev_tail;

static void push_event(uint8_t daddr, uint8_t kind, uint8_t mounted) {
	input_event_t e = {.daddr = daddr, .kind = kind, .mounted = mounted};
	tuh_vid_pid_get(daddr, &e.vid, &e.pid);
	if (ev_head - ev_tail < NEV)
		events[ev_head++ % NEV] = e;
}

bool input_poll_event(input_event_t *e) {
	if (ev_tail == ev_head)
		return false;
	*e = events[ev_tail++ % NEV];
	return true;
}

// --- XInput class driver ---

typedef struct {
	uint8_t daddr, itf, ep_in, ep_out;
	bool used, armed, paused;
	uint8_t fails;
	uint64_t repoll_at;
	uint32_t state;
	uint8_t in[32];
	uint8_t out[8];
} xinput_t;

static xinput_t xin[2];

static xinput_t *xin_find(uint8_t daddr, uint8_t ep) {
	for (int i = 0; i < 2; i++)
		if (xin[i].used && xin[i].daddr == daddr && (ep == 0 || xin[i].ep_in == ep || xin[i].ep_out == ep))
			return &xin[i];
	return NULL;
}

static bool xin_arm(xinput_t *x) {
	if (!usbh_edpt_claim(x->daddr, x->ep_in))
		return false;
	if (!usbh_edpt_xfer(x->daddr, x->ep_in, x->in, sizeof x->in)) {
		usbh_edpt_release(x->daddr, x->ep_in);
		return false;
	}
	x->armed = true;
	return true;
}

static bool xin_init(void) {
	memset(xin, 0, sizeof xin);
	return true;
}

static bool xin_deinit(void) {
	return true;
}

static uint16_t xin_open(uint8_t rhport, uint8_t daddr, const tusb_desc_interface_t *d, uint16_t max_len) {
	(void)rhport;
	if (d->bInterfaceClass != 0xff || d->bInterfaceSubClass != 0x5d || d->bInterfaceProtocol != 0x01)
		return 0;
	xinput_t *x = NULL;
	for (int i = 0; i < 2; i++)
		if (!xin[i].used)
			x = &xin[i];
	if (!x)
		return 0;
	memset(x, 0, sizeof *x);
	const uint8_t *p = (const uint8_t *)d, *end = p + max_len;
	uint16_t len = d->bLength;
	p += d->bLength;
	while (p < end && p[0] && p[1] != TUSB_DESC_INTERFACE && p[1] != TUSB_DESC_INTERFACE_ASSOCIATION) {
		if (p[1] == TUSB_DESC_ENDPOINT) {
			const tusb_desc_endpoint_t *ep = (const tusb_desc_endpoint_t *)p;
			if (ep->bmAttributes.xfer == TUSB_XFER_INTERRUPT) {
				if (tu_edpt_dir(ep->bEndpointAddress) == TUSB_DIR_IN) {
					if (!x->ep_in && tuh_edpt_open(daddr, ep))
						x->ep_in = ep->bEndpointAddress;
				} else if (!x->ep_out && tuh_edpt_open(daddr, ep)) {
					x->ep_out = ep->bEndpointAddress;
				}
			}
		}
		len = (uint16_t)(len + p[0]);
		p += p[0];
	}
	if (!x->ep_in)
		return 0;
	x->daddr = daddr;
	x->itf = d->bInterfaceNumber;
	x->used = true;
	return len;
}

static bool xin_set_config(uint8_t daddr, uint8_t itf) {
	xinput_t *x = NULL;
	for (int i = 0; i < 2; i++)
		if (xin[i].used && xin[i].daddr == daddr && xin[i].itf == itf)
			x = &xin[i];
	usbh_driver_set_config_complete(daddr, itf);
	if (!x)
		return false;
	if (x->ep_out && usbh_edpt_claim(daddr, x->ep_out)) {
		// LED ring: player 1
		x->out[0] = 0x01;
		x->out[1] = 0x03;
		x->out[2] = 0x06;
		if (!usbh_edpt_xfer(daddr, x->ep_out, x->out, 3))
			usbh_edpt_release(daddr, x->ep_out);
	}
	push_event(daddr, 1, 1);
	return xin_arm(x);
}

static uint32_t xin_decode(const uint8_t *r) {
	uint16_t b = (uint16_t)(r[2] | (r[3] << 8));
	int16_t lx = (int16_t)(r[6] | (r[7] << 8)), ly = (int16_t)(r[8] | (r[9] << 8));
	uint32_t s = 0;
	if ((b & 0x0001) || ly > 12000) s |= IN_UP;
	if ((b & 0x0002) || ly < -12000) s |= IN_DOWN;
	if ((b & 0x0004) || lx < -12000) s |= IN_LEFT;
	if ((b & 0x0008) || lx > 12000) s |= IN_RIGHT;
	if (b & 0x0010) s |= IN_START1;                 // Start
	if (b & 0x0020) s |= IN_COIN1;                  // Back
	if (b & (0x1000 | 0x4000)) s |= IN_FIRE;        // A, X
	if (b & (0x2000 | 0x8000)) s |= IN_B2;          // B, Y
	if (b & 0x0100) s |= IN_COIN1;                  // LB
	if (b & 0x0200) s |= IN_START1;                 // RB
	if (r[4] > 100) s |= IN_FIRE;                   // triggers
	if (r[5] > 100) s |= IN_FIRE;
	return s;
}

static bool xin_xfer_cb(uint8_t daddr, uint8_t ep, xfer_result_t result, uint32_t n) {
	xinput_t *x = xin_find(daddr, ep);
	if (!x)
		return false;
	if (ep == x->ep_out) {
		return true;
	}
	x->armed = false;
	if (result != XFER_RESULT_SUCCESS) {
		if (++x->fails >= 3) {
			x->paused = true;
			x->repoll_at = time_us_64() + REPOLL_US;
			return true;
		}
	} else {
		x->fails = 0;
		x->paused = false;
		if (n >= 14 && x->in[0] == 0x00 && x->in[1] >= 0x14)
			x->state = xin_decode(x->in);
	}
	xin_arm(x);
	return true;
}

static void xin_close(uint8_t daddr) {
	for (int i = 0; i < 2; i++)
		if (xin[i].used && xin[i].daddr == daddr) {
			push_event(daddr, 1, 0);
			memset(&xin[i], 0, sizeof xin[i]);
		}
}

static const usbh_class_driver_t xin_driver = {
	.name = "XINPUT",
	.init = xin_init,
	.deinit = xin_deinit,
	.open = xin_open,
	.set_config = xin_set_config,
	.xfer_cb = xin_xfer_cb,
	.close = xin_close,
};

usbh_class_driver_t const *usbh_app_driver_get_cb(uint8_t *count) {
	*count = 1;
	return &xin_driver;
}

// --- HID keyboards ---

typedef struct {
	uint8_t daddr, inst;
	bool used, keyboard, paused;
	uint8_t empties;
	uint64_t repoll_at;
	uint32_t state;
} hid_t;

static hid_t hid[CFG_TUH_HID];

static hid_t *hid_find(uint8_t daddr, uint8_t inst) {
	for (int i = 0; i < CFG_TUH_HID; i++)
		if (hid[i].used && hid[i].daddr == daddr && hid[i].inst == inst)
			return &hid[i];
	return NULL;
}

void tuh_hid_mount_cb(uint8_t daddr, uint8_t inst, const uint8_t *desc, uint16_t len) {
	(void)desc;
	(void)len;
	hid_t *h = NULL;
	for (int i = 0; i < CFG_TUH_HID; i++)
		if (!hid[i].used)
			h = &hid[i];
	if (!h)
		return;
	memset(h, 0, sizeof *h);
	h->used = true;
	h->daddr = daddr;
	h->inst = inst;
	h->keyboard = tuh_hid_interface_protocol(daddr, inst) == HID_ITF_PROTOCOL_KEYBOARD;
	push_event(daddr, h->keyboard ? 2 : 3, 1);
	if (h->keyboard)
		tuh_hid_receive_report(daddr, inst);
}

void tuh_hid_umount_cb(uint8_t daddr, uint8_t inst) {
	hid_t *h = hid_find(daddr, inst);
	if (h) {
		push_event(daddr, h->keyboard ? 2 : 3, 0);
		memset(h, 0, sizeof *h);
	}
}

static uint32_t key_decode(const uint8_t *r, uint16_t len) {
	uint32_t s = 0;
	if (len < 3)
		return 0;
	uint8_t mod = r[0];
	if (mod & 0x11) s |= IN_FIRE;                   // Ctrl
	if (mod & 0x44) s |= IN_B2;                     // Alt
	for (int i = 2; i < len && i < 8; i++) {
		switch (r[i]) {
		case 0x52: s |= IN_UP; break;
		case 0x51: s |= IN_DOWN; break;
		case 0x50: s |= IN_LEFT; break;
		case 0x4f: s |= IN_RIGHT; break;
		case 0x2c: case 0x1d: s |= IN_FIRE; break;  // Space, Z
		case 0x1b: s |= IN_B2; break;               // X
		case 0x22: s |= IN_COIN1; break;            // 5
		case 0x23: s |= IN_COIN2; break;            // 6
		case 0x1e: s |= IN_START1; break;           // 1
		case 0x1f: s |= IN_START2; break;           // 2
		case 0x26: s |= IN_SERVICE; break;          // 9
		case 0x3b: s |= IN_TEST; break;             // F2
		default: break;
		}
	}
	return s;
}

void tuh_hid_report_received_cb(uint8_t daddr, uint8_t inst, const uint8_t *report, uint16_t len) {
	hid_t *h = hid_find(daddr, inst);
	if (!h)
		return;
	if (len == 0) {
		// TinyUSB passes failed polls on as empty reports (goomy_bare's hid_guard)
		if (++h->empties >= 3) {
			h->paused = true;
			h->repoll_at = time_us_64() + REPOLL_US;
			return;
		}
	} else {
		h->empties = 0;
		h->paused = false;
		if (h->keyboard)
			h->state = key_decode(report, len);
	}
	tuh_hid_receive_report(daddr, inst);
}

// --- all sources ---

bool input_init(void) {
	const uint pins[3] = {PIN_BTN1, PIN_BTN2, PIN_BTN3};
	for (int i = 0; i < 3; i++) {
		gpio_init(pins[i]);
		gpio_set_dir(pins[i], GPIO_IN);
		gpio_pull_up(pins[i]);
	}
	gpio_init(PIN_USB_VBUS);
	gpio_set_dir(PIN_USB_VBUS, GPIO_OUT);
	gpio_put(PIN_USB_VBUS, 1);
	pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
	cfg.pin_dp = PIN_USB_DP;
	tuh_configure(BOARD_TUH_RHPORT, TUH_CFGID_RPI_PIO_USB_CONFIGURATION, &cfg);
	tusb_rhport_init_t host = {.role = TUSB_ROLE_HOST, .speed = TUSB_SPEED_FULL};
	return tusb_init(BOARD_TUH_RHPORT, &host);
}

void input_task(void) {
	tuh_task();
	uint64_t now = time_us_64();
	for (int i = 0; i < 2; i++) {
		xinput_t *x = &xin[i];
		if (x->used && x->paused && !x->armed && now >= x->repoll_at) {
			x->repoll_at = now + REPOLL_US;
			xin_arm(x);
		}
	}
	for (int i = 0; i < CFG_TUH_HID; i++) {
		hid_t *h = &hid[i];
		if (h->used && h->paused && now >= h->repoll_at && tuh_hid_mounted(h->daddr, h->inst)) {
			h->repoll_at = now + REPOLL_US;
			tuh_hid_receive_report(h->daddr, h->inst);
		}
	}
}

uint32_t input_state(void) {
	uint32_t s = 0;
	for (int i = 0; i < 2; i++)
		if (xin[i].used)
			s |= xin[i].state;
	for (int i = 0; i < CFG_TUH_HID; i++)
		if (hid[i].used)
			s |= hid[i].state;
	if (!gpio_get(PIN_BTN1)) s |= IN_COIN1;
	if (!gpio_get(PIN_BTN2)) s |= IN_START1;
	if (!gpio_get(PIN_BTN3)) s |= IN_FIRE;
	return s;
}
