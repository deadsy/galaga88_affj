// Audio out (see audio.h). The codec set-up follows picomite's
// io/TLV320DAC3100.c (TLV320DAC3100 data sheet SLAS671 register numbers).

#include "audio.h"

#include <string.h>

#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "hardware/pio.h"
#include "i2s.pio.h"
#include "pico/stdlib.h"

#define PIN_DIN   24
#define PIN_BCLK  26            // WS is PIN_BCLK + 1
#define PIN_SDA   20
#define PIN_SCL   21
#define PIN_RESET 22
#define TLV_ADDR  0x18

#define RING_BITS 11
#define RING      (1u << RING_BITS)                 // frames
static uint32_t ring[RING] __attribute__((aligned(RING * 4)));
static int dma_ch = -1;
static uint32_t wpos;                               // frames written (mod RING)
static uint32_t underruns, dropped;
static float rate_actual;

// --- codec ---

static bool tlv_write(uint8_t reg, uint8_t val) {
	uint8_t b[2] = {reg, val};
	return i2c_write_blocking_until(i2c0, TLV_ADDR, b, 2, false, make_timeout_time_ms(5)) == 2;
}

// PLL_CLK = BCLK x R x J (P = 1, D = 0), 80 to 110 MHz; DAC_fs = PLL_CLK /
// (NDAC x MDAC x DOSR) with DOSR x fs in 2.8 to 6.2 MHz and MDAC x DOSR >= 256.
static bool tlv_clocks(int fs, int bclk_per_frame, int *r, int *j, int *ndac, int *mdac, int *dosr) {
	int d = 128;
	while ((long)d * fs > 6200000 && d > 8)
		d /= 2;
	while ((long)d * fs < 2800000 && d < 1024)
		d *= 2;
	int m = 1;
	while (m * d < 256)
		m *= 2;
	for (int n = 1; n <= 128; n++) {
		long long pll = (long long)n * m * d * fs;
		if (pll < 80000000LL || pll > 110000000LL)
			continue;
		if (((long long)n * m * d) % bclk_per_frame)
			continue;
		int k = (n * m * d) / bclk_per_frame;     // R x J
		for (int rr = 1; rr <= 16; rr++)
			if (k % rr == 0 && k / rr <= 63) {
				*r = rr;
				*j = k / rr;
				*ndac = n;
				*mdac = m;
				*dosr = d;
				return true;
			}
	}
	return false;
}

static bool tlv_init(int fs) {
	i2c_init(i2c0, 100000);
	gpio_set_function(PIN_SDA, GPIO_FUNC_I2C);
	gpio_set_function(PIN_SCL, GPIO_FUNC_I2C);
	gpio_pull_up(PIN_SDA);
	gpio_pull_up(PIN_SCL);
	gpio_init(PIN_RESET);
	gpio_set_dir(PIN_RESET, GPIO_OUT);
	gpio_put(PIN_RESET, 0);
	busy_wait_us(10000);
	gpio_put(PIN_RESET, 1);
	busy_wait_us(10000);

	int r, j, n, m, d;
	if (!tlv_clocks(fs, 32, &r, &j, &n, &m, &d))
		return false;
	bool ok = tlv_write(0, 0) && tlv_write(1, 0x01);    // page 0, software reset
	busy_wait_us(2000);
	ok = ok && tlv_write(27, 0x00);                     // I2S, 16-bit words, BCLK and WCLK inputs
	ok = ok && tlv_write(28, 0x00);                     // no data offset
	ok = ok && tlv_write(60, 0x01);                     // processing block PRB_P1
	ok = ok && tlv_write(64, 0x0C);                     // DACs muted while the clocks change
	ok = ok && tlv_write(11, 0x00) && tlv_write(12, 0x00);
	ok = ok && tlv_write(5, 0x10 | (r & 15));           // PLL off, P = 1, R
	ok = ok && tlv_write(4, 0x07);                      // PLL_CLKIN = BCLK, CODEC_CLKIN = PLL_CLK
	ok = ok && tlv_write(6, (uint8_t)j) && tlv_write(7, 0) && tlv_write(8, 0);
	ok = ok && tlv_write(5, 0x90 | (r & 15));           // PLL on
	busy_wait_us(10000);
	ok = ok && tlv_write(11, 0x80 | (n & 127)) && tlv_write(12, 0x80 | (m & 127));
	ok = ok && tlv_write(13, (uint8_t)((d >> 8) & 3)) && tlv_write(14, (uint8_t)(d & 255));
	// analog side, page 1
	ok = ok && tlv_write(0, 1);
	ok = ok && tlv_write(31, 0xCC);                     // HPL and HPR drivers on, common mode 1.5 V
	ok = ok && tlv_write(35, 0x44);                     // left DAC to the left mixer, right to the right
	ok = ok && tlv_write(36, 0x80) && tlv_write(37, 0x80);  // HPL, HPR routed, 0 dB
	ok = ok && tlv_write(40, 0x06) && tlv_write(41, 0x06);  // HPL, HPR drivers 0 dB, unmuted
	ok = ok && tlv_write(32, 0x86);                     // class-D speaker on
	ok = ok && tlv_write(38, 0x80);                     // speaker routed, 0 dB
	ok = ok && tlv_write(42, 0x04);                     // speaker driver 6 dB, unmuted
	// digital side, page 0
	ok = ok && tlv_write(0, 0);
	ok = ok && tlv_write(63, 0xD4);                     // both DACs on, left to left, right to right
	ok = ok && tlv_write(65, 0xF4) && tlv_write(66, 0xF4);  // DAC volume -6 dB
	ok = ok && tlv_write(64, 0x00);                     // unmuted
	return ok;
}

// --- I2S stream ---

bool audio_init(int rate) {
	memset(ring, 0, sizeof ring);
	PIO pio;
	uint sm, offset;
	if (!pio_claim_free_sm_and_add_program_for_gpio_range(&i2s16_program, &pio, &sm, &offset, PIN_DIN, 4, true))
		return false;
	pio_gpio_init(pio, PIN_DIN);
	pio_gpio_init(pio, PIN_BCLK);
	pio_gpio_init(pio, PIN_BCLK + 1);
	pio_sm_set_consecutive_pindirs(pio, sm, PIN_DIN, 1, true);
	pio_sm_set_consecutive_pindirs(pio, sm, PIN_BCLK, 2, true);
	pio_sm_config c = i2s16_program_get_default_config(offset);
	sm_config_set_out_pins(&c, PIN_DIN, 1);
	sm_config_set_sideset_pins(&c, PIN_BCLK);
	sm_config_set_out_shift(&c, false, true, 32);
	sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
	float div = (float)clock_get_hz(clk_sys) / (64.0f * (float)rate);
	sm_config_set_clkdiv(&c, div);
	rate_actual = (float)clock_get_hz(clk_sys) / (64.0f * div);
	pio_sm_init(pio, sm, offset + i2s16_offset_entry_point, &c);

	dma_ch = dma_claim_unused_channel(true);
	dma_channel_config dc = dma_channel_get_default_config((uint)dma_ch);
	channel_config_set_transfer_data_size(&dc, DMA_SIZE_32);
	channel_config_set_read_increment(&dc, true);
	channel_config_set_write_increment(&dc, false);
	channel_config_set_ring(&dc, false, RING_BITS + 2);
	channel_config_set_dreq(&dc, pio_get_dreq(pio, sm, true));
	dma_channel_configure((uint)dma_ch, &dc, &pio->txf[sm], ring, dma_encode_endless_transfer_count(), true);
	pio_sm_set_enabled(pio, sm, true);
	wpos = RING / 4;                                // start with a quarter ring of silence queued

	return tlv_init(rate);
}

static inline uint32_t read_pos(void) {
	return (uint32_t)((dma_hw->ch[dma_ch].read_addr - (uintptr_t)ring) / 4) & (RING - 1);
}

int audio_queued(void) {
	return (int)((wpos - read_pos()) & (RING - 1));
}

void audio_write(const int16_t *s, int n) {
	uint32_t q = (wpos - read_pos()) & (RING - 1);
	if (q > RING * 3 / 4) {
		// the DMA overtook the writer: start again a little ahead of it
		underruns++;
		wpos = read_pos() + RING / 8;
		q = RING / 8;
	}
	for (int i = 0; i < n; i++) {
		if (q >= RING - 16) {
			dropped += (uint32_t)(n - i);
			break;
		}
		// the DAC plays the high half on the right output (see i2s.pio)
		ring[wpos & (RING - 1)] = ((uint32_t)(uint16_t)s[2 * i + 1] << 16) | (uint16_t)s[2 * i];
		wpos++;
		q++;
	}
}

float audio_rate(void) {
	return rate_actual;
}

void audio_stats(uint32_t *u, uint32_t *d) {
	*u = underruns;
	*d = dropped;
}
