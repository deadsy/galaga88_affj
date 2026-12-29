// Namco CUS30: 8-voice stereo wavetable sound with noise (Namco System 1).
//
// Its 1 KB of RAM is shared with the CPUs: 0x000-0x0FF waveforms (two 4-bit
// samples per byte, 16 waveforms of 32 samples), 0x100-0x13F voice registers,
// the rest plain RAM. The registers are read straight from that RAM when
// rendering. Behaviour as MAME's namco_cus30_device (192 kHz internal rate).
#ifndef CUS30_H
#define CUS30_H

#include <stdint.h>

typedef struct cus30 {
	uint8_t *mem;               // the 1 KB shared RAM
	uint32_t counter[8];        // waveform position, 19 fraction bits
	uint32_t noise_counter[8];
	uint32_t noise_seed[8];
	uint8_t noise_state[8];
	uint32_t noise_acc;         // 16.16 noise clocks
	uint32_t rate_q16;          // 192 kHz / output rate, 16.16
	uint32_t noise_q16;         // noise clocks (24 kHz) per output sample, 16.16
} cus30_t;

void cus30_init(cus30_t *s, uint8_t *mem, int out_rate);
// render n stereo samples, added into out (interleaved L, R), at 1/1024 full scale per unit
void cus30_render(cus30_t *s, int32_t *out, int n);
// waveform position of voice ch (register 5 read)
uint8_t cus30_position(const cus30_t *s, int ch);

#endif
