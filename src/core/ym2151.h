// Yamaha YM2151 (OPM) FM synthesizer.
//
// The algorithm and tables follow ymfm (BSD-3-Clause, Copyright (c) 2021
// Aaron Giles; see ym2151.c). Output runs at half the chip's native rate
// (clock / 128): every output sample advances the envelopes, phases, LFO and
// noise by two native samples and computes the operators once.
#ifndef YM2151_H
#define YM2151_H

#include <stdint.h>

typedef struct {
	uint32_t phase;
	uint16_t env_att;           // 10-bit attenuation
	uint8_t env_state;          // attack, decay, sustain, release
	uint8_t key_state;
	uint8_t keyon_live;         // bit 0: normal key on, bit 1: CSM
	// cached from the registers
	uint32_t phase_step;        // 0xffffffff: dynamic (LFO PM)
	uint16_t total_level;
	uint16_t eg_sustain;
	uint8_t eg_rate[4];
	uint8_t multiple;
	int8_t detune;
	uint16_t block_freq;
} ym_op_t;

typedef struct ym2151 {
	uint8_t regs[256];
	uint8_t address;
	ym_op_t op[32];
	int16_t fb[8][2];           // feedback history per channel
	int16_t fb_in[8];
	uint32_t env_counter;
	uint32_t lfo_counter;
	uint32_t noise_lfsr, noise_counter;
	uint8_t noise_state, noise_lfo;
	uint8_t lfo_am;
	int32_t lfo_raw_pm;
	uint8_t lfo_wave[4][256][2];    // [am, pm]
	uint8_t dirty;
	// timers (in native samples, 16.16 fixed point)
	uint8_t status;
	uint8_t irq;
	uint8_t timer_running[2];
	int32_t timer_left[2];      // 16.16 native samples
	uint32_t total_samples;
} ym2151_t;

void ym2151_init(ym2151_t *y);
void ym2151_write(ym2151_t *y, int a0, uint8_t v);
uint8_t ym2151_status(ym2151_t *y);
// Advance the timers by `samples_q16` native samples (16.16). Returns the IRQ line.
int ym2151_timers(ym2151_t *y, int32_t samples_q16);
// Render n stereo samples at clock / 128, added into out (interleaved L, R).
void ym2151_render(ym2151_t *y, int32_t *out, int n);

#endif
