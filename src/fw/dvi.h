// DVI-D output for the emulator: 640x480 at 60 Hz on the RP2350's HSTX.
//
// The image is a 224 x 288 frame buffer of 16-bit palette indices, shown at
// 5/3 scale (374 x 480, centred). Each output line is expanded from its
// frame buffer row into RGB888 through a palette table of 0x00RRGGBB entries,
// inside the DMA interrupt (core 1, highest priority), a few lines ahead of
// the scan. Core 1's main loop is left free for drawing, which can follow the
// scan through dvi_scan().
//
// Uses HSTX (GPIO12-19), two DMA channels (claimed, never channel 0, which
// Pico-PIO-USB is fixed on), DMA_IRQ_1 and core 1. clk_hstx must be 126 MHz
// (the exact 25.2 MHz pixel clock): set up before dvi_init, or clk_sys at
// 252 MHz (then clk_hstx = clk_sys / 2).
#ifndef DVI_H
#define DVI_H

#include <stdbool.h>
#include <stdint.h>

#define DVI_SRC_W 224
#define DVI_SRC_H 288

// Start the output, and run `core1_main` on core 1 once the interrupt is
// installed there (it never returns). fb: DVI_SRC_W x DVI_SRC_H indices.
bool dvi_init(const uint16_t *fb, const uint32_t *palette, void (*core1_main)(void));

// Use `palette` from the next frame on (it is taken near the end of the
// vertical blank). dvi_palette_pending() is true until it has been taken.
void dvi_set_palette(const uint32_t *palette);
bool dvi_palette_pending(void);

// Frames counted at the start of each vertical blank.
uint32_t dvi_frame(void);
// The frame buffer row being sent now (0..DVI_SRC_H-1), or DVI_SRC_H in the
// vertical blank; with the frame count it belongs to.
int dvi_scan(uint32_t *frame);
// Wait for the next vertical blank to begin; returns its frame count.
uint32_t dvi_wait_vblank(void);

// lines sent before they were expanded; longest expansion (us)
void dvi_stats(uint32_t *late, uint32_t *expand_us_max);

#endif
