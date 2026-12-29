// Motorola 6809 interpreter (see m6809.h). Cycle counts are the MC6809E's.

#include "m6809.h"

#include <stddef.h>

#include "platform.h"

#define CC_C M6809_CC_C
#define CC_V M6809_CC_V
#define CC_Z M6809_CC_Z
#define CC_N M6809_CC_N
#define CC_I M6809_CC_I
#define CC_H M6809_CC_H
#define CC_F M6809_CC_F
#define CC_E M6809_CC_E

static inline uint8_t rd8(m6809_t *c, uint16_t a) {
	const uint8_t *p = c->rd[a >> 8];
	return p ? p[a & 0xff] : c->io_read(c->ctx, a);
}

static inline void wr8(m6809_t *c, uint16_t a, uint8_t v) {
	uint8_t *p = c->wr[a >> 8];
	if (p)
		p[a & 0xff] = v;
	else
		c->io_write(c->ctx, a, v);
}

static inline uint16_t rd16(m6809_t *c, uint16_t a) {
	uint16_t hi = rd8(c, a);
	return (uint16_t)((hi << 8) | rd8(c, (uint16_t)(a + 1)));
}

static inline void wr16(m6809_t *c, uint16_t a, uint16_t v) {
	wr8(c, a, (uint8_t)(v >> 8));
	wr8(c, (uint16_t)(a + 1), (uint8_t)v);
}

static inline uint8_t fetch8(m6809_t *c) {
	return rd8(c, c->pc++);
}

static inline uint16_t fetch16(m6809_t *c) {
	uint16_t v = rd16(c, c->pc);
	c->pc += 2;
	return v;
}

#define D_GET(c) ((uint16_t)(((c)->a << 8) | (c)->b))
#define D_SET(c, v) do { uint16_t _v = (v); (c)->a = (uint8_t)(_v >> 8); (c)->b = (uint8_t)_v; } while (0)

// --- stack ---

static inline void pushs8(m6809_t *c, uint8_t v) { wr8(c, --c->s, v); }
static inline void pushs16(m6809_t *c, uint16_t v) { wr8(c, --c->s, (uint8_t)v); wr8(c, --c->s, (uint8_t)(v >> 8)); }
static inline uint8_t puls8(m6809_t *c) { return rd8(c, c->s++); }
static inline uint16_t puls16(m6809_t *c) { uint16_t hi = rd8(c, c->s++); return (uint16_t)((hi << 8) | rd8(c, c->s++)); }
static inline void pushu8(m6809_t *c, uint8_t v) { wr8(c, --c->u, v); }
static inline void pushu16(m6809_t *c, uint16_t v) { wr8(c, --c->u, (uint8_t)v); wr8(c, --c->u, (uint8_t)(v >> 8)); }
static inline uint8_t pulu8(m6809_t *c) { return rd8(c, c->u++); }
static inline uint16_t pulu16(m6809_t *c) { uint16_t hi = rd8(c, c->u++); return (uint16_t)((hi << 8) | rd8(c, c->u++)); }

static void PLATFORM_HOT(push_all)(m6809_t *c) {
	pushs16(c, c->pc);
	pushs16(c, c->u);
	pushs16(c, c->y);
	pushs16(c, c->x);
	pushs8(c, c->dp);
	pushs8(c, c->b);
	pushs8(c, c->a);
	pushs8(c, c->cc);
}

// --- flags ---

static inline void nz8(m6809_t *c, uint8_t r) {
	c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z)) | (r & 0x80 ? CC_N : 0) | (r ? 0 : CC_Z));
}

static inline void nz16(m6809_t *c, uint16_t r) {
	c->cc = (uint8_t)((c->cc & ~(CC_N | CC_Z)) | (r & 0x8000 ? CC_N : 0) | (r ? 0 : CC_Z));
}

static inline uint8_t op_neg(m6809_t *c, uint8_t m) {
	uint8_t r = (uint8_t)-m;
	c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
	if (m == 0x80) c->cc |= CC_V;
	if (m) c->cc |= CC_C;
	nz8(c, r);
	return r;
}
static inline uint8_t op_com(m6809_t *c, uint8_t m) {
	uint8_t r = (uint8_t)~m;
	c->cc = (uint8_t)((c->cc & ~CC_V) | CC_C);
	nz8(c, r);
	return r;
}
static inline uint8_t op_lsr(m6809_t *c, uint8_t m) {
	c->cc = (uint8_t)((c->cc & ~(CC_C)) | (m & 1));
	uint8_t r = m >> 1;
	nz8(c, r);
	return r;
}
static inline uint8_t op_ror(m6809_t *c, uint8_t m) {
	uint8_t r = (uint8_t)((m >> 1) | ((c->cc & CC_C) << 7));
	c->cc = (uint8_t)((c->cc & ~CC_C) | (m & 1));
	nz8(c, r);
	return r;
}
static inline uint8_t op_asr(m6809_t *c, uint8_t m) {
	uint8_t r = (uint8_t)((m >> 1) | (m & 0x80));
	c->cc = (uint8_t)((c->cc & ~CC_C) | (m & 1));
	nz8(c, r);
	return r;
}
static inline uint8_t op_asl(m6809_t *c, uint8_t m) {
	uint8_t r = (uint8_t)(m << 1);
	c->cc &= ~(CC_C | CC_V);
	if (m & 0x80) c->cc |= CC_C;
	if ((m ^ (m << 1)) & 0x80) c->cc |= CC_V;
	nz8(c, r);
	return r;
}
static inline uint8_t op_rol(m6809_t *c, uint8_t m) {
	uint8_t r = (uint8_t)((m << 1) | (c->cc & CC_C));
	c->cc &= ~(CC_C | CC_V);
	if (m & 0x80) c->cc |= CC_C;
	if ((m ^ (m << 1)) & 0x80) c->cc |= CC_V;
	nz8(c, r);
	return r;
}
static inline uint8_t op_dec(m6809_t *c, uint8_t m) {
	uint8_t r = (uint8_t)(m - 1);
	c->cc &= ~CC_V;
	if (m == 0x80) c->cc |= CC_V;
	nz8(c, r);
	return r;
}
static inline uint8_t op_inc(m6809_t *c, uint8_t m) {
	uint8_t r = (uint8_t)(m + 1);
	c->cc &= ~CC_V;
	if (m == 0x7f) c->cc |= CC_V;
	nz8(c, r);
	return r;
}
static inline void op_tst(m6809_t *c, uint8_t m) {
	c->cc &= ~CC_V;
	nz8(c, m);
}
static inline uint8_t op_clr(m6809_t *c) {
	c->cc = (uint8_t)((c->cc & ~(CC_N | CC_V | CC_C)) | CC_Z);
	return 0;
}

static inline uint8_t op_sub8(m6809_t *c, uint8_t a, uint8_t m, int carry) {
	unsigned r = (unsigned)a - m - (unsigned)carry;
	c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
	if (r & 0x100) c->cc |= CC_C;
	if ((a ^ m) & (a ^ r) & 0x80) c->cc |= CC_V;
	nz8(c, (uint8_t)r);
	return (uint8_t)r;
}
static inline uint8_t op_add8(m6809_t *c, uint8_t a, uint8_t m, int carry) {
	unsigned r = (unsigned)a + m + (unsigned)carry;
	c->cc &= ~(CC_H | CC_N | CC_Z | CC_V | CC_C);
	if (r & 0x100) c->cc |= CC_C;
	if (~(a ^ m) & (a ^ r) & 0x80) c->cc |= CC_V;
	if ((a ^ m ^ r) & 0x10) c->cc |= CC_H;
	nz8(c, (uint8_t)r);
	return (uint8_t)r;
}
static inline uint16_t op_sub16(m6809_t *c, uint16_t a, uint16_t m) {
	uint32_t r = (uint32_t)a - m;
	c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
	if (r & 0x10000) c->cc |= CC_C;
	if ((a ^ m) & (a ^ r) & 0x8000) c->cc |= CC_V;
	nz16(c, (uint16_t)r);
	return (uint16_t)r;
}
static inline uint16_t op_add16(m6809_t *c, uint16_t a, uint16_t m) {
	uint32_t r = (uint32_t)a + m;
	c->cc &= ~(CC_N | CC_Z | CC_V | CC_C);
	if (r & 0x10000) c->cc |= CC_C;
	if (~(a ^ m) & (a ^ r) & 0x8000) c->cc |= CC_V;
	nz16(c, (uint16_t)r);
	return (uint16_t)r;
}
static inline uint8_t op_logic8(m6809_t *c, uint8_t r) {
	c->cc &= ~CC_V;
	nz8(c, r);
	return r;
}
static inline uint16_t op_ld16(m6809_t *c, uint16_t r) {
	c->cc &= ~CC_V;
	nz16(c, r);
	return r;
}

// --- addressing ---

static inline uint16_t *idxreg(m6809_t *c, uint8_t pb) {
	switch ((pb >> 5) & 3) {
	case 0: return &c->x;
	case 1: return &c->y;
	case 2: return &c->u;
	default: return &c->s;
	}
}

static uint16_t PLATFORM_HOT(ea_indexed)(m6809_t *c) {
	uint8_t pb = fetch8(c);
	uint16_t *r = idxreg(c, pb);
	uint16_t ea;
	if (!(pb & 0x80)) {                          // 5-bit offset
		int8_t off = (int8_t)(pb << 3) >> 3;
		c->icount -= 1;
		return (uint16_t)(*r + off);
	}
	switch (pb & 0x0f) {
	case 0x0: ea = *r; *r += 1; c->icount -= 2; break;
	case 0x1: ea = *r; *r += 2; c->icount -= 3; break;
	case 0x2: *r -= 1; ea = *r; c->icount -= 2; break;
	case 0x3: *r -= 2; ea = *r; c->icount -= 3; break;
	case 0x4: ea = *r; break;
	case 0x5: ea = (uint16_t)(*r + (int8_t)c->b); c->icount -= 1; break;
	case 0x6: ea = (uint16_t)(*r + (int8_t)c->a); c->icount -= 1; break;
	case 0x8: { int8_t o = (int8_t)fetch8(c); ea = (uint16_t)(*r + o); c->icount -= 1; break; }
	case 0x9: { uint16_t o = fetch16(c); ea = (uint16_t)(*r + o); c->icount -= 4; break; }
	case 0xb: ea = (uint16_t)(*r + D_GET(c)); c->icount -= 4; break;
	case 0xc: { int8_t o = (int8_t)fetch8(c); ea = (uint16_t)(c->pc + o); c->icount -= 1; break; }
	case 0xd: { uint16_t o = fetch16(c); ea = (uint16_t)(c->pc + o); c->icount -= 5; break; }
	case 0xf: ea = fetch16(c); c->icount -= 2; break;   // [n16] (indirect below adds 3)
	default: ea = *r; break;                            // 7, a, e: illegal
	}
	if (pb & 0x10) {
		ea = rd16(c, ea);
		c->icount -= 3;
	}
	return ea;
}

// --- register transfer ---

static uint16_t reg_get(m6809_t *c, int code) {
	switch (code) {
	case 0x0: return D_GET(c);
	case 0x1: return c->x;
	case 0x2: return c->y;
	case 0x3: return c->u;
	case 0x4: return c->s;
	case 0x5: return c->pc;
	case 0x8: return 0xff00 | c->a;
	case 0x9: return 0xff00 | c->b;
	case 0xa: return 0xff00 | c->cc;
	case 0xb: return 0xff00 | c->dp;
	default: return 0xffff;
	}
}

static void reg_set(m6809_t *c, int code, uint16_t v) {
	switch (code) {
	case 0x0: D_SET(c, v); break;
	case 0x1: c->x = v; break;
	case 0x2: c->y = v; break;
	case 0x3: c->u = v; break;
	case 0x4: c->s = v; break;
	case 0x5: c->pc = v; break;
	case 0x8: c->a = (uint8_t)v; break;
	case 0x9: c->b = (uint8_t)v; break;
	case 0xa: c->cc = (uint8_t)v; break;
	case 0xb: c->dp = (uint8_t)v; break;
	default: break;
	}
}

static inline int branch_taken(uint8_t cc, uint8_t op) {
	int n = !!(cc & CC_N), z = !!(cc & CC_Z), v = !!(cc & CC_V), cy = !!(cc & CC_C);
	int t;
	switch ((op >> 1) & 7) {
	case 0: t = 1; break;                       // BRA
	case 1: t = !(cy | z); break;               // BHI
	case 2: t = !cy; break;                     // BCC
	case 3: t = !z; break;                      // BNE
	case 4: t = !v; break;                      // BVC
	case 5: t = !n; break;                      // BPL
	case 6: t = !(n ^ v); break;                // BGE
	default: t = !((n ^ v) | z); break;         // BGT
	}
	return (op & 1) ? !t : t;
}

static const uint8_t cycles_p0[256] = {
	6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 3, 6,
	0, 0, 2, 4, 2, 2, 5, 9, 2, 2, 3, 2, 3, 2, 8, 6,
	3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3,
	4, 4, 4, 4, 5, 5, 5, 5, 2, 5, 3, 6, 20, 11, 2, 19,
	2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
	2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
	6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 3, 6,
	7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 7, 4, 7,
	2, 2, 2, 4, 2, 2, 2, 2, 2, 2, 2, 2, 4, 7, 3, 2,
	4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 6, 7, 5, 5,
	4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 6, 7, 5, 5,
	5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 5, 7, 8, 6, 6,
	2, 2, 2, 4, 2, 2, 2, 2, 2, 2, 2, 2, 3, 2, 3, 2,
	4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
	4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
	5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6,
};

void m6809_reset(m6809_t *c) {
	c->a = c->b = 0;
	c->x = c->y = c->u = c->s = 0;
	c->dp = 0;
	c->cc = CC_I | CC_F;
	c->wait = 0;
	c->nmi = 0;
	c->pc = rd16(c, 0xfffe);
}

// Effective address of a memory operand for the 0x80-0xFF groups. Immediate
// operands are read where they are (ea = pc), `size` bytes.
static inline uint16_t ea_mode(m6809_t *c, uint8_t op, int size) {
	switch ((op >> 4) & 3) {
	case 0: { uint16_t ea = c->pc; c->pc += (uint16_t)size; return ea; }
	case 1: return (uint16_t)((c->dp << 8) | fetch8(c));
	case 2: return ea_indexed(c);
	default: return fetch16(c);
	}
}

static int PLATFORM_HOT(take_interrupts)(m6809_t *c) {
	if (c->nmi) {
		c->nmi = 0;
		if (c->wait != 1) {
			c->cc |= CC_E;
			push_all(c);
			c->icount -= 19;
		} else {
			c->icount -= 7;
		}
		c->wait = 0;
		c->cc |= CC_I | CC_F;
		c->pc = rd16(c, 0xfffc);
		return 1;
	}
	if (c->firq && !(c->cc & CC_F)) {
		if (c->wait != 1) {
			c->cc &= ~CC_E;
			pushs16(c, c->pc);
			pushs8(c, c->cc);
			c->icount -= 10;
		} else {
			c->icount -= 7;
		}
		c->wait = 0;
		c->cc |= CC_I | CC_F;
		c->pc = rd16(c, 0xfff6);
		return 1;
	}
	if (c->irq && !(c->cc & CC_I)) {
		if (c->wait != 1) {
			c->cc |= CC_E;
			push_all(c);
			c->icount -= 19;
		} else {
			c->icount -= 7;
		}
		c->wait = 0;
		c->cc |= CC_I;
		c->pc = rd16(c, 0xfff8);
		return 1;
	}
	return 0;
}

static void PLATFORM_HOT(exec_page2)(m6809_t *c);
static void PLATFORM_HOT(exec_page3)(m6809_t *c);

// --- idle loops ---
//
// A short backward BNE/BEQ that was just taken, closing a loop that only reads
// RAM (and maybe counts iterations in RAM): nothing inside the loop can change
// what it reads, and other CPUs and interrupt lines only change between
// execute() calls, so the rest of this call would just spin. Skip it, counting
// the iterations it would have done. Recognised loops (T: the branch target):
//   T: LDA <d ; Bcc T                     7 cycles
//   T: LDA ext ; Bcc T                    8
//   T: INC <c ; LDA <d ; Bcc T           13
//   T: INC <c ; LDA <d ; ORA <e ; Bcc T  17

static inline const uint8_t *ram_ptr(m6809_t *c, uint16_t a) {
	const uint8_t *r = c->rd[a >> 8];
	if (!r || r != c->wr[a >> 8])                   // RAM: the same page for reads and writes
		return NULL;
	return r + (a & 0xff);
}

static void PLATFORM_HOT(idle_loop)(m6809_t *c, uint16_t t, uint16_t branch) {
	const uint8_t *code = c->rd[t >> 8];
	if (!code || (t & 0xff) > 0xf0 || (t >> 8) != (branch >> 8))
		return;
	code += t & 0xff;
	int len = branch - t, per_iter;
	uint16_t inc = 0;
	int has_inc = 0;
	const uint8_t *body = code;
	if (len >= 4 && body[0] == 0x0c) {             // INC <c
		inc = (uint16_t)((c->dp << 8) | body[1]);
		has_inc = 1;
		body += 2;
		len -= 2;
	}
	uint16_t rd1, rd2 = 0;
	int n2 = 0;
	if (len == 2 && body[0] == 0x96) {
		rd1 = (uint16_t)((c->dp << 8) | body[1]);
		per_iter = 7;
	} else if (len == 3 && body[0] == 0xb6) {
		rd1 = (uint16_t)((body[1] << 8) | body[2]);
		per_iter = 8;
	} else if (len == 4 && body[0] == 0x96 && body[2] == 0x9a) {
		rd1 = (uint16_t)((c->dp << 8) | body[1]);
		rd2 = (uint16_t)((c->dp << 8) | body[3]);
		n2 = 1;
		per_iter = 11;
	} else {
		return;
	}
	if (!ram_ptr(c, rd1) || (n2 && !ram_ptr(c, rd2)))
		return;
	if (has_inc) {
		per_iter += 6;
		if (!ram_ptr(c, inc) || inc == rd1 || (n2 && inc == rd2))
			return;
	}
	int n = c->icount / per_iter;
	if (n <= 0)
		return;
	if (has_inc) {
		uint8_t *p = c->wr[inc >> 8] + (inc & 0xff);
		uint8_t v = (uint8_t)(*p + n);
		*p = v;
		// the flags of the last INC; A, Z and N are then the LDA / ORA's again
		c->cc = (uint8_t)((c->cc & ~CC_V) | (v == 0x80 ? CC_V : 0));
	}
	c->icount -= n * per_iter;
}

int PLATFORM_HOT(m6809_execute)(m6809_t *c, int cycles) {
	c->icount = cycles;
	if (c->halted) {
		c->cycles += (uint64_t)cycles;
		c->icount = 0;
		return cycles;
	}
	while (c->icount > 0) {
		if (c->nmi | c->firq | c->irq) {
			if (c->wait == 2) {                 // SYNC ends on any interrupt line
				c->wait = 0;
			}
			take_interrupts(c);
		}
		if (c->wait) {
			c->icount = 0;                      // waiting for an interrupt: burn the slice
			break;
		}
#ifdef NS1_PROFILE
		uint16_t prof_pc = c->pc;
		int32_t prof_ic = c->icount;
#endif
		uint8_t op = fetch8(c);
		c->icount -= cycles_p0[op];
		switch (op) {
		// --- read-modify-write memory group ---
		case 0x00: case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: case 0x07:
		case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x0e: case 0x0f:
		case 0x60: case 0x61: case 0x62: case 0x63: case 0x64: case 0x65: case 0x66: case 0x67:
		case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: case 0x6d: case 0x6e: case 0x6f:
		case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
		case 0x78: case 0x79: case 0x7a: case 0x7b: case 0x7c: case 0x7d: case 0x7e: case 0x7f: {
			uint16_t ea;
			if (op < 0x10)
				ea = (uint16_t)((c->dp << 8) | fetch8(c));
			else if (op < 0x70)
				ea = ea_indexed(c);
			else
				ea = fetch16(c);
			switch (op & 0x0f) {
			case 0x0: case 0x1: wr8(c, ea, op_neg(c, rd8(c, ea))); break;
			case 0x2: case 0x3: wr8(c, ea, op_com(c, rd8(c, ea))); break;
			case 0x4: case 0x5: wr8(c, ea, op_lsr(c, rd8(c, ea))); break;
			case 0x6: wr8(c, ea, op_ror(c, rd8(c, ea))); break;
			case 0x7: wr8(c, ea, op_asr(c, rd8(c, ea))); break;
			case 0x8: wr8(c, ea, op_asl(c, rd8(c, ea))); break;
			case 0x9: wr8(c, ea, op_rol(c, rd8(c, ea))); break;
			case 0xa: case 0xb: wr8(c, ea, op_dec(c, rd8(c, ea))); break;
			case 0xc: wr8(c, ea, op_inc(c, rd8(c, ea))); break;
			case 0xd: op_tst(c, rd8(c, ea)); break;
			case 0xe: c->pc = ea; break;
			case 0xf: (void)rd8(c, ea); wr8(c, ea, op_clr(c)); break;
			}
			break;
		}
		case 0x10: exec_page2(c); break;
		case 0x11: exec_page3(c); break;
		case 0x12: break;                                       // NOP
		case 0x13: c->wait = 2; break;                          // SYNC
		case 0x16: { uint16_t o = fetch16(c); c->pc += o; break; }   // LBRA
		case 0x17: { uint16_t o = fetch16(c); pushs16(c, c->pc); c->pc += o; break; } // LBSR
		case 0x19: {                                            // DAA
			uint8_t a = c->a, cf = 0;
			uint8_t msn = a & 0xf0, lsn = a & 0x0f;
			if (lsn > 9 || (c->cc & CC_H)) cf |= 0x06;
			if (msn > 0x80 && lsn > 9) cf |= 0x60;
			if (msn > 0x90 || (c->cc & CC_C)) cf |= 0x60;
			unsigned t = (unsigned)cf + a;
			c->cc &= ~(CC_V);
			if (t & 0x100) c->cc |= CC_C;
			c->a = (uint8_t)t;
			nz8(c, c->a);
			break;
		}
		case 0x1a: c->cc |= fetch8(c); break;                   // ORCC
		case 0x1c: c->cc &= fetch8(c); break;                   // ANDCC
		case 0x1d:                                              // SEX
			c->a = (c->b & 0x80) ? 0xff : 0x00;
			nz16(c, D_GET(c));
			break;
		case 0x1e: {                                            // EXG
			uint8_t pb = fetch8(c);
			uint16_t r1 = reg_get(c, pb >> 4), r2 = reg_get(c, pb & 15);
			reg_set(c, pb >> 4, r2);
			reg_set(c, pb & 15, r1);
			break;
		}
		case 0x1f: {                                            // TFR
			uint8_t pb = fetch8(c);
			reg_set(c, pb & 15, reg_get(c, pb >> 4));
			break;
		}
		case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27:
		case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e: case 0x2f: {
			int8_t o = (int8_t)fetch8(c);
			if (branch_taken(c->cc, op)) {
				uint16_t from = (uint16_t)(c->pc - 2);
				c->pc = (uint16_t)(c->pc + o);
				if (o >= -10 && o < 0 && (op == 0x26 || op == 0x27))
					idle_loop(c, c->pc, from);
			}
			break;
		}
		case 0x30: c->x = ea_indexed(c); c->cc = (uint8_t)((c->cc & ~CC_Z) | (c->x ? 0 : CC_Z)); break;
		case 0x31: c->y = ea_indexed(c); c->cc = (uint8_t)((c->cc & ~CC_Z) | (c->y ? 0 : CC_Z)); break;
		case 0x32: c->s = ea_indexed(c); break;
		case 0x33: c->u = ea_indexed(c); break;
		case 0x34: {                                            // PSHS
			uint8_t pb = fetch8(c);
			if (pb & 0x80) { pushs16(c, c->pc); c->icount -= 2; }
			if (pb & 0x40) { pushs16(c, c->u); c->icount -= 2; }
			if (pb & 0x20) { pushs16(c, c->y); c->icount -= 2; }
			if (pb & 0x10) { pushs16(c, c->x); c->icount -= 2; }
			if (pb & 0x08) { pushs8(c, c->dp); c->icount -= 1; }
			if (pb & 0x04) { pushs8(c, c->b); c->icount -= 1; }
			if (pb & 0x02) { pushs8(c, c->a); c->icount -= 1; }
			if (pb & 0x01) { pushs8(c, c->cc); c->icount -= 1; }
			break;
		}
		case 0x35: {                                            // PULS
			uint8_t pb = fetch8(c);
			if (pb & 0x01) { c->cc = puls8(c); c->icount -= 1; }
			if (pb & 0x02) { c->a = puls8(c); c->icount -= 1; }
			if (pb & 0x04) { c->b = puls8(c); c->icount -= 1; }
			if (pb & 0x08) { c->dp = puls8(c); c->icount -= 1; }
			if (pb & 0x10) { c->x = puls16(c); c->icount -= 2; }
			if (pb & 0x20) { c->y = puls16(c); c->icount -= 2; }
			if (pb & 0x40) { c->u = puls16(c); c->icount -= 2; }
			if (pb & 0x80) { c->pc = puls16(c); c->icount -= 2; }
			break;
		}
		case 0x36: {                                            // PSHU
			uint8_t pb = fetch8(c);
			if (pb & 0x80) { pushu16(c, c->pc); c->icount -= 2; }
			if (pb & 0x40) { pushu16(c, c->s); c->icount -= 2; }
			if (pb & 0x20) { pushu16(c, c->y); c->icount -= 2; }
			if (pb & 0x10) { pushu16(c, c->x); c->icount -= 2; }
			if (pb & 0x08) { pushu8(c, c->dp); c->icount -= 1; }
			if (pb & 0x04) { pushu8(c, c->b); c->icount -= 1; }
			if (pb & 0x02) { pushu8(c, c->a); c->icount -= 1; }
			if (pb & 0x01) { pushu8(c, c->cc); c->icount -= 1; }
			break;
		}
		case 0x37: {                                            // PULU
			uint8_t pb = fetch8(c);
			if (pb & 0x01) { c->cc = pulu8(c); c->icount -= 1; }
			if (pb & 0x02) { c->a = pulu8(c); c->icount -= 1; }
			if (pb & 0x04) { c->b = pulu8(c); c->icount -= 1; }
			if (pb & 0x08) { c->dp = pulu8(c); c->icount -= 1; }
			if (pb & 0x10) { c->x = pulu16(c); c->icount -= 2; }
			if (pb & 0x20) { c->y = pulu16(c); c->icount -= 2; }
			if (pb & 0x40) { c->s = pulu16(c); c->icount -= 2; }
			if (pb & 0x80) { c->pc = pulu16(c); c->icount -= 2; }
			break;
		}
		case 0x39: c->pc = puls16(c); break;                    // RTS
		case 0x3a: c->x = (uint16_t)(c->x + c->b); break;       // ABX
		case 0x3b:                                              // RTI
			c->cc = puls8(c);
			if (c->cc & CC_E) {
				c->a = puls8(c);
				c->b = puls8(c);
				c->dp = puls8(c);
				c->x = puls16(c);
				c->y = puls16(c);
				c->u = puls16(c);
				c->icount -= 9;
			}
			c->pc = puls16(c);
			break;
		case 0x3c:                                              // CWAI
			c->cc &= fetch8(c);
			c->cc |= CC_E;
			push_all(c);
			c->wait = 1;
			break;
		case 0x3d: {                                            // MUL
			uint16_t r = (uint16_t)(c->a * c->b);
			D_SET(c, r);
			c->cc &= ~(CC_Z | CC_C);
			if (!r) c->cc |= CC_Z;
			if (r & 0x80) c->cc |= CC_C;
			break;
		}
		case 0x3f:                                              // SWI
			c->cc |= CC_E;
			push_all(c);
			c->cc |= CC_I | CC_F;
			c->pc = rd16(c, 0xfffa);
			break;
		// --- inherent A / B ---
		case 0x40: case 0x41: c->a = op_neg(c, c->a); break;
		case 0x43: case 0x42: c->a = op_com(c, c->a); break;
		case 0x44: case 0x45: c->a = op_lsr(c, c->a); break;
		case 0x46: c->a = op_ror(c, c->a); break;
		case 0x47: c->a = op_asr(c, c->a); break;
		case 0x48: c->a = op_asl(c, c->a); break;
		case 0x49: c->a = op_rol(c, c->a); break;
		case 0x4a: case 0x4b: c->a = op_dec(c, c->a); break;
		case 0x4c: c->a = op_inc(c, c->a); break;
		case 0x4d: op_tst(c, c->a); break;
		case 0x4f: case 0x4e: c->a = op_clr(c); break;
		case 0x50: case 0x51: c->b = op_neg(c, c->b); break;
		case 0x53: case 0x52: c->b = op_com(c, c->b); break;
		case 0x54: case 0x55: c->b = op_lsr(c, c->b); break;
		case 0x56: c->b = op_ror(c, c->b); break;
		case 0x57: c->b = op_asr(c, c->b); break;
		case 0x58: c->b = op_asl(c, c->b); break;
		case 0x59: c->b = op_rol(c, c->b); break;
		case 0x5a: case 0x5b: c->b = op_dec(c, c->b); break;
		case 0x5c: c->b = op_inc(c, c->b); break;
		case 0x5d: op_tst(c, c->b); break;
		case 0x5f: case 0x5e: c->b = op_clr(c); break;
		// --- BSR / JSR ---
		case 0x8d: { int8_t o = (int8_t)fetch8(c); pushs16(c, c->pc); c->pc = (uint16_t)(c->pc + o); break; }
		case 0x9d: case 0xad: case 0xbd: { uint16_t ea = ea_mode(c, op, 0); pushs16(c, c->pc); c->pc = ea; break; }
		default:
			if (op >= 0x80) {
				int isb = op >= 0xc0;
				uint8_t *acc = isb ? &c->b : &c->a;
				switch (op & 0x0f) {
				case 0x0: *acc = op_sub8(c, *acc, rd8(c, ea_mode(c, op, 1)), 0); break;
				case 0x1: (void)op_sub8(c, *acc, rd8(c, ea_mode(c, op, 1)), 0); break;
				case 0x2: *acc = op_sub8(c, *acc, rd8(c, ea_mode(c, op, 1)), c->cc & CC_C); break;
				case 0x3: {
					uint16_t m = rd16(c, ea_mode(c, op, 2));
					if (isb) D_SET(c, op_add16(c, D_GET(c), m));
					else D_SET(c, op_sub16(c, D_GET(c), m));
					break;
				}
				case 0x4: *acc = op_logic8(c, *acc & rd8(c, ea_mode(c, op, 1))); break;
				case 0x5: (void)op_logic8(c, *acc & rd8(c, ea_mode(c, op, 1))); break;
				case 0x6: *acc = op_logic8(c, rd8(c, ea_mode(c, op, 1))); break;
				case 0x7:
					if ((op & 0x30) == 0) { c->pc++; break; }   // STA/STB immediate: illegal
					{ uint16_t ea = ea_mode(c, op, 1); op_logic8(c, *acc); wr8(c, ea, *acc); }
					break;
				case 0x8: *acc = op_logic8(c, *acc ^ rd8(c, ea_mode(c, op, 1))); break;
				case 0x9: *acc = op_add8(c, *acc, rd8(c, ea_mode(c, op, 1)), c->cc & CC_C); break;
				case 0xa: *acc = op_logic8(c, *acc | rd8(c, ea_mode(c, op, 1))); break;
				case 0xb: *acc = op_add8(c, *acc, rd8(c, ea_mode(c, op, 1)), 0); break;
				case 0xc:
					if (!isb) (void)op_sub16(c, c->x, rd16(c, ea_mode(c, op, 2)));     // CMPX
					else D_SET(c, op_ld16(c, rd16(c, ea_mode(c, op, 2))));            // LDD
					break;
				case 0xd:                                                               // STD
					if ((op & 0x30) == 0) { c->pc += 2; break; }
					{ uint16_t ea = ea_mode(c, op, 2); uint16_t d = D_GET(c); op_ld16(c, d); wr16(c, ea, d); }
					break;
				case 0xe:
					if (!isb) c->x = op_ld16(c, rd16(c, ea_mode(c, op, 2)));          // LDX
					else c->u = op_ld16(c, rd16(c, ea_mode(c, op, 2)));               // LDU
					break;
				case 0xf:
					if ((op & 0x30) == 0) { c->pc += 2; break; }
					{
						uint16_t ea = ea_mode(c, op, 2);
						uint16_t v = isb ? c->u : c->x;                                 // STU / STX
						op_ld16(c, v);
						wr16(c, ea, v);
					}
					break;
				}
			}
			// other undefined opcodes: no operation
			break;
		}
#ifdef NS1_PROFILE
		if (c->prof)
			c->prof[prof_pc] += (uint32_t)(prof_ic - c->icount);
#endif
	}
	int used = cycles - c->icount;
	c->cycles += (uint64_t)used;
	return used;
}

static void exec_page2(m6809_t *c) {
	uint8_t op = fetch8(c);
	if (op >= 0x21 && op <= 0x2f) {                 // long branches
		uint16_t o = fetch16(c);
		c->icount -= 5;
		if (branch_taken(c->cc, op)) {
			c->pc += o;
			c->icount -= 1;
		}
		return;
	}
	if (op == 0x3f) {                               // SWI2
		c->cc |= CC_E;
		push_all(c);
		c->pc = rd16(c, 0xfff4);
		c->icount -= 20;
		return;
	}
	int mode = (op >> 4) & 3;
	static const int8_t base_cmp[4] = {5, 7, 7, 8};
	static const int8_t base_ld[4] = {4, 6, 6, 7};
	switch (op) {
	case 0x83: case 0x93: case 0xa3: case 0xb3:     // CMPD
		c->icount -= base_cmp[mode];
		(void)op_sub16(c, D_GET(c), rd16(c, ea_mode(c, op, 2)));
		break;
	case 0x8c: case 0x9c: case 0xac: case 0xbc:     // CMPY
		c->icount -= base_cmp[mode];
		(void)op_sub16(c, c->y, rd16(c, ea_mode(c, op, 2)));
		break;
	case 0x8e: case 0x9e: case 0xae: case 0xbe:     // LDY
		c->icount -= base_ld[mode];
		c->y = op_ld16(c, rd16(c, ea_mode(c, op, 2)));
		break;
	case 0x9f: case 0xaf: case 0xbf: {              // STY
		c->icount -= base_ld[mode];
		uint16_t ea = ea_mode(c, op, 2);
		op_ld16(c, c->y);
		wr16(c, ea, c->y);
		break;
	}
	case 0xce: case 0xde: case 0xee: case 0xfe:     // LDS
		c->icount -= base_ld[mode];
		c->s = op_ld16(c, rd16(c, ea_mode(c, op, 2)));
		break;
	case 0xdf: case 0xef: case 0xff: {              // STS
		c->icount -= base_ld[mode];
		uint16_t ea = ea_mode(c, op, 2);
		op_ld16(c, c->s);
		wr16(c, ea, c->s);
		break;
	}
	default:
		c->icount -= 2;
		break;
	}
}

static void exec_page3(m6809_t *c) {
	uint8_t op = fetch8(c);
	if (op == 0x3f) {                               // SWI3
		c->cc |= CC_E;
		push_all(c);
		c->pc = rd16(c, 0xfff2);
		c->icount -= 20;
		return;
	}
	static const int8_t base_cmp[4] = {5, 7, 7, 8};
	int mode = (op >> 4) & 3;
	switch (op) {
	case 0x83: case 0x93: case 0xa3: case 0xb3:     // CMPU
		c->icount -= base_cmp[mode];
		(void)op_sub16(c, c->u, rd16(c, ea_mode(c, op, 2)));
		break;
	case 0x8c: case 0x9c: case 0xac: case 0xbc:     // CMPS
		c->icount -= base_cmp[mode];
		(void)op_sub16(c, c->s, rd16(c, ea_mode(c, op, 2)));
		break;
	default:
		c->icount -= 2;
		break;
	}
}
