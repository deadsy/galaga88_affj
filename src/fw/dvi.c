// DVI-D output on the RP2350's HSTX (see dvi.h). The HSTX and DMA setup is
// goomy_bare's lib/dvi (from the Pico SDK example dvi_out_hstx_encoder): two
// DMA channels ping-pong one whole line each (header + 640 RGB888 pixels) into
// the HSTX FIFO and the TMDS encoder makes the symbols. Blank lines are sent
// raw, one symbol per pixel, so every DMA item lasts a line (a short item
// lets the chain re-fire a channel before the interrupt reloads it).

#include "dvi.h"

#include <string.h>

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/structs/hstx_ctrl.h"
#include "hardware/structs/hstx_fifo.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

// 640x480 at 60 Hz (CEA-861 VIC 1), negative syncs
#define H_FRONT  16
#define H_SYNC   96
#define H_BACK   48
#define H_ACTIVE 640
#define H_TOTAL  (H_FRONT + H_SYNC + H_BACK + H_ACTIVE)
#define V_FRONT  10
#define V_SYNC   2
#define V_BACK   33
#define V_ACTIVE 480
#define V_TOTAL  (V_FRONT + V_SYNC + V_BACK + V_ACTIVE)
#define V_FIRST_ACTIVE (V_FRONT + V_SYNC + V_BACK)

#define TMDS_CTRL_00 0x354u
#define TMDS_CTRL_01 0x0abu
#define TMDS_CTRL_10 0x154u
#define TMDS_CTRL_11 0x2abu
#define SYNC_V0_H0 (TMDS_CTRL_00 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V0_H1 (TMDS_CTRL_01 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V1_H0 (TMDS_CTRL_10 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))
#define SYNC_V1_H1 (TMDS_CTRL_11 | (TMDS_CTRL_00 << 10) | (TMDS_CTRL_00 << 20))

#define HSTX_CMD_RAW        (0x0u << 12)
#define HSTX_CMD_RAW_REPEAT (0x1u << 12)
#define HSTX_CMD_TMDS       (0x2u << 12)
#define HSTX_CMD_NOP        (0xfu << 12)

// the image: 224 x 288 at 5/3 -> 374 x 480
#define IMG_W  374
#define IMG_X0 ((H_ACTIVE - IMG_W) / 2)
#define AHEAD  2                // output lines expanded ahead of the one queued

static uint32_t vblank_vsync_off[1 + H_TOTAL];
static uint32_t vblank_vsync_on[1 + H_TOTAL];

static const uint32_t vactive_hdr[] = {
	HSTX_CMD_RAW_REPEAT | H_FRONT, SYNC_V1_H1, HSTX_CMD_NOP,
	HSTX_CMD_RAW_REPEAT | H_SYNC, SYNC_V1_H0, HSTX_CMD_NOP,
	HSTX_CMD_RAW_REPEAT | H_BACK, SYNC_V1_H1,
	HSTX_CMD_TMDS | H_ACTIVE};
#define HDR (sizeof vactive_hdr / sizeof vactive_hdr[0])
#define LINE_WORDS (HDR + H_ACTIVE)
#define NBUF 4

static uint32_t linebuf[NBUF][LINE_WORDS];
static const uint16_t *fb;
static const uint32_t *volatile pal_cur;
static const uint32_t *volatile pal_next;
static volatile bool pal_pending;

static int ch_ping = -1, ch_pong = -1;
static bool dma_pong;
static volatile unsigned v_scanline;
static volatile int expanded_row = -1;          // last frame buffer row expanded this frame
static volatile uint32_t frame_count;
static volatile uint32_t late_lines, expand_us_max;
static void (*core1_entry)(void);

static inline int row_of(int y) {
	return (y * 3) / 5;
}

static void build_blank(uint32_t *l, uint32_t h1, uint32_t h0) {
	unsigned i = 0;
	l[i++] = HSTX_CMD_RAW | H_TOTAL;
	for (unsigned k = 0; k < H_FRONT; k++)
		l[i++] = h1;
	for (unsigned k = 0; k < H_SYNC; k++)
		l[i++] = h0;
	for (unsigned k = 0; k < H_BACK + H_ACTIVE; k++)
		l[i++] = h1;
}

// one frame buffer row -> 374 RGB888 pixels (source pixels 2, 2, 1, 2, 2, 1, ...)
static void __not_in_flash_func(expand)(int row) {
	const uint16_t *s = fb + row * DVI_SRC_W;
	const uint32_t *p = pal_cur;
	uint32_t *o = linebuf[row % NBUF] + HDR + IMG_X0;
	for (int i = 0; i < DVI_SRC_W / 3; i++) {
		uint32_t a = p[s[0]], b = p[s[1]], c = p[s[2]];
		o[0] = a;
		o[1] = a;
		o[2] = b;
		o[3] = b;
		o[4] = c;
		o += 5;
		s += 3;
	}
	uint32_t a = p[s[0]], b = p[s[1]];             // 224 = 74 * 3 + 2
	o[0] = a;
	o[1] = a;
	o[2] = b;
	o[3] = b;
}

static void __not_in_flash_func(dma_irq)(void) {
	uint ch_num = dma_pong ? (uint)ch_pong : (uint)ch_ping;
	if (!(dma_hw->ints1 & (1u << ch_num)))
		return;
	dma_channel_hw_t *ch = &dma_hw->ch[ch_num];
	dma_hw->ints1 = 1u << ch_num;
	dma_pong = !dma_pong;

	unsigned v = v_scanline;
	if (v == 0) {                                   // vertical blank begins
		expanded_row = -1;
		__dmb();
		frame_count++;
		__sev();
	}
	if (v == V_FIRST_ACTIVE - AHEAD - 2 && pal_pending) {
		// the new palette, just before the frame's first row is expanded (late
		// in the blank, so a frame drawn up to the end of the last one gets it)
		pal_cur = pal_next;
		pal_pending = false;
		__sev();
	}
	int y = (int)v - V_FIRST_ACTIVE;               // the line queued now
	if (v >= V_FRONT && v < V_FRONT + V_SYNC) {
		ch->read_addr = (uintptr_t)vblank_vsync_on;
		ch->transfer_count = count_of(vblank_vsync_on);
	} else if (y < 0) {
		ch->read_addr = (uintptr_t)vblank_vsync_off;
		ch->transfer_count = count_of(vblank_vsync_off);
	} else {
		int r = row_of(y);
		if (expanded_row < r) {                     // not ready in time
			late_lines++;
			expand(r);
			expanded_row = r;
		}
		ch->read_addr = (uintptr_t)linebuf[r % NBUF];
		ch->transfer_count = LINE_WORDS;
	}
	v_scanline = (v + 1) % V_TOTAL;

	// expand ahead, now that the DMA has its next line
	int t = y + AHEAD;
	if (t >= 0 && t < V_ACTIVE) {
		int r = row_of(t);
		while (expanded_row < r) {
			uint32_t t0 = timer_hw->timerawl;
			expand(expanded_row + 1);
			expanded_row++;
			uint32_t dt = timer_hw->timerawl - t0;
			if (dt > expand_us_max)
				expand_us_max = dt;
		}
		__sev();
	} else if (y == V_ACTIVE - 1) {
		expanded_row = DVI_SRC_H;                   // the whole frame buffer is free
		__sev();
	}
}

static void hstx_setup(void) {
	// one word per pixel, 0x00RRGGBB
	hstx_ctrl_hw->expand_tmds =
	    7 << HSTX_CTRL_EXPAND_TMDS_L2_NBITS_LSB | 16 << HSTX_CTRL_EXPAND_TMDS_L2_ROT_LSB |
	    7 << HSTX_CTRL_EXPAND_TMDS_L1_NBITS_LSB | 8 << HSTX_CTRL_EXPAND_TMDS_L1_ROT_LSB |
	    7 << HSTX_CTRL_EXPAND_TMDS_L0_NBITS_LSB | 0 << HSTX_CTRL_EXPAND_TMDS_L0_ROT_LSB;
	hstx_ctrl_hw->expand_shift =
	    1 << HSTX_CTRL_EXPAND_SHIFT_ENC_N_SHIFTS_LSB | 0 << HSTX_CTRL_EXPAND_SHIFT_ENC_SHIFT_LSB |
	    1 << HSTX_CTRL_EXPAND_SHIFT_RAW_N_SHIFTS_LSB | 0 << HSTX_CTRL_EXPAND_SHIFT_RAW_SHIFT_LSB;
	hstx_ctrl_hw->csr = 0;
	hstx_ctrl_hw->csr = HSTX_CTRL_CSR_EXPAND_EN_BITS | 5u << HSTX_CTRL_CSR_CLKDIV_LSB |
	                    5u << HSTX_CTRL_CSR_N_SHIFTS_LSB | 2u << HSTX_CTRL_CSR_SHIFT_LSB | HSTX_CTRL_CSR_EN_BITS;
	// Fruit Jam: clock on GPIO12/13 (N/P), lanes 0-2 on 14/15, 16/17, 18/19 (N/P)
	// HSTX output bit n is GPIO 12 + n
	hstx_ctrl_hw->bit[1] = HSTX_CTRL_BIT0_CLK_BITS;                         // CKP 13
	hstx_ctrl_hw->bit[0] = HSTX_CTRL_BIT0_CLK_BITS | HSTX_CTRL_BIT0_INV_BITS;   // CKN 12
	for (uint lane = 0; lane < 3; lane++) {
		uint32_t sel = (lane * 10) << HSTX_CTRL_BIT0_SEL_P_LSB | (lane * 10 + 1) << HSTX_CTRL_BIT0_SEL_N_LSB;
		int p = 3 + 2 * (int)lane, n = 2 + 2 * (int)lane;
		hstx_ctrl_hw->bit[p] = sel;
		hstx_ctrl_hw->bit[n] = sel | HSTX_CTRL_BIT0_INV_BITS;
	}
	for (int g = 12; g <= 19; g++)
		gpio_set_function((uint)g, GPIO_FUNC_HSTX);
}

static void dma_start(void) {
	dma_pong = false;
	v_scanline = 2;                                 // a ping and a pong are queued: lines 0 and 1
	dma_channel_config c = dma_channel_get_default_config((uint)ch_ping);
	channel_config_set_chain_to(&c, (uint)ch_pong);
	channel_config_set_dreq(&c, DREQ_HSTX);
	dma_channel_configure((uint)ch_ping, &c, &hstx_fifo_hw->fifo, vblank_vsync_off, count_of(vblank_vsync_off), false);
	c = dma_channel_get_default_config((uint)ch_pong);
	channel_config_set_chain_to(&c, (uint)ch_ping);
	channel_config_set_dreq(&c, DREQ_HSTX);
	dma_channel_configure((uint)ch_pong, &c, &hstx_fifo_hw->fifo, vblank_vsync_off, count_of(vblank_vsync_off), false);
	dma_hw->ints1 = (1u << ch_ping) | (1u << ch_pong);
	dma_irqn_set_channel_enabled(1, (uint)ch_ping, true);
	dma_irqn_set_channel_enabled(1, (uint)ch_pong, true);
	dma_channel_start((uint)ch_ping);
}

static void core1_start(void) {
	irq_add_shared_handler(DMA_IRQ_1, dma_irq, PICO_SHARED_IRQ_HANDLER_HIGHEST_ORDER_PRIORITY);
	irq_set_priority(DMA_IRQ_1, 0);
	irq_set_enabled(DMA_IRQ_1, true);
	multicore_fifo_push_blocking(1);
	core1_entry();
}

bool dvi_init(const uint16_t *frame, const uint32_t *palette, void (*core1_main)(void)) {
	// clk_hstx must be 126 MHz (the 25.2 MHz pixel clock x 5): from clk_sys at
	// 252 MHz, or already set up by the caller (e.g. from PLL_USB)
	if (clock_get_hz(clk_hstx) != 126000000) {
		uint32_t sys = clock_get_hz(clk_sys);
		if (sys != 252000000)
			return false;
		clock_configure(clk_hstx, 0, CLOCKS_CLK_HSTX_CTRL_AUXSRC_VALUE_CLK_SYS, sys, sys / 2);
	}
	fb = frame;
	pal_cur = palette;
	core1_entry = core1_main;
	build_blank(vblank_vsync_off, SYNC_V1_H1, SYNC_V1_H0);
	build_blank(vblank_vsync_on, SYNC_V0_H1, SYNC_V0_H0);
	for (int b = 0; b < NBUF; b++) {
		for (unsigned i = 0; i < LINE_WORDS; i++)
			linebuf[b][i] = i < HDR ? vactive_hdr[i] : 0;
	}
	hstx_setup();
	bool had0 = dma_channel_is_claimed(0);
	if (!had0)
		dma_channel_claim(0);
	ch_ping = dma_claim_unused_channel(true);
	ch_pong = dma_claim_unused_channel(true);
	if (!had0)
		dma_channel_unclaim(0);
	bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
	multicore_launch_core1(core1_start);
	multicore_fifo_pop_blocking();
	dma_start();
	return true;
}

void dvi_set_palette(const uint32_t *palette) {
	pal_next = palette;
	pal_pending = true;
}

bool dvi_palette_pending(void) {
	return pal_pending;
}

uint32_t dvi_frame(void) {
	return frame_count;
}

int dvi_scan(uint32_t *frame) {
	uint32_t f;
	int r;
	do {
		f = frame_count;
		r = expanded_row + 1;
	} while (f != frame_count);
	if (frame)
		*frame = f;
	return r > DVI_SRC_H ? DVI_SRC_H : r;
}

uint32_t dvi_wait_vblank(void) {
	uint32_t f = frame_count;
	while (frame_count == f)
		__wfe();
	return frame_count;
}

void dvi_stats(uint32_t *late, uint32_t *us_max) {
	*late = late_lines;
	*us_max = expand_us_max;
}
