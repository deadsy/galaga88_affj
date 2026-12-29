// Namco System 1 machine (as configured for Galaga '88): main, sub and sound
// 6809s, the 63701 MCU, the C117 MMU, the CUS153 key chip, and the sound
// chips, scheduled together in short time slices. Video is drawn from a
// snapshot of the video state taken at the start of each vertical blank
// (ns1_video.h), so it can be drawn while the next frame runs.
#ifndef NS1_H
#define NS1_H

#include <stdint.h>

#include "cus30.h"
#include "hd63701.h"
#include "m6809.h"
#include "ym2151.h"

#define NS1_CPU_HZ        1536000       // 49.152 MHz / 32
#define NS1_LINE_CYCLES   96            // 384 pixels at 6.144 MHz
#define NS1_LINES         264
#define NS1_FRAME_CYCLES  (NS1_LINE_CYCLES * NS1_LINES)
#define NS1_SLICE         48            // scheduling quantum (MAME uses 40)
#define NS1_AUDIO_RATE    27965         // YM2151 clock / 128

#define NS1_WIDTH  288
#define NS1_HEIGHT 224
#define NS1_BLACK  0x2000               // palette index of the black pen

// inputs (active low, as the hardware reads them)
#define NS1_IN_RIGHT  0x01
#define NS1_IN_LEFT   0x02
#define NS1_IN_DOWN   0x04
#define NS1_IN_UP     0x08
#define NS1_IN_B1     0x10
#define NS1_IN_B2     0x20
#define NS1_IN_B3     0x40
#define NS1_IN_START  0x80
#define NS1_COIN_2    0x08
#define NS1_COIN_1    0x10
#define NS1_SERVICE2  0x20
#define NS1_SERVICE1  0x40

// everything the renderer needs but the palette, copied at the start of
// vertical blank (the palette is converted with ns1_palette_rgb then)
typedef struct ns1_video {
	uint8_t vram[0x8000];
	uint8_t ctrl[0x20];
	uint8_t spr[0x800];
	uint16_t c116[8];
	uint8_t flip;
} ns1_video_t;

typedef struct ns1 {
	// ROM
	const uint8_t *rom_main, *rom_audio, *rom_mcu, *rom_voice, *rom_mask, *rom_chr, *rom_obj;
	uint32_t main_present;
	uint32_t flags;

	m6809_t cpu[3];                     // main, sub, sound
	hd63701_t mcu;

	// RAM
	uint8_t work_ram[0x8000];           // virtual 0x300000
	uint8_t pal_ram[0x8000];            // virtual 0x2e0000 (C116 registers kept apart)
	uint16_t c116[8];
	uint8_t vram[0x8000];               // virtual 0x2f0000 (C123 / C133)
	uint8_t ctrl[0x20];                 // virtual 0x2fd000
	uint8_t spr_ram[0x1000];            // virtual 0x2fc000: scratchpad, then sprite RAM
	uint8_t cus30_ram[0x400];           // virtual 0x2fe000
	uint8_t tri_ram[0x800];             // virtual 0x2ff000
	uint8_t snd_ram[0x2000];            // sound CPU 0x8000
	uint8_t eeprom[0x800];              // MCU 0xc800
	uint8_t zero_page[256];             // unmapped reads
	uint8_t junk_page[256];             // ignored writes

	// C117
	uint32_t bank[2][8];
	uint8_t subres;                     // 1: sub, sound and MCU running
	uint8_t mcu_patch;
	// sound CPU and MCU banking
	uint8_t sound_bank;
	uint8_t mcu_bank;
	// key chip (CUS153)
	uint8_t key[8];
	uint32_t key_quotient, key_remainder, key_num_high;
	// sprites
	uint8_t copy_sprites;
	uint8_t flip;
	uint8_t pal_dirty;

	// inputs
	uint8_t in_p1, in_p2, in_coin, dipsw;

	// sound
	ym2151_t ym;
	cus30_t c30;
	uint8_t dac[2];
	uint8_t dac_gain[2];
	int32_t ym_q16_per_slice;
	int16_t *snd_out;                   // this frame's output (stereo)
	int snd_n;                          // samples this frame
	int snd_pos;                        // samples rendered so far
	int32_t dc_x[2], dc_y[2];           // DC blocker state

	// scheduling
	int32_t frame_cycle;                // start of the current slice, in the frame
	int32_t debt[4];                    // cycles each CPU ran past its slices
	int cur;                            // CPU running now (0-3), -1 none
	int32_t cur_target;
	uint64_t frame;
} ns1_t;

// `blob` is the whole ROM blob (romblob.h). Returns 0, or -1 on a bad blob.
int ns1_init(ns1_t *m, const uint8_t *blob);
void ns1_reset(ns1_t *m);
// Run one frame from the start of vertical blank: snapshot the video state
// into `video` first (if not NULL), then run 264 lines, producing `nsamples`
// stereo samples into `audio` (interleaved L, R).
void ns1_run_frame(ns1_t *m, ns1_video_t *video, int16_t *audio, int nsamples);
// The same in two steps: the vertical blank's start (sprite buffering and the
// snapshot), then the frame's 264 lines.
void ns1_frame_start(ns1_t *m, ns1_video_t *video);
void ns1_frame_run(ns1_t *m, int16_t *audio, int nsamples);
// The palette as 0x00RRGGBB, NS1_BLACK + 1 entries (the last one is black).
void ns1_palette_rgb(const ns1_t *m, uint32_t *rgb);

#endif
