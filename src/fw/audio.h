// Audio out: 16-bit stereo I2S to the Fruit Jam's TLV320DAC3100 codec.
//
// A PIO state machine sends the I2S stream (DIN GPIO24, BCLK GPIO26, WS GPIO27)
// from a ring buffer through an endless DMA channel; the codec has no MCLK and
// runs its PLL from BCLK (32 x fs). The codec is set up over I2C0 (GPIO20/21),
// with its reset on GPIO22. The producer writes samples ahead of the DMA's read
// position and keeps the fill level near a target.
#ifndef AUDIO_H
#define AUDIO_H

#include <stdbool.h>
#include <stdint.h>

// Start at `rate` Hz. Returns false if the codec did not answer (the I2S
// stream still runs).
bool audio_init(int rate);
// Frames queued and not yet played.
int audio_queued(void);
// Queue n stereo frames (interleaved L, R). Drops what doesn't fit.
void audio_write(const int16_t *samples, int n);
// The rate the PIO divider actually gives.
float audio_rate(void);
// underruns (the DMA read past what was written), frames dropped (ring full)
void audio_stats(uint32_t *underruns, uint32_t *dropped);

#endif
