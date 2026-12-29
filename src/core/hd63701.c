// HD63701 interpreter (see hd63701.h). Instruction set and cycle counts as
// MAME's hd63701 (6801 plus XGDX, SLP, AIM/OIM/EIM/TIM, TRAP on undefined).

#include "hd63701.h"

#include "platform.h"

#define CC_C 0x01
#define CC_V 0x02
#define CC_Z 0x04
#define CC_N 0x08
#define CC_I 0x10
#define CC_H 0x20

#define TCSR_OLVL 0x01
#define TCSR_IEDG 0x02
#define TCSR_ETOI 0x04
#define TCSR_EOCI 0x08
#define TCSR_EICI 0x10
#define TCSR_TOF  0x20
#define TCSR_OCF  0x40
#define TCSR_ICF  0x80

static const uint8_t cycles_63701[256] = {
	4, 1, 4, 4, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 4, 4, 4, 4, 1, 1, 2, 2, 4, 1, 4, 4, 4, 4,
	3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
	1, 1, 3, 3, 1, 1, 4, 4, 4, 5, 1, 10, 5, 7, 9, 12,
	1, 4, 4, 1, 1, 4, 1, 1, 1, 1, 1, 4, 1, 1, 4, 1,
	1, 4, 4, 1, 1, 4, 1, 1, 1, 1, 1, 4, 1, 1, 4, 1,
	6, 7, 7, 6, 6, 7, 6, 6, 6, 6, 6, 5, 6, 4, 3, 5,
	6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 4, 6, 4, 3, 5,
	2, 2, 2, 3, 2, 2, 2, 4, 2, 2, 2, 2, 3, 5, 3, 4,
	3, 3, 3, 4, 3, 3, 3, 3, 3, 3, 3, 3, 4, 5, 4, 4,
	4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
	4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 6, 5, 5,
	2, 2, 2, 3, 2, 2, 2, 4, 2, 2, 2, 2, 3, 4, 3, 4,
	3, 3, 3, 4, 3, 3, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4,
	4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
	4, 4, 4, 5, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
};

// --- internal registers ---

static void write_port(hd63701_t *c, int port) {
	if (!c->port_write)
		return;
	if (port == 1) {
		c->port_write(c->ctx, 1, (uint8_t)((c->port1 & c->ddr1) | (c->ddr1 ^ 0xff)));
	} else {
		uint8_t ddr = c->ddr2 & 0x1f, data = c->port2;
		if (ddr != 0x1f && ddr)
			data = (uint8_t)((c->port2 & ddr) | (ddr ^ 0xff));
		c->port_write(c->ctx, 2, data & 0x1f);
	}
}

static uint8_t PLATFORM_HOT(reg_read)(hd63701_t *c, uint8_t r) {
	switch (r) {
	case 0x02: {
		uint8_t in = c->port_read ? c->port_read(c->ctx, 1) : 0xff;
		return (uint8_t)((in & ~c->ddr1) | (c->port1 & c->ddr1));
	}
	case 0x03: {
		uint8_t in = c->port_read ? c->port_read(c->ctx, 2) : 0xff;
		return (uint8_t)((in & ~c->ddr2) | (c->port2 & c->ddr2));
	}
	case 0x08:
		c->pending_tcsr = 0;
		return c->tcsr;
	case 0x09:
		if (!(c->pending_tcsr & TCSR_TOF))
			c->tcsr &= ~TCSR_TOF;
		return (uint8_t)(c->counter >> 8);
	case 0x0a: return (uint8_t)c->counter;
	case 0x0b: return (uint8_t)(c->ocr >> 8);
	case 0x0c: return (uint8_t)c->ocr;
	case 0x0d:
		if (!(c->pending_tcsr & TCSR_ICF))
			c->tcsr &= ~TCSR_ICF;
		return (uint8_t)(c->icr >> 8);
	case 0x0e: return (uint8_t)c->icr;
	case 0x10: return c->rmcr;
	case 0x11: return c->trcsr;
	case 0x12: return 0;
	case 0x14: return c->rcr;
	default: return 0xff;
	}
}

static void PLATFORM_HOT(reg_write)(hd63701_t *c, uint8_t r, uint8_t v) {
	switch (r) {
	case 0x00:
		if (c->ddr1 != v) { c->ddr1 = v; write_port(c, 1); }
		break;
	case 0x01:
		if (c->ddr2 != v) { c->ddr2 = v; write_port(c, 2); }
		break;
	case 0x02: c->port1 = v; write_port(c, 1); break;
	case 0x03: c->port2 = v; write_port(c, 2); break;
	case 0x08:
		c->tcsr = (uint8_t)((v & 0x1f) | (c->tcsr & 0xe0));
		c->pending_tcsr &= c->tcsr;
		break;
	case 0x09:
		c->latch09 = v;
		c->counter = 0xfff8;
		break;
	case 0x0a:
		c->counter = (uint16_t)((c->latch09 << 8) | v);
		break;
	case 0x0b:
		if (!(c->pending_tcsr & TCSR_OCF))
			c->tcsr &= ~TCSR_OCF;
		c->ocr = (uint16_t)((c->ocr & 0x00ff) | (v << 8));
		break;
	case 0x0c:
		if (!(c->pending_tcsr & TCSR_OCF))
			c->tcsr &= ~TCSR_OCF;
		c->ocr = (uint16_t)((c->ocr & 0xff00) | v);
		break;
	case 0x10: c->rmcr = v; break;
	case 0x11: c->trcsr = (uint8_t)((c->trcsr & 0xe0) | (v & 0x1f)); break;
	case 0x14: c->rcr = v; break;
	default: break;
	}
}

// Advance the free-running counter, setting OCF / TOF on the way.
static inline void timer_advance(hd63701_t *c, int n) {
	uint16_t old = c->counter;
	if ((uint16_t)(c->ocr - old - 1) < (unsigned)n) {
		c->tcsr |= TCSR_OCF;
		c->pending_tcsr |= TCSR_OCF;
	}
	if ((unsigned)old + (unsigned)n > 0xffff) {
		c->tcsr |= TCSR_TOF;
		c->pending_tcsr |= TCSR_TOF;
	}
	c->counter = (uint16_t)(old + n);
}

// --- memory ---

static inline uint8_t rd8(hd63701_t *c, uint16_t a) {
	const uint8_t *p = c->rd[a >> 8];
	if (p)
		return p[a & 0xff];
	if (a < 0x100) {
		if (a >= 0x80)
			return c->ram[a & 0x7f];
		if (a < 0x20)
			return reg_read(c, (uint8_t)a);
		return 0;
	}
	return c->io_read(c->ctx, a);
}

static inline void wr8(hd63701_t *c, uint16_t a, uint8_t v) {
	uint8_t *p = c->wr[a >> 8];
	if (p) {
		p[a & 0xff] = v;
		return;
	}
	if (a < 0x100) {
		if (a >= 0x80)
			c->ram[a & 0x7f] = v;
		else if (a < 0x20)
			reg_write(c, (uint8_t)a, v);
		return;
	}
	c->io_write(c->ctx, a, v);
}

static inline uint16_t rd16(hd63701_t *c, uint16_t a) {
	uint16_t hi = rd8(c, a);
	return (uint16_t)((hi << 8) | rd8(c, (uint16_t)(a + 1)));
}

static inline void wr16(hd63701_t *c, uint16_t a, uint16_t v) {
	wr8(c, a, (uint8_t)(v >> 8));
	wr8(c, (uint16_t)(a + 1), (uint8_t)v);
}

static inline uint8_t fetch8(hd63701_t *c) { return rd8(c, c->pc++); }
static inline uint16_t fetch16(hd63701_t *c) { uint16_t v = rd16(c, c->pc); c->pc += 2; return v; }

static inline void push8(hd63701_t *c, uint8_t v) { wr8(c, c->s--, v); }
static inline void push16(hd63701_t *c, uint16_t v) { wr8(c, c->s--, (uint8_t)v); wr8(c, c->s--, (uint8_t)(v >> 8)); }
static inline uint8_t pull8(hd63701_t *c) { return rd8(c, ++c->s); }
static inline uint16_t pull16(hd63701_t *c) { uint16_t hi = rd8(c, ++c->s); return (uint16_t)((hi << 8) | rd8(c, ++c->s)); }

#define D_GET(c) ((uint16_t)(((c)->a << 8) | (c)->b))
#define D_SET(c, v) do { uint16_t _v = (v); (c)->a = (uint8_t)(_v >> 8); (c)->b = (uint8_t)_v; } while (0)

// --- flags ---

static inline void nz8(hd63701_t *c, uint8_t r) {
	c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z)) | (r & 0x80 ? CC_N : 0) | (r ? 0 : CC_Z));
}
static inline void nz16(hd63701_t *c, uint16_t r) {
	c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z)) | (r & 0x8000 ? CC_N : 0) | (r ? 0 : CC_Z));
}
// V = N xor C, after a shift
static inline void v_nxorc(hd63701_t *c) {
	if (!!(c->cc & CC_N) != !!(c->cc & CC_C))
		c->cc |= CC_V;
	else
		c->cc &= ~CC_V;
}

static inline uint8_t f_sub8(hd63701_t *c, uint8_t a, uint8_t m, int carry) {
	unsigned r = (unsigned)a - m - (unsigned)carry;
	c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
	if (r & 0x100) c->cc |= CC_C;
	if ((a ^ m) & (a ^ r) & 0x80) c->cc |= CC_V;
	nz8(c, (uint8_t)r);
	return (uint8_t)r;
}
static inline uint8_t f_add8(hd63701_t *c, uint8_t a, uint8_t m, int carry) {
	unsigned r = (unsigned)a + m + (unsigned)carry;
	c->cc &= ~(CC_H | CC_N | CC_Z | CC_V | CC_C);
	if (r & 0x100) c->cc |= CC_C;
	if (~(a ^ m) & (a ^ r) & 0x80) c->cc |= CC_V;
	if ((a ^ m ^ r) & 0x10) c->cc |= CC_H;
	nz8(c, (uint8_t)r);
	return (uint8_t)r;
}
static inline uint16_t f_sub16(hd63701_t *c, uint16_t a, uint16_t m) {
	uint32_t r = (uint32_t)a - m;
	c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
	if (r & 0x10000) c->cc |= CC_C;
	if ((a ^ m) & (a ^ r) & 0x8000) c->cc |= CC_V;
	nz16(c, (uint16_t)r);
	return (uint16_t)r;
}
static inline uint16_t f_add16(hd63701_t *c, uint16_t a, uint16_t m) {
	uint32_t r = (uint32_t)a + m;
	c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
	if (r & 0x10000) c->cc |= CC_C;
	if (~(a ^ m) & (a ^ r) & 0x8000) c->cc |= CC_V;
	nz16(c, (uint16_t)r);
	return (uint16_t)r;
}
static inline uint8_t f_logic(hd63701_t *c, uint8_t r) {
	c->cc &= ~CC_V;
	nz8(c, r);
	return r;
}
static inline uint16_t f_ld16(hd63701_t *c, uint16_t r) {
	c->cc &= ~CC_V;
	nz16(c, r);
	return r;
}

// read-modify-write group (low nibble of 0x40-0x7F)
static uint8_t PLATFORM_HOT(rmw)(hd63701_t *c, int op, uint8_t m) {
	uint8_t r;
	switch (op) {
	case 0x0:                                   // NEG
		r = (uint8_t)-m;
		c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
		if (m) c->cc |= CC_C;
		if (m == 0x80) c->cc |= CC_V;
		nz8(c, r);
		return r;
	case 0x3:                                   // COM
		r = (uint8_t)~m;
		c->cc = (uint8_t)((c->cc & ~(CC_V)) | CC_C);
		nz8(c, r);
		return r;
	case 0x4:                                   // LSR
		c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z | CC_V | CC_C)) | (m & 1));
		r = m >> 1;
		nz8(c, r);
		v_nxorc(c);
		return r;
	case 0x6:                                   // ROR
		r = (uint8_t)((m >> 1) | ((c->cc & CC_C) << 7));
		c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z | CC_V | CC_C)) | (m & 1));
		nz8(c, r);
		v_nxorc(c);
		return r;
	case 0x7:                                   // ASR
		r = (uint8_t)((m >> 1) | (m & 0x80));
		c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z | CC_V | CC_C)) | (m & 1));
		nz8(c, r);
		v_nxorc(c);
		return r;
	case 0x8:                                   // ASL
		r = (uint8_t)(m << 1);
		c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z | CC_V | CC_C)) | (m >> 7));
		nz8(c, r);
		v_nxorc(c);
		return r;
	case 0x9:                                   // ROL
		r = (uint8_t)((m << 1) | (c->cc & CC_C));
		c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z | CC_V | CC_C)) | (m >> 7));
		nz8(c, r);
		v_nxorc(c);
		return r;
	case 0xa:                                   // DEC
		r = (uint8_t)(m - 1);
		c->cc &= ~CC_V;
		if (m == 0x80) c->cc |= CC_V;
		nz8(c, r);
		return r;
	case 0xc:                                   // INC
		r = (uint8_t)(m + 1);
		c->cc &= ~CC_V;
		if (m == 0x7f) c->cc |= CC_V;
		nz8(c, r);
		return r;
	case 0xd:                                   // TST
		c->cc &= ~(CC_V | CC_C);
		nz8(c, m);
		return m;
	case 0xf:                                   // CLR
		c->cc = (uint8_t)((c->cc & ~(CC_N | CC_V | CC_C)) | CC_Z);
		return 0;
	default:
		return m;
	}
}

static void PLATFORM_HOT(enter_interrupt)(hd63701_t *c, uint16_t vector) {
	if (c->wait == 1) {
		c->icount -= 4;
	} else {
		push16(c, c->pc);
		push16(c, c->x);
		push8(c, c->a);
		push8(c, c->b);
		push8(c, c->cc);
		c->icount -= 12;
	}
	c->wait = 0;
	c->cc |= CC_I;
	c->pc = rd16(c, vector);
}

static int PLATFORM_HOT(check_interrupts)(hd63701_t *c) {
	if (c->nmi) {
		c->nmi = 0;
		enter_interrupt(c, 0xfffc);
		return 1;
	}
	uint8_t t = c->tcsr;
	int irq2 = ((t & (TCSR_EICI | TCSR_ICF)) == (TCSR_EICI | TCSR_ICF)) ||
	           ((t & (TCSR_EOCI | TCSR_OCF)) == (TCSR_EOCI | TCSR_OCF)) ||
	           ((t & (TCSR_ETOI | TCSR_TOF)) == (TCSR_ETOI | TCSR_TOF));
	if (!c->irq1 && !irq2)
		return 0;
	if (c->wait == 2)
		c->wait = 0;                            // SLP ends on any interrupt request
	if (c->cc & CC_I)
		return 0;
	if (c->irq1)
		enter_interrupt(c, 0xfff8);
	else if ((t & (TCSR_EICI | TCSR_ICF)) == (TCSR_EICI | TCSR_ICF))
		enter_interrupt(c, 0xfff6);
	else if ((t & (TCSR_EOCI | TCSR_OCF)) == (TCSR_EOCI | TCSR_OCF))
		enter_interrupt(c, 0xfff4);
	else
		enter_interrupt(c, 0xfff2);
	return 1;
}

void hd63701_reset(hd63701_t *c) {
	c->ddr1 = c->ddr2 = 0;
	c->port1 = c->port2 = 0;
	c->tcsr = c->pending_tcsr = 0;
	c->counter = 0;
	c->ocr = 0xffff;
	c->latch09 = 0;
	c->trcsr = 0x20;
	c->rmcr = 0;
	c->rcr = 0x40;
	c->wait = 0;
	c->nmi = 0;
	c->a = c->b = 0;
	c->x = 0;
	c->s = 0;
	c->cc = 0xc0 | CC_I;
	c->pc = rd16(c, 0xfffe);
}

static inline int branch_taken(uint8_t cc, uint8_t op) {
	int n = !!(cc & CC_N), z = !!(cc & CC_Z), v = !!(cc & CC_V), cy = !!(cc & CC_C);
	int t;
	switch ((op >> 1) & 7) {
	case 0: t = 1; break;
	case 1: t = !(cy | z); break;
	case 2: t = !cy; break;
	case 3: t = !z; break;
	case 4: t = !v; break;
	case 5: t = !n; break;
	case 6: t = !(n ^ v); break;
	default: t = !((n ^ v) | z); break;
	}
	return (op & 1) ? !t : t;
}

// operand address for the 0x80-0xFF groups (immediate: at pc, `size` bytes)
static inline uint16_t ea_mode(hd63701_t *c, uint8_t op, int size) {
	switch ((op >> 4) & 3) {
	case 0: { uint16_t ea = c->pc; c->pc += (uint16_t)size; return ea; }
	case 1: return fetch8(c);
	case 2: return (uint16_t)(c->x + fetch8(c));
	default: return fetch16(c);
	}
}

static void trap(hd63701_t *c) {
	c->pc--;
	enter_interrupt(c, 0xffee);
}

int PLATFORM_HOT(hd63701_execute)(hd63701_t *c, int cycles) {
	c->icount = cycles;
	if (c->halted) {
		c->cycles += (uint64_t)cycles;
		c->icount = 0;
		return cycles;
	}
	while (c->icount > 0) {
		int start = c->icount;
		check_interrupts(c);
		if (c->wait) {
			// waiting: let the timer run up to its next enabled event, or the
			// end of the slice
			int n = c->icount;
			if (c->tcsr & TCSR_EOCI) {
				int d = (uint16_t)(c->ocr - c->counter);
				if (d == 0)
					d = 0x10000;
				if (d < n)
					n = d;
			}
			if (c->tcsr & TCSR_ETOI) {
				int d = 0x10000 - c->counter;
				if (d < n)
					n = d;
			}
			timer_advance(c, n);
			c->icount -= n;
			continue;
		}
#ifdef NS1_PROFILE
		uint16_t prof_pc = c->pc;
#endif
		uint8_t op = fetch8(c);
		c->icount -= cycles_63701[op];
		switch (op) {
		case 0x01: break;                                       // NOP
		case 0x04: {                                            // LSRD
			uint16_t d = D_GET(c);
			c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z | CC_V | CC_C)) | (d & 1));
			d >>= 1;
			nz16(c, d);
			v_nxorc(c);
			D_SET(c, d);
			break;
		}
		case 0x05: {                                            // ASLD
			uint16_t d = D_GET(c);
			D_SET(c, f_add16(c, d, d));
			break;
		}
		case 0x06: c->cc = (uint8_t)(c->a | 0xc0); break;       // TAP
		case 0x07: c->a = c->cc; break;                         // TPA
		case 0x08: c->x++; c->cc = (uint8_t)((c->cc & ~CC_Z) | (c->x ? 0 : CC_Z)); break;
		case 0x09: c->x--; c->cc = (uint8_t)((c->cc & ~CC_Z) | (c->x ? 0 : CC_Z)); break;
		case 0x0a: c->cc &= ~CC_V; break;
		case 0x0b: c->cc |= CC_V; break;
		case 0x0c: c->cc &= ~CC_C; break;
		case 0x0d: c->cc |= CC_C; break;
		case 0x0e: c->cc &= ~CC_I; break;
		case 0x0f: c->cc |= CC_I; break;
		case 0x10: c->a = f_sub8(c, c->a, c->b, 0); break;      // SBA
		case 0x11: (void)f_sub8(c, c->a, c->b, 0); break;       // CBA
		case 0x12: case 0x13: c->x = (uint16_t)(c->x + rd8(c, (uint16_t)(c->s + 1))); break;
		case 0x16: c->b = f_logic(c, c->a); break;              // TAB
		case 0x17: c->a = f_logic(c, c->b); break;              // TBA
		case 0x18: { uint16_t t = c->x; c->x = D_GET(c); D_SET(c, t); break; }   // XGDX
		case 0x19: {                                            // DAA
			uint8_t a = c->a, msn = a & 0xf0, lsn = a & 0x0f;
			unsigned cf = 0;
			if (lsn > 9 || (c->cc & CC_H)) cf |= 0x06;
			if (msn > 0x80 && lsn > 9) cf |= 0x60;
			if (msn > 0x90 || (c->cc & CC_C)) cf |= 0x60;
			unsigned t = cf + a;
			c->cc &= ~(CC_N | CC_Z | CC_V);
			if (t & 0x100) c->cc |= CC_C;
			c->a = (uint8_t)t;
			nz8(c, c->a);
			break;
		}
		case 0x1a: c->wait = 2; break;                          // SLP
		case 0x1b: c->a = f_add8(c, c->a, c->b, 0); break;      // ABA
		case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
		case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e: case 0x2f: {
			int8_t o = (int8_t)fetch8(c);
			if (branch_taken(c->cc, op))
				c->pc = (uint16_t)(c->pc + o);
			break;
		}
		case 0x30: c->x = (uint16_t)(c->s + 1); break;          // TSX
		case 0x31: c->s++; break;                               // INS
		case 0x32: c->a = pull8(c); break;
		case 0x33: c->b = pull8(c); break;
		case 0x34: c->s--; break;                               // DES
		case 0x35: c->s = (uint16_t)(c->x - 1); break;          // TXS
		case 0x36: push8(c, c->a); break;
		case 0x37: push8(c, c->b); break;
		case 0x38: c->x = pull16(c); break;                     // PULX
		case 0x39: c->pc = pull16(c); break;                    // RTS
		case 0x3a: c->x = (uint16_t)(c->x + c->b); break;       // ABX
		case 0x3b:                                              // RTI
			c->cc = (uint8_t)(pull8(c) | 0xc0);
			c->b = pull8(c);
			c->a = pull8(c);
			c->x = pull16(c);
			c->pc = pull16(c);
			break;
		case 0x3c: push16(c, c->x); break;                      // PSHX
		case 0x3d: {                                            // MUL
			uint16_t r = (uint16_t)(c->a * c->b);
			D_SET(c, r);
			if (r & 0x80) c->cc |= CC_C; else c->cc &= ~CC_C;
			break;
		}
		case 0x3e:                                              // WAI
			push16(c, c->pc);
			push16(c, c->x);
			push8(c, c->a);
			push8(c, c->b);
			push8(c, c->cc);
			c->wait = 1;
			break;
		case 0x3f:                                              // SWI
			push16(c, c->pc);
			push16(c, c->x);
			push8(c, c->a);
			push8(c, c->b);
			push8(c, c->cc);
			c->cc |= CC_I;
			c->pc = rd16(c, 0xfffa);
			break;
		case 0x40: case 0x43: case 0x44: case 0x46: case 0x47: case 0x48: case 0x49:
		case 0x4a: case 0x4c: case 0x4d: case 0x4f:
			c->a = rmw(c, op & 0x0f, c->a);
			break;
		case 0x50: case 0x53: case 0x54: case 0x56: case 0x57: case 0x58: case 0x59:
		case 0x5a: case 0x5c: case 0x5d: case 0x5f:
			c->b = rmw(c, op & 0x0f, c->b);
			break;
		case 0x60: case 0x63: case 0x64: case 0x66: case 0x67: case 0x68: case 0x69:
		case 0x6a: case 0x6c: case 0x6d: case 0x6f:
		case 0x70: case 0x73: case 0x74: case 0x76: case 0x77: case 0x78: case 0x79:
		case 0x7a: case 0x7c: case 0x7d: case 0x7f: {
			uint16_t ea = op < 0x70 ? (uint16_t)(c->x + fetch8(c)) : fetch16(c);
			uint8_t r = rmw(c, op & 0x0f, rd8(c, ea));
			if ((op & 0x0f) != 0xd)
				wr8(c, ea, r);
			break;
		}
		case 0x6e: c->pc = (uint16_t)(c->x + fetch8(c)); break; // JMP ,X
		case 0x7e: c->pc = fetch16(c); break;                   // JMP ext
		case 0x61: case 0x62: case 0x65: case 0x6b:             // AIM/OIM/EIM/TIM ,X
		case 0x71: case 0x72: case 0x75: case 0x7b: {           // AIM/OIM/EIM/TIM dir
			uint8_t imm = fetch8(c);
			uint16_t ea = op < 0x70 ? (uint16_t)(c->x + fetch8(c)) : fetch8(c);
			uint8_t m = rd8(c, ea), r;
			switch (op & 0x0f) {
			case 0x1: r = m & imm; break;
			case 0x2: r = m | imm; break;
			case 0x5: r = m ^ imm; break;
			default: r = m & imm; break;
			}
			c->cc &= ~CC_V;
			nz8(c, r);
			if ((op & 0x0f) != 0xb)
				wr8(c, ea, r);
			break;
		}
		case 0x8d: { int8_t o = (int8_t)fetch8(c); push16(c, c->pc); c->pc = (uint16_t)(c->pc + o); break; }   // BSR
		case 0x9d: case 0xad: case 0xbd: { uint16_t ea = ea_mode(c, op, 0); push16(c, c->pc); c->pc = ea; break; } // JSR
		case 0x87: case 0x8f: case 0xc7: case 0xcd: case 0xcf:
		case 0x00: case 0x02: case 0x03: case 0x14: case 0x15: case 0x1c: case 0x1d: case 0x1e: case 0x1f:
		case 0x41: case 0x42: case 0x45: case 0x4b: case 0x4e:
		case 0x51: case 0x52: case 0x55: case 0x5b: case 0x5e:
			trap(c);
			break;
		default: {
			// 0x80-0xFF accumulator / 16-bit groups
			int isb = op >= 0xc0;
			uint8_t *acc = isb ? &c->b : &c->a;
			switch (op & 0x0f) {
			case 0x0: *acc = f_sub8(c, *acc, rd8(c, ea_mode(c, op, 1)), 0); break;
			case 0x1: (void)f_sub8(c, *acc, rd8(c, ea_mode(c, op, 1)), 0); break;
			case 0x2: *acc = f_sub8(c, *acc, rd8(c, ea_mode(c, op, 1)), c->cc & CC_C); break;
			case 0x3: {
				uint16_t m = rd16(c, ea_mode(c, op, 2));
				D_SET(c, isb ? f_add16(c, D_GET(c), m) : f_sub16(c, D_GET(c), m));
				break;
			}
			case 0x4: *acc = f_logic(c, *acc & rd8(c, ea_mode(c, op, 1))); break;
			case 0x5: (void)f_logic(c, *acc & rd8(c, ea_mode(c, op, 1))); break;
			case 0x6: *acc = f_logic(c, rd8(c, ea_mode(c, op, 1))); break;
			case 0x7: { uint16_t ea = ea_mode(c, op, 1); f_logic(c, *acc); wr8(c, ea, *acc); break; }
			case 0x8: *acc = f_logic(c, *acc ^ rd8(c, ea_mode(c, op, 1))); break;
			case 0x9: *acc = f_add8(c, *acc, rd8(c, ea_mode(c, op, 1)), c->cc & CC_C); break;
			case 0xa: *acc = f_logic(c, *acc | rd8(c, ea_mode(c, op, 1))); break;
			case 0xb: *acc = f_add8(c, *acc, rd8(c, ea_mode(c, op, 1)), 0); break;
			case 0xc:
				if (!isb) (void)f_sub16(c, c->x, rd16(c, ea_mode(c, op, 2)));         // CPX
				else D_SET(c, f_ld16(c, rd16(c, ea_mode(c, op, 2))));                // LDD
				break;
			case 0xd: { uint16_t ea = ea_mode(c, op, 2); uint16_t d = D_GET(c); f_ld16(c, d); wr16(c, ea, d); break; } // STD
			case 0xe:
				if (!isb) c->s = f_ld16(c, rd16(c, ea_mode(c, op, 2)));               // LDS
				else c->x = f_ld16(c, rd16(c, ea_mode(c, op, 2)));                    // LDX
				break;
			case 0xf: {
				uint16_t ea = ea_mode(c, op, 2);
				uint16_t v = isb ? c->x : c->s;                                         // STX / STS
				f_ld16(c, v);
				wr16(c, ea, v);
				break;
			}
			}
			break;
		}
		}
		timer_advance(c, start - c->icount);
#ifdef NS1_PROFILE
		if (c->prof)
			c->prof[prof_pc] += (uint32_t)(start - c->icount);
#endif
	}
	int used = cycles - c->icount;
	c->cycles += (uint64_t)used;
	return used;
}
