// Galaga '88 on the Adafruit Fruit Jam: Namco System 1 emulation.
//
// Core 0 runs the machine (ns1.c) one frame per display frame, the USB host
// and the console. Core 1 runs the DVI output interrupt (dvi.c) and draws each
// frame from the snapshot core 0 takes at the start of vertical blank, strip by
// strip just behind the display's scan (ns1_video.c), into one frame buffer.
//
// Console (uart1, 115200): the lines in docs/console.md.

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "audio.h"
#include "dvi.h"
#include "hardware/clocks.h"
#include "hardware/pll.h"
#include "hardware/sync.h"
#include "hardware/structs/pads_qspi.h"
#include "hardware/structs/qmi.h"
#include "hardware/uart.h"
#include "hardware/vreg.h"
#include "input.h"
#include "ns1.h"
#include "ns1_video.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "romblob.h"

#ifndef G88_VERSION
#define G88_VERSION "unknown"
#endif

extern const uint8_t rom_blob[];

static ns1_t machine;
static ns1_video_t snap;
static ns1_frame_t frame_ctx;
static uint16_t fb[DVI_SRC_W * DVI_SRC_H];
static uint32_t pal[2][NS1_BLACK + 1];
static int rot;

// core 0 -> core 1
static volatile int snap_ready;                 // a snapshot to draw
static volatile int snap_pal;                   // its palette table
// core 1 statistics
static volatile uint32_t render_us_sum, render_us_max, render_frames, render_late;

// --- console ---

static void con_line(const char *fmt, ...) {
	char buf[200];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof buf - 1, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	if (n > (int)sizeof buf - 2)
		n = (int)sizeof buf - 2;
	buf[n++] = '\n';
	uart_write_blocking(uart1, (const uint8_t *)buf, (size_t)n);
}

// --- core 1: drawing ---

#define STRIP 16                                // native columns per strip (= display rows)

static void __not_in_flash_func(core1_main)(void) {
	for (;;) {
		while (!snap_ready)
			__wfe();
		__dmb();
		uint32_t busy = 0;
		uint32_t f0;
		(void)dvi_scan(&f0);
		ns1_frame_setup(&frame_ctx, &snap, &machine, rot);
		int late = 0;
		for (int k = 0; k < NS1_WIDTH / STRIP; k++) {
			int x0 = rot == NS1_ROT270 ? NS1_WIDTH - STRIP - STRIP * k : STRIP * k;
			int row_end = STRIP * k + STRIP;
			// the scan must have passed these rows (in this frame)
			for (;;) {
				uint32_t f;
				int r = dvi_scan(&f);
				if (f != f0) {
					if (r < row_end)
						late = 1;
					break;
				}
				if (r >= row_end)
					break;
			}
			uint32_t t0 = time_us_32();
			ns1_draw_strip(&frame_ctx, x0, x0 + STRIP, fb);
			busy += time_us_32() - t0;
		}
		dvi_set_palette(pal[snap_pal]);
		uint32_t dt = busy;
		render_us_sum += dt;
		if (dt > render_us_max)
			render_us_max = dt;
		render_frames++;
		render_late += (uint32_t)late;
		__dmb();
		snap_ready = 0;
		__sev();
	}
}

// --- inputs ---

static uint32_t console_held;                   // inputs held by console commands
static int console_frames;

static const struct {
	const char *name;
	uint32_t bit;
} input_names[] = {
	{"up", IN_UP}, {"down", IN_DOWN}, {"left", IN_LEFT}, {"right", IN_RIGHT},
	{"fire", IN_FIRE}, {"b2", IN_B2}, {"start", IN_START1}, {"start2", IN_START2},
	{"coin", IN_COIN1}, {"coin2", IN_COIN2}, {"service", IN_SERVICE}, {"test", IN_TEST},
};

static void apply_inputs(uint32_t s) {
	uint8_t p1 = 0xff, p2 = 0xff, coin = 0xf8;
	if (s & IN_RIGHT) p1 &= (uint8_t)~NS1_IN_RIGHT;
	if (s & IN_LEFT) p1 &= (uint8_t)~NS1_IN_LEFT;
	if (s & IN_DOWN) p1 &= (uint8_t)~NS1_IN_DOWN;
	if (s & IN_UP) p1 &= (uint8_t)~NS1_IN_UP;
	if (s & IN_FIRE) p1 &= (uint8_t)~NS1_IN_B1;
	if (s & IN_B2) p1 &= (uint8_t)~NS1_IN_B2;
	if (s & IN_START1) p1 &= (uint8_t)~NS1_IN_START;
	if (s & IN_START2) p2 &= (uint8_t)~NS1_IN_START;
	if (s & IN_COIN1) coin &= (uint8_t)~NS1_COIN_1;
	if (s & IN_COIN2) coin &= (uint8_t)~NS1_COIN_2;
	if (s & IN_SERVICE) coin &= (uint8_t)~NS1_SERVICE1;
	machine.in_p1 = p1;
	machine.in_p2 = p2;
	machine.in_coin = coin;
	machine.dipsw = (s & IN_TEST) ? 0xfe : 0xff;
}

// --- console commands ---

static char cmd[64];
static int cmd_len;
static void print_stats(void);
static int no_render;                           // don't hand snapshots to core 1

static void bench(int audio_on) {
	static int16_t buf[2 * 600];
	uint32_t t0 = time_us_32();
	for (int i = 0; i < 60; i++)
		ns1_run_frame(&machine, NULL, audio_on ? buf : NULL, 466);
	uint32_t dt = time_us_32() - t0;
	con_line("bench audio=%d frame_us=%lu", audio_on, (unsigned long)(dt / 60));
}

static void command(const char *c) {
	char name[16];
	int frames = 6;
	if (sscanf(c, "press %15s %d", name, &frames) >= 1) {
		for (size_t i = 0; i < sizeof input_names / sizeof input_names[0]; i++) {
			if (!strcmp(input_names[i].name, name)) {
				if (frames < 1 || frames > 600) {
					con_line("cmd err \"%s\" reason=range", c);
					return;
				}
				console_held = input_names[i].bit;
				console_frames = frames;
				con_line("cmd ok \"%s\"", c);
				return;
			}
		}
		con_line("cmd err \"%s\" reason=unknown", c);
		return;
	}
	if (!strcmp(c, "stats")) {
		print_stats();
		con_line("cmd ok \"%s\"", c);
		return;
	}
	if (!strcmp(c, "bench")) {
		while (snap_ready)
			tight_loop_contents();
		bench(0);
		bench(1);
		con_line("cmd ok \"%s\"", c);
		return;
	}
	if (!strcmp(c, "xip")) {
		// flash read speed: sequential bytes, then 64-byte strides, from the character ROM
		const volatile uint8_t *rom = machine.rom_chr;
		uint32_t sum = 0, t0 = time_us_32();
		for (int i = 0; i < 65536; i++)
			sum += rom[i];
		uint32_t t1 = time_us_32();
		for (int i = 0; i < 65536; i++)
			sum += rom[(i * 64 + (i >> 10)) & 0x7ffff];
		uint32_t t2 = time_us_32();
		for (int i = 0; i < 65536; i++)
			sum += rom[i & 4095];
		uint32_t t3 = time_us_32();
		con_line("xip seq64k_us=%lu stride64k_us=%lu hot64k_us=%lu timing=0x%08lx rfmt=0x%08lx sum=%lu",
		         (unsigned long)(t1 - t0), (unsigned long)(t2 - t1), (unsigned long)(t3 - t2),
		         (unsigned long)qmi_hw->m[0].timing, (unsigned long)qmi_hw->m[0].rfmt, (unsigned long)sum);
		con_line("cmd ok \"%s\"", c);
		return;
	}
	if (!strcmp(c, "render off") || !strcmp(c, "render on")) {
		no_render = c[7] == 'f';
		con_line("cmd ok \"%s\"", c);
		return;
	}
	if (!strcmp(c, "reset")) {
		ns1_reset(&machine);
		con_line("cmd ok \"%s\"", c);
		return;
	}
	con_line("cmd err \"%s\" reason=unknown", c);
}

static void console_poll(void) {
	while (uart_is_readable(uart1)) {
		char ch = (char)uart_getc(uart1);
		if (ch == '\r' || ch == '\n') {
			if (cmd_len) {
				cmd[cmd_len] = 0;
				command(cmd);
				cmd_len = 0;
			}
		} else if (cmd_len < (int)sizeof cmd - 1 && ch >= ' ' && ch < 127) {
			cmd[cmd_len++] = ch;
		}
	}
}

// --- statistics ---

static uint32_t emu_us_sum, emu_us_max, emu_frames, frames_skipped, snaps_dropped;
static uint32_t stats_t0;

static void print_stats(void) {
	uint32_t now = time_us_32();
	uint32_t dt = now - stats_t0;
	uint32_t late, exp_max, under, dropped;
	dvi_stats(&late, &exp_max);
	audio_stats(&under, &dropped);
	uint32_t rf = render_frames ? render_frames : 1, ef = emu_frames ? emu_frames : 1;
	con_line("stats fps_x10=%lu emu_us=%lu emu_us_max=%lu render_us=%lu render_us_max=%lu render_late=%lu "
	         "snap_dropped=%lu dvi_late=%lu expand_us_max=%lu audio_q=%d underruns=%lu tile_misses=%lu",
	         (unsigned long)((uint64_t)emu_frames * 10000000u / (dt ? dt : 1)),
	         (unsigned long)(emu_us_sum / ef), (unsigned long)emu_us_max,
	         (unsigned long)(render_us_sum / rf), (unsigned long)render_us_max,
	         (unsigned long)render_late, (unsigned long)snaps_dropped,
	         (unsigned long)late, (unsigned long)exp_max, audio_queued(), (unsigned long)under,
	         (unsigned long)ns1_video_cache_misses());
	emu_us_sum = emu_us_max = emu_frames = 0;
	render_us_sum = render_us_max = render_frames = 0;
	snaps_dropped = 0;
	stats_t0 = now;
}

// Clocks: clk_sys SYS_KHZ (a multiple of 12 MHz, for PIO-USB) at 1.40 V, the
// flash at clk_sys / 3, and clk_hstx 126 MHz (DVI's 25.2 MHz pixel clock x 5)
// from PLL_USB, which nothing else needs (the native USB port is unused).
#define SYS_KHZ 360000

static uint32_t flash_timing(uint32_t khz, bool both) {
	// as picomite: SCK at most 133 MHz, RX delay of about 12 ns; `both`: also
	// valid at the (slower) clock in use while switching
	uint32_t div = (khz + 132999) / 133000, rx = (khz * 12 + 500000) / 1000000;
	if (div < 2)
		div = 2;
	if (both && rx > div)
		rx = div;
	if (rx > 7)
		rx = 7;
	return (1u << QMI_M0_TIMING_COOLDOWN_LSB) | (6u << QMI_M0_TIMING_MIN_DESELECT_LSB) |
	       (rx << QMI_M0_TIMING_RXDELAY_LSB) | (div << QMI_M0_TIMING_CLKDIV_LSB);
}

// QSPI pads for a fast flash clock (picomite): fast slew, 8 / 12 mA
static void qspi_pads(void) {
	pads_qspi_hw->io[0] = 0x67;
	pads_qspi_hw->io[1] = 0x67;
	pads_qspi_hw->io[2] = 0x67;
	pads_qspi_hw->io[3] = 0x6B;
	pads_qspi_hw->io[4] = 0x6B;
	pads_qspi_hw->io[5] = 0x6B;
}

static void clocks_setup(void) {
	// 1.40 V is above the SDK's default limit: raise it a step at a time
	vreg_disable_voltage_limit();
	for (int v = (int)vreg_get_voltage(); v < (int)VREG_VOLTAGE_1_40; v++) {
		vreg_set_voltage((enum vreg_voltage)(v + 1));
		sleep_ms(2);
	}
	sleep_ms(10);
	uint32_t irq = save_and_disable_interrupts();
	qspi_pads();
	qmi_hw->m[0].timing = flash_timing(SYS_KHZ, true);   // safe at both the old and the new clock
	busy_wait_us(2);
	set_sys_clock_khz(SYS_KHZ, true);
	qspi_pads();                                // set_sys_clock can rewrite the QSPI pads
	qmi_hw->m[0].timing = flash_timing(SYS_KHZ, false);
	busy_wait_us(2);
	restore_interrupts(irq);
	// the SDK left clk_peri (UART, I2C) on PLL_USB: move it to clk_sys / 4 first
	clock_configure(clk_peri, 0, CLOCKS_CLK_PERI_CTRL_AUXSRC_VALUE_CLK_SYS, SYS_KHZ * 1000, SYS_KHZ * 250);
	clock_stop(clk_usb);
	clock_stop(clk_adc);
	pll_init(pll_usb, 1, 756000000, 6, 1);      // 12 MHz x 63 / 6 = 126 MHz
	clock_configure(clk_hstx, 0, CLOCKS_CLK_HSTX_CTRL_AUXSRC_VALUE_CLKSRC_PLL_USB, 126000000, 126000000);
}

int main(void) {
	uart_init(uart1, 115200);
	gpio_set_function(8, GPIO_FUNC_UART);
	gpio_set_function(9, GPIO_FUNC_UART);
	clocks_setup();
	uart_set_baudrate(uart1, 115200);

	const romblob_header_t *h = (const romblob_header_t *)rom_blob;
	if (ns1_init(&machine, rom_blob) != 0) {
		con_line("err rom reason=bad_blob");
		for (;;)
			tight_loop_contents();
	}
	rot = (h->flags & ROMBLOB_FLAG_ROT270) ? NS1_ROT270 : NS1_ROT90;
	ns1_video_init(&machine);
	con_line("boot program=galaga88 version=%s clk_mhz=%lu romset=%.16s audio_hz=%d",
	         G88_VERSION, (unsigned long)(clock_get_hz(clk_sys) / 1000000), h->name, NS1_AUDIO_RATE);

	bool usb_ok = input_init();                 // before audio: PIO-USB needs PIO0
	bool codec_ok = audio_init(NS1_AUDIO_RATE);
	if (!usb_ok)
		con_line("err usb reason=init");
	if (!codec_ok)
		con_line("err audio reason=codec");
	for (int i = 0; i < DVI_SRC_W * DVI_SRC_H; i++)
		fb[i] = NS1_BLACK;
	ns1_palette_rgb(&machine, pal[0]);
	ns1_palette_rgb(&machine, pal[1]);
	if (!dvi_init(fb, pal[0], core1_main)) {
		con_line("err dvi reason=init");
		for (;;)
			tight_loop_contents();
	}
	con_line("ready");

	static int16_t abuf[2 * 600];
#define AUDIO_TARGET 900
	int pal_next = 1;
	uint32_t last_frame = dvi_frame();
	stats_t0 = time_us_32();
	uint32_t stats_at = stats_t0 + 5000000;
	for (;;) {
		// one emulated frame per display frame
		while (dvi_frame() == last_frame) {
			input_task();
			console_poll();
		}
		uint32_t df = dvi_frame();
		if (df - last_frame > 1)
			frames_skipped += df - last_frame - 1;
		last_frame = df;

		input_event_t ev;
		while (input_poll_event(&ev))
			con_line("usb %s kind=%s vid=0x%04x pid=0x%04x addr=%u", ev.mounted ? "mount" : "unmount",
			         ev.kind == 1 ? "xinput" : ev.kind == 2 ? "keyboard" : "hid", ev.vid, ev.pid, ev.daddr);
		uint32_t in = input_state();
		if (console_frames > 0) {
			in |= console_held;
			console_frames--;
		}
		apply_inputs(in);

		// the snapshot and palette for core 1, once it has finished the last
		// frame (its last strip is drawn early in the blank) and that frame's
		// palette has been taken (late in the blank): up to 3 ms
		uint32_t wait_t0 = time_us_32();
		while ((snap_ready || dvi_palette_pending()) && time_us_32() - wait_t0 < 3000)
			tight_loop_contents();
		ns1_video_t *v = NULL;
		if (!snap_ready && !dvi_palette_pending() && !no_render) {
			ns1_palette_rgb(&machine, pal[pal_next]);
			v = &snap;
		} else {
			snaps_dropped++;
		}

		// audio: about a frame's worth, steered to keep ~900 frames (32 ms)
		// queued, enough to ride out a late frame or two
		int q = audio_queued();
		int n = NS1_AUDIO_RATE / 60 + (AUDIO_TARGET - q) / 8;
		if (n < 380) n = 380;
		if (n > 580) n = 580;

		uint32_t t0 = time_us_32();
		ns1_frame_start(&machine, v);
		if (v) {
			// core 1 draws it during this display frame, just behind the scan
			snap_pal = pal_next;
			pal_next ^= 1;
			__dmb();
			snap_ready = 1;
			__sev();
		}
		ns1_frame_run(&machine, abuf, n);
		uint32_t dt = time_us_32() - t0;
		audio_write(abuf, n);
		emu_us_sum += dt;
		if (dt > emu_us_max)
			emu_us_max = dt;
		emu_frames++;
		input_task();
		console_poll();
		if ((int32_t)(time_us_32() - stats_at) >= 0) {
			print_stats();
			stats_at += 5000000;
		}
	}
}
