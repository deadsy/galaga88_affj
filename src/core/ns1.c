// Namco System 1 machine (see ns1.h). Hardware behaviour follows MAME's
// namcos1 driver (namcos1.cpp, namcos1_m.cpp, c117.cpp, namco_c116.cpp,
// namco_c123tmap.cpp, namcos1_sprite.cpp).

#include "ns1.h"

#include <string.h>

#include "platform.h"
#include "romblob.h"

enum { CPU_MAIN, CPU_SUB, CPU_SOUND, CPU_MCU };

#define KEY_ID 0x31             // CUS153 (Galaga '88)

// --- sound: render up to the current time ---

static int32_t PLATFORM_HOT(current_cycle)(ns1_t *m) {
	int32_t done = 0;
	if (m->cur >= 0) {
		int32_t ic = m->cur == CPU_MCU ? m->mcu.icount : m->cpu[m->cur].icount;
		done = m->cur_target - ic;
		if (done < 0)
			done = 0;
	}
	int32_t t = m->frame_cycle + done;
	return t > NS1_FRAME_CYCLES ? NS1_FRAME_CYCLES : t;
}

#define CHUNK 256

static void PLATFORM_HOT(sound_update_to)(ns1_t *m, int pos) {
	if (!m->snd_out)
		return;
	if (pos > m->snd_n)
		pos = m->snd_n;
	while (m->snd_pos < pos) {
		int n = pos - m->snd_pos;
		if (n > CHUNK)
			n = CHUNK;
		static int32_t ym[CHUNK * 2], c30[CHUNK * 2];   // not on the stack: 4 KB
		memset(ym, 0, sizeof(int32_t) * 2 * (unsigned)n);
		memset(c30, 0, sizeof(int32_t) * 2 * (unsigned)n);
		ym2151_render(&m->ym, ym, n);
		cus30_render(&m->c30, c30, n);
		int32_t dac = ((int32_t)m->dac[0] - 128) * (m->dac_gain[0] + 1) +
		              ((int32_t)m->dac[1] - 128) * (m->dac_gain[1] + 1);
		dac *= 32;
		int16_t *o = m->snd_out + 2 * m->snd_pos;
		for (int i = 0; i < 2 * n; i++) {
			// MAME's mix: YM 0.5, CUS30 0.5 (of 1/1024 units), DACs 0.5 x gain
			int32_t v = (ym[i] >> 1) + c30[i] * 16 + dac;
			v = (v * 3) >> 2;
			// DC blocker (the voice DACs idle off centre): y = x - x1 + y1 * (1 - 2^-10)
			int c = i & 1;
			int32_t y = v - m->dc_x[c] + m->dc_y[c] - (m->dc_y[c] >> 10);
			m->dc_x[c] = v;
			m->dc_y[c] = y;
			o[i] = (int16_t)(y < -32768 ? -32768 : y > 32767 ? 32767 : y);
		}
		m->snd_pos += n;
	}
}

static void PLATFORM_HOT(sound_update)(ns1_t *m) {
	if (!m->snd_out)
		return;
	int32_t t = current_cycle(m);
	int pos = (int)(((int64_t)t * m->snd_n) / NS1_FRAME_CYCLES);
	sound_update_to(m, pos);
}

// --- C117 virtual address space (main and sub CPUs) ---

// the 256-byte page at virtual address va: direct pointers, or NULL for I/O
static void PLATFORM_HOT(vpage)(ns1_t *m, uint32_t va, const uint8_t **rd, uint8_t **wr) {
	va &= 0x7fff00;
	if (va >= 0x400000) {
		uint32_t slot = (va - 0x400000) >> 19;
		*rd = (m->main_present >> slot) & 1 ? m->rom_main + slot * 0x10000 + (va & 0xff00) : m->zero_page;
		*wr = m->junk_page;
		return;
	}
	*rd = m->zero_page;
	*wr = m->junk_page;
	if (va >= 0x300000) {
		if (va < 0x308000)
			*rd = *wr = m->work_ram + (va & 0x7fff);
		return;
	}
	switch (va >> 15) {
	case 0x2e0000 >> 15:                            // palette + C116 registers
		if ((va & 0x1800) == 0x1800)
			*rd = NULL, *wr = NULL;
		else
			*rd = *wr = m->pal_ram + (va & 0x7fff);
		return;
	case 0x2f0000 >> 15:                            // tilemap RAM
		*rd = *wr = m->vram + (va & 0x7fff);
		return;
	case 0x2f8000 >> 15:
		if (va < 0x2fa000) {                        // key chip
			*rd = NULL, *wr = NULL;
		} else if (va >= 0x2fc000 && va < 0x2fd000) {
			*rd = m->spr_ram + (va & 0xfff);
			*wr = (va & 0xfff) == 0xf00 ? NULL : m->spr_ram + (va & 0xfff);   // sprite control regs
		} else if (va >= 0x2fd000 && va < 0x2fe000) {   // tilemap control
			*rd = NULL, *wr = NULL;
		} else if (va >= 0x2fe000 && va < 0x2ff000) {   // CUS30
			uint32_t o = va & 0x3ff;
			if ((o & 0x300) == 0x100)
				*rd = NULL, *wr = NULL;
			else
				*rd = *wr = m->cus30_ram + o;
		} else if (va >= 0x2ff000) {                // tri-port RAM
			*rd = *wr = m->tri_ram + (va & 0x7ff);
		}
		return;
	default:
		return;
	}
}

static void PLATFORM_HOT(map_bank)(ns1_t *m, int cpu, int b) {
	m6809_t *c = &m->cpu[cpu];
	uint32_t base = m->bank[cpu][b];
	const uint8_t **rd = &c->rd[b * 32];
	uint8_t **wr = &c->wr[b * 32];
	// whole-bank fast paths: ROM, work RAM, tilemap RAM, nothing
	const uint8_t *src = NULL;
	uint8_t *ram = NULL;
	if (base >= 0x400000) {
		uint32_t slot = (base - 0x400000) >> 19;
		if ((m->main_present >> slot) & 1)
			src = m->rom_main + slot * 0x10000 + (base & 0xe000);
	} else if (base >= 0x300000 && base < 0x308000) {
		ram = m->work_ram + (base & 0x7fff);
	} else if (base >= 0x2f0000 && base < 0x2f8000) {
		ram = m->vram + (base & 0x7fff);
	} else if (base < 0x2e0000 || (base >= 0x2e8000 && base < 0x2f0000) || base >= 0x308000) {
		src = NULL;                                 // unmapped
	} else {
		for (int p = 0; p < 32; p++) {
			const uint8_t *r;
			uint8_t *w;
			vpage(m, base + (uint32_t)p * 256, &r, &w);
			rd[p] = r;
			wr[p] = w;
		}
		goto done;
	}
	for (int p = 0; p < 32; p++) {
		if (ram) {
			rd[p] = ram + p * 256;
			wr[p] = ram + p * 256;
		} else {
			rd[p] = src ? src + p * 256 : m->zero_page;
			wr[p] = m->junk_page;
		}
	}
done:
	if (b == 7)
		for (int p = 0; p < 32; p++)
			wr[p] = NULL;                           // E000-FFFF writes go to the C117
}

static uint8_t key_read(ns1_t *m, uint32_t off) {
	m->key_num_high = 0;
	switch (off) {
	case 0: return (uint8_t)(m->key_remainder >> 8);
	case 1: return (uint8_t)m->key_remainder;
	case 2: return (uint8_t)(m->key_quotient >> 8);
	case 3: return (uint8_t)m->key_quotient;
	case 4: return KEY_ID;
	default: return 0;
	}
}

static void key_write(ns1_t *m, uint32_t off, uint8_t v) {
	if (off >= 5)
		return;
	m->key[off] = v;
	if (off == 3) {
		uint32_t d = ((uint32_t)m->key[0] << 8) | m->key[1];
		uint32_t n = (m->key_num_high << 16) | ((uint32_t)m->key[2] << 8) | m->key[3];
		if (d) {
			m->key_quotient = n / d;
			m->key_remainder = n % d;
		} else {
			m->key_quotient = 0xffff;
			m->key_remainder = 0;
		}
		m->key_num_high = ((uint32_t)m->key[2] << 8) | m->key[3];
	}
}

static uint8_t PLATFORM_HOT(virt_read)(ns1_t *m, uint32_t va) {
	if (va >= 0x2e0000 && va < 0x2e8000) {          // C116 registers
		int reg = (va & 0xf) >> 1;
		return (va & 1) ? (uint8_t)m->c116[reg] : (uint8_t)(m->c116[reg] >> 8);
	}
	if (va >= 0x2f8000 && va < 0x2fa000)
		return key_read(m, va - 0x2f8000);
	if (va >= 0x2fd000 && va < 0x2fe000)
		return m->ctrl[va & 0x1f];
	if (va >= 0x2fe000 && va < 0x2ff000) {
		uint32_t o = va & 0x3ff;
		if (o >= 0x100 && o < 0x140 && (o & 7) == 5) {
			sound_update(m);
			return cus30_position(&m->c30, (int)((o - 0x100) >> 3));
		}
		return m->cus30_ram[o];
	}
	return 0;
}

static void PLATFORM_HOT(virt_write)(ns1_t *m, uint32_t va, uint8_t v) {
	if (va >= 0x2e0000 && va < 0x2e8000) {
		int reg = (va & 0xf) >> 1;
		if (va & 1)
			m->c116[reg] = (uint16_t)((m->c116[reg] & 0xff00) | v);
		else
			m->c116[reg] = (uint16_t)((m->c116[reg] & 0x00ff) | (v << 8));
		return;
	}
	if (va >= 0x2f8000 && va < 0x2fa000) {
		key_write(m, va - 0x2f8000, v);
		return;
	}
	if (va >= 0x2fc000 && va < 0x2fd000) {          // sprite control page
		uint32_t o = va & 0xfff;
		m->spr_ram[o] = v;
		if (o == 0xff2)
			m->copy_sprites = 1;
		if (o == 0xff6)
			m->flip = v & 1;
		return;
	}
	if (va >= 0x2fd000 && va < 0x2fe000) {
		m->ctrl[va & 0x1f] = v;
		return;
	}
	if (va >= 0x2fe000 && va < 0x2ff000) {
		uint32_t o = va & 0x3ff;
		if (o >= 0x100 && o < 0x140 && m->cus30_ram[o] != v)
			sound_update(m);
		m->cus30_ram[o] = v;
		return;
	}
}

static void set_subres(ns1_t *m, int run);

static void PLATFORM_HOT(c117_write)(ns1_t *m, int cpu, uint16_t a, uint8_t v) {
	int reg = (a >> 9) & 0xf;
	switch (reg) {
	case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: {
		uint32_t *bank = &m->bank[cpu][reg];
		if (!(a & 1))
			*bank = (*bank & 0x1fe000) | ((uint32_t)(v & 3) * 0x200000);
		else
			*bank = (*bank & 0x600000) | ((uint32_t)v * 0x2000);
		map_bank(m, cpu, reg);
		break;
	}
	case 8:                                         // F000: SUBRES
		if (cpu == CPU_MAIN)
			set_subres(m, v & 1);
		break;
	case 9:                                         // F200: watchdog
		break;
	case 11:                                        // F600: IRQ ack
		m->cpu[cpu].irq = 0;
		break;
	case 12:                                        // F800: FIRQ ack
		m->cpu[cpu].firq = 0;
		break;
	case 13:                                        // FA00: FIRQ to the sub CPU
		if (cpu == CPU_MAIN)
			m->cpu[CPU_SUB].firq = 1;
		break;
	case 14:                                        // FC00: sub CPU's bank 7
		if (cpu == CPU_MAIN) {
			m->bank[CPU_SUB][7] = 0x600000 | ((uint32_t)v * 0x2000);
			map_bank(m, CPU_SUB, 7);
		}
		break;
	default:
		break;
	}
}

static uint8_t PLATFORM_HOT(main_io_read)(void *ctx, uint16_t a) {
	ns1_t *m = ctx;
	return virt_read(m, m->bank[CPU_MAIN][a >> 13] | (a & 0x1fff));
}
static uint8_t PLATFORM_HOT(sub_io_read)(void *ctx, uint16_t a) {
	ns1_t *m = ctx;
	return virt_read(m, m->bank[CPU_SUB][a >> 13] | (a & 0x1fff));
}
static void PLATFORM_HOT(main_io_write)(void *ctx, uint16_t a, uint8_t v) {
	ns1_t *m = ctx;
	if (a >= 0xe000)
		c117_write(m, CPU_MAIN, a, v);
	else
		virt_write(m, m->bank[CPU_MAIN][a >> 13] | (a & 0x1fff), v);
}
static void PLATFORM_HOT(sub_io_write)(void *ctx, uint16_t a, uint8_t v) {
	ns1_t *m = ctx;
	if (a >= 0xe000)
		c117_write(m, CPU_SUB, a, v);
	else
		virt_write(m, m->bank[CPU_SUB][a >> 13] | (a & 0x1fff), v);
}

// --- sound CPU ---

static void map_sound_bank(ns1_t *m) {
	m6809_t *c = &m->cpu[CPU_SOUND];
	const uint8_t *base = m->rom_audio + (uint32_t)m->sound_bank * 0x4000;
	for (int p = 0; p < 0x40; p++)
		c->rd[p] = base + p * 256;
}

static uint8_t PLATFORM_HOT(sound_io_read)(void *ctx, uint16_t a) {
	ns1_t *m = ctx;
	if ((a & 0xff00) == 0x4000) {
		if (a & 1) {
			sound_update(m);
			return ym2151_status(&m->ym);
		}
		return 0xff;
	}
	if (a >= 0x5000 && a < 0x6000)
		return virt_read(m, 0x2fe000 | (a & 0x3ff));
	return 0;
}

static void PLATFORM_HOT(sound_io_write)(void *ctx, uint16_t a, uint8_t v) {
	ns1_t *m = ctx;
	if ((a & 0xff00) == 0x4000) {
		if (a < 0x4002) {
			if (a & 1)
				sound_update(m);
			ym2151_write(&m->ym, a & 1, v);
		}
		return;
	}
	if (a >= 0x5000 && a < 0x6000) {
		virt_write(m, 0x2fe000 | (a & 0x3ff), v);
		return;
	}
	if ((a & 0xf000) == 0xc000) {
		if (a < 0xc002) {
			m->sound_bank = (v & 0x70) >> 4;
			map_sound_bank(m);
		}
		return;
	}
	if ((a & 0xf000) == 0xe000) {
		m->cpu[CPU_SOUND].irq = 0;
		return;
	}
}

// --- MCU ---

static void map_mcu_bank(ns1_t *m) {
	int e = m->mcu_bank;
	const uint8_t *base = m->rom_voice + (uint32_t)(e >> 2) * 0x10000 + (uint32_t)(e & 1) * 0x8000;
	for (int p = 0; p < 0x80; p++)
		m->mcu.rd[0x40 + p] = base + p * 256;
}

static uint8_t PLATFORM_HOT(mcu_io_read)(void *ctx, uint16_t a) {
	ns1_t *m = ctx;
	if ((a & 0xfc00) == 0x1000) {                   // DIP switches through the LS157
		if ((a & 0xfffc) != 0x1000)
			return 0;
		uint8_t sel = (a & 2) ? (uint8_t)(m->dipsw >> 4) : (uint8_t)(m->dipsw & 0x0f);
		uint8_t r = (uint8_t)(((sel & 1) << 3) | ((sel & 2) << 1) | ((sel & 4) >> 1) | ((sel & 8) >> 3));
		return 0xf0 | r;
	}
	if (a == 0x1400)
		return m->in_p1;
	if (a == 0x1401)
		return m->in_p2;
	return 0;
}

static void PLATFORM_HOT(mcu_io_write)(void *ctx, uint16_t a, uint8_t v) {
	ns1_t *m = ctx;
	switch (a & 0xfc00) {
	case 0xc000:                                    // tri-port RAM: the 0xC000 kludge
		if (a == 0xc000) {
			if (m->mcu_patch == 0xa6)
				return;
			m->mcu_patch = v;
		}
		m->tri_ram[a & 0x7ff] = v;
		return;
	case 0xd000:
		if (m->dac[0] != v) {
			sound_update(m);
			m->dac[0] = v;
		}
		return;
	case 0xd400:
		if (m->dac[1] != v) {
			sound_update(m);
			m->dac[1] = v;
		}
		return;
	case 0xd800: {
		int bank;
		switch (v & 0xfc) {
		case 0xf8: bank = 0; v ^= 2; break;
		case 0xf4: bank = 4; break;
		case 0xec: bank = 8; break;
		case 0xdc: bank = 12; break;
		case 0xbc: bank = 16; break;
		case 0x7c: bank = 20; break;
		default: bank = 0; break;
		}
		m->mcu_bank = (uint8_t)(bank + (v & 3));
		map_mcu_bank(m);
		return;
	}
	case 0xf000:
	case 0xf400:
	case 0xf800:
	case 0xfc00:
		if (a < 0xf400)
			m->mcu.irq1 = 0;
		return;
	default:
		return;
	}
}

static uint8_t mcu_port_read(void *ctx, int port) {
	ns1_t *m = ctx;
	return port == 1 ? m->in_coin : 0xff;
}

static void mcu_port_write(void *ctx, int port, uint8_t v) {
	ns1_t *m = ctx;
	if (port == 2) {
		uint8_t g0 = (uint8_t)((((v >> 2) & 1) << 1) | (v & 1));
		uint8_t g1 = (uint8_t)((((v >> 4) & 1) << 1) | ((v >> 3) & 1));
		if (g0 != m->dac_gain[0] || g1 != m->dac_gain[1]) {
			sound_update(m);
			m->dac_gain[0] = g0;
			m->dac_gain[1] = g1;
		}
	}
}

// --- reset lines ---

static void set_subres(ns1_t *m, int run) {
	if (run == m->subres)
		return;
	m->subres = (uint8_t)run;
	m->mcu_patch = 0;
	if (run) {
		m->cpu[CPU_SUB].halted = 0;
		m6809_reset(&m->cpu[CPU_SUB]);
		m->cpu[CPU_SOUND].halted = 0;
		m6809_reset(&m->cpu[CPU_SOUND]);
		m->mcu.halted = 0;
		hd63701_reset(&m->mcu);
	} else {
		m->cpu[CPU_SUB].halted = 1;
		m->cpu[CPU_SOUND].halted = 1;
		m->mcu.halted = 1;
	}
}

// --- setup ---

int ns1_init(ns1_t *m, const uint8_t *blob) {
	const romblob_header_t *h = (const romblob_header_t *)blob;
	if (memcmp(h->magic, "NS1R", 4) != 0 || h->version != 1)
		return -1;
	memset(m, 0, sizeof *m);
	m->rom_main = blob + h->region[ROM_MAIN].offset;
	m->rom_audio = blob + h->region[ROM_AUDIO].offset;
	m->rom_mcu = blob + h->region[ROM_MCU].offset;
	m->rom_voice = blob + h->region[ROM_VOICE].offset;
	m->rom_mask = blob + h->region[ROM_MASK].offset;
	m->rom_chr = blob + h->region[ROM_CHR].offset;
	m->rom_obj = blob + h->region[ROM_OBJ].offset;
	m->main_present = h->main_present;
	m->flags = h->flags;
	m->in_p1 = m->in_p2 = 0xff;
	m->in_coin = 0xf8;
	m->dipsw = 0xff;
	m->cur = -1;
	// YM2151 native samples (clock / 64) per slice, 16.16
	m->ym_q16_per_slice = (int32_t)(((uint64_t)3579545 * NS1_SLICE * 65536) / (64ull * NS1_CPU_HZ));
	ns1_reset(m);
	return 0;
}

void ns1_reset(ns1_t *m) {
	memset(m->work_ram, 0, sizeof m->work_ram);
	memset(m->tri_ram, 0, sizeof m->tri_ram);
	memset(m->snd_ram, 0, sizeof m->snd_ram);
	memset(m->cus30_ram, 0, sizeof m->cus30_ram);
	memset(m->key, 0, sizeof m->key);
	m->key_quotient = m->key_remainder = m->key_num_high = 0;
	m->mcu_patch = 0;
	m->copy_sprites = 0;
	m->dac[0] = m->dac[1] = 0x80;
	m->dac_gain[0] = m->dac_gain[1] = 0;
	ym2151_init(&m->ym);
	cus30_init(&m->c30, m->cus30_ram, NS1_AUDIO_RATE);
	memset(m->debt, 0, sizeof m->debt);

	// main and sub CPUs on the C117
	for (int i = 0; i < 2; i++) {
		m6809_t *c = &m->cpu[i];
		memset(c, 0, sizeof *c);
		c->ctx = m;
		c->io_read = i ? sub_io_read : main_io_read;
		c->io_write = i ? sub_io_write : main_io_write;
		for (int b = 0; b < 8; b++)
			m->bank[i][b] = 0;
		m->bank[i][0] = 0x180 * 0x2000;
		m->bank[i][7] = 0x3ff * 0x2000;
	}
	m->bank[CPU_MAIN][1] = 0x180 * 0x2000;
	for (int i = 0; i < 2; i++)
		for (int b = 0; b < 8; b++)
			map_bank(m, i, b);

	// sound CPU
	m6809_t *s = &m->cpu[CPU_SOUND];
	memset(s, 0, sizeof *s);
	s->ctx = m;
	s->io_read = sound_io_read;
	s->io_write = sound_io_write;
	for (int p = 0; p < 256; p++) {
		s->rd[p] = NULL;
		s->wr[p] = NULL;
	}
	m->sound_bank = 0;
	map_sound_bank(m);
	for (int p = 0; p < 0x40; p++)
		s->wr[p] = m->junk_page;
	for (int p = 0x50; p < 0x60; p++) {
		uint32_t o = (uint32_t)(p & 3) * 256;
		if (o != 0x100)
			s->rd[p] = s->wr[p] = m->cus30_ram + o;
	}
	for (int p = 0x70; p < 0x80; p++)
		s->rd[p] = s->wr[p] = m->tri_ram + (p & 7) * 256;
	for (int p = 0x80; p < 0xa0; p++)
		s->rd[p] = s->wr[p] = m->snd_ram + (p - 0x80) * 256;
	for (int p = 0xa0; p < 0xc0; p++) {
		s->rd[p] = m->zero_page;
		s->wr[p] = m->junk_page;
	}
	for (int p = 0xc0; p < 0x100; p++)
		s->rd[p] = m->rom_audio + (p - 0xc0) * 256;

	// MCU
	hd63701_t *u = &m->mcu;
	memset(u, 0, sizeof *u);
	u->ctx = m;
	u->io_read = mcu_io_read;
	u->io_write = mcu_io_write;
	u->port_read = mcu_port_read;
	u->port_write = mcu_port_write;
	for (int p = 1; p < 256; p++) {
		u->rd[p] = m->zero_page;
		u->wr[p] = m->junk_page;
	}
	u->rd[0] = u->wr[0] = NULL;                     // internal
	u->rd[0x10] = u->rd[0x14] = NULL;               // DIP switches, controls
	m->mcu_bank = 0;
	map_mcu_bank(m);
	for (int p = 0xc0; p < 0xc8; p++) {
		u->rd[p] = m->tri_ram + (p - 0xc0) * 256;
		u->wr[p] = m->tri_ram + (p - 0xc0) * 256;
	}
	u->wr[0xc0] = NULL;                             // the 0xC000 kludge
	for (int p = 0xc8; p < 0xd0; p++)
		u->rd[p] = u->wr[p] = m->eeprom + (p - 0xc8) * 256;
	for (int p = 0xd0; p < 0xe0; p++)
		u->wr[p] = NULL;
	for (int p = 0xf0; p < 0x100; p++) {
		u->rd[p] = m->rom_mcu + (p - 0xf0) * 256;
		u->wr[p] = NULL;
	}

	// reset: the C117 holds the sub CPUs in reset and restarts the main CPU
	m->subres = 1;
	set_subres(m, 0);
	m6809_reset(&m->cpu[CPU_MAIN]);
}

void ns1_palette_rgb(const ns1_t *m, uint32_t *rgb) {
	for (uint32_t i = 0; i < 0x2000; i++) {
		uint32_t o = ((i & 0x1800) << 2) | (i & 0x7ff);
		rgb[i] = ((uint32_t)m->pal_ram[o] << 16) | ((uint32_t)m->pal_ram[o + 0x800] << 8) | m->pal_ram[o + 0x1000];
	}
	rgb[NS1_BLACK] = 0;
}

// --- frame ---

static void PLATFORM_HOT(run_slice)(ns1_t *m) {
	for (int i = 0; i < 4; i++) {
		int32_t target = NS1_SLICE - m->debt[i];
		if (target <= 0) {
			m->debt[i] -= NS1_SLICE;
			continue;
		}
		m->cur = i;
		m->cur_target = target;
		int used = i == CPU_MCU ? hd63701_execute(&m->mcu, target) : m6809_execute(&m->cpu[i], target);
		m->debt[i] = used - target;
	}
	m->cur = -1;
	m->cpu[CPU_SOUND].firq = (uint8_t)ym2151_timers(&m->ym, m->ym_q16_per_slice);
	m->frame_cycle += NS1_SLICE;
}

static void run_lines(ns1_t *m, int lines) {
	int slices = lines * NS1_LINE_CYCLES / NS1_SLICE;
	for (int i = 0; i < slices; i++)
		run_slice(m);
}

void ns1_frame_start(ns1_t *m, ns1_video_t *video) {
	// line 240: vertical blank starts
	if (m->copy_sprites) {
		for (int i = 0x800; i < 0x1000; i += 16)
			for (int j = 10; j < 16; j++)
				m->spr_ram[i + j] = m->spr_ram[i + j - 6];
		m->copy_sprites = 0;
	}
	if (video) {
		memcpy(video->vram, m->vram, sizeof video->vram);
		memcpy(video->ctrl, m->ctrl, sizeof video->ctrl);
		memcpy(video->spr, m->spr_ram + 0x800, sizeof video->spr);
		memcpy(video->c116, m->c116, sizeof video->c116);
		video->flip = m->flip;
	}
}

void ns1_frame_run(ns1_t *m, int16_t *audio, int nsamples) {
	m->snd_out = audio;
	m->snd_n = audio ? nsamples : 0;
	m->snd_pos = 0;
	m->frame_cycle = 0;

	m->cpu[CPU_MAIN].irq = 1;
	m->cpu[CPU_SUB].irq = 1;
	run_lines(m, 40);                               // lines 240-263, 0-15

	// line 16: vertical blank ends
	m->cpu[CPU_SOUND].irq = 1;
	m->mcu.irq1 = 1;
	run_lines(m, 224);                              // lines 16-239

	if (audio)
		sound_update_to(m, nsamples);
	m->snd_out = NULL;
	m->frame++;
}

void ns1_run_frame(ns1_t *m, ns1_video_t *video, int16_t *audio, int nsamples) {
	ns1_frame_start(m, video);
	ns1_frame_run(m, audio, nsamples);
}
