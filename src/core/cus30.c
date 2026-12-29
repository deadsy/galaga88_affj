// Namco CUS30 wavetable sound (see cus30.h).

#include "cus30.h"

#include <string.h>

#include "platform.h"

#define FRACBITS 19             // MAME: 12 kHz clock doubled 4 times to 192 kHz -> 15 + 4

void cus30_init(cus30_t *s, uint8_t *mem, int out_rate) {
	memset(s, 0, sizeof *s);
	s->mem = mem;
	for (int i = 0; i < 8; i++)
		s->noise_seed[i] = 1;
	s->rate_q16 = (uint32_t)(((uint64_t)192000 << 16) / (uint32_t)out_rate);
	s->noise_q16 = (uint32_t)(((uint64_t)24000 << 16) / (uint32_t)out_rate);
}

uint8_t cus30_position(const cus30_t *s, int ch) {
	return (uint8_t)((s->counter[ch & 7] >> FRACBITS) & 0x1f);
}

static inline int wave_sample(const uint8_t *mem, uint32_t sel, uint32_t counter) {
	uint32_t pos = (sel << 5) + ((counter >> FRACBITS) & 0x1f);
	uint8_t byte = mem[(pos >> 1) & 0xff];
	return ((pos & 1) ? (byte & 0x0f) : (byte >> 4)) - 8;
}

void PLATFORM_HOT(cus30_render)(cus30_t *s, int32_t *out, int n) {
	const uint8_t *regs = s->mem + 0x100;
	// noise clocks per sample, shared by all voices
	uint32_t noise_acc0 = s->noise_acc;
	for (int ch = 0; ch < 8; ch++) {
		const uint8_t *r = regs + ch * 8;
		int lv = r[0] & 0x0f, rv = r[4] & 0x0f;
		int noise = regs[((ch - 1) & 7) * 8 + 4] >> 7;
		if (!lv && !rv)
			continue;
		uint32_t freq = ((uint32_t)(r[1] & 15) << 16) | ((uint32_t)r[2] << 8) | r[3];
		if (noise) {
			uint32_t delta = (freq & 0xff) << 4;
			uint32_t c = s->noise_counter[ch];
			uint32_t seed = s->noise_seed[ch];
			uint8_t state = s->noise_state[ch];
			int32_t ln = 7 * (lv >> 1), rn = 7 * (rv >> 1);
			uint32_t acc = noise_acc0;
			for (int i = 0; i < n; i++) {
				out[2 * i] += state ? ln : -ln;
				out[2 * i + 1] += state ? rn : -rn;
				acc += s->noise_q16;
				while (acc >= 0x10000) {
					acc -= 0x10000;
					c += delta;
					int cnt = (int)(c >> 12);
					c &= 0xfff;
					for (; cnt > 0; cnt--) {
						if ((seed + 1) & 2)
							state ^= 1;
						if (seed & 1)
							seed ^= 0x28000;
						seed >>= 1;
					}
				}
			}
			s->noise_counter[ch] = c;
			s->noise_seed[ch] = seed;
			s->noise_state[ch] = state;
		} else {
			uint32_t sel = r[1] >> 4;
			uint32_t step = (uint32_t)(((uint64_t)freq * s->rate_q16) >> 16);
			uint32_t c = s->counter[ch];
			for (int i = 0; i < n; i++) {
				int w = wave_sample(s->mem, sel, c);
				out[2 * i] += w * lv;
				out[2 * i + 1] += w * rv;
				c += step;
			}
			s->counter[ch] = c;
		}
	}
	// advance the shared noise clock phase
	s->noise_acc = (uint32_t)((noise_acc0 + (uint64_t)s->noise_q16 * (uint32_t)n) & 0xffff);
}
