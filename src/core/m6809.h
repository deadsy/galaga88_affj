// Motorola 6809 (MC6809E) interpreter.
//
// Memory is reached through 256-byte page tables: rd[p] / wr[p] point at the
// start of page p (addresses p*256 .. p*256+255) for plain RAM or ROM, or are
// NULL to send the access to io_read / io_write. The machine rebuilds the
// tables when its bank registers change.
#ifndef M6809_H
#define M6809_H

#include <stdint.h>

#define M6809_CC_C 0x01
#define M6809_CC_V 0x02
#define M6809_CC_Z 0x04
#define M6809_CC_N 0x08
#define M6809_CC_I 0x10
#define M6809_CC_H 0x20
#define M6809_CC_F 0x40
#define M6809_CC_E 0x80

typedef struct m6809 {
	uint16_t pc, x, y, u, s;
	uint8_t a, b, dp, cc;
	uint8_t irq, firq, nmi;         // input lines (level; nmi is an edge request)
	uint8_t wait;                   // 0 running, 1 CWAI (state stacked), 2 SYNC
	uint8_t halted;                 // held in reset
	int32_t icount;                 // cycles left in the current execute()
	uint64_t cycles;                // total cycles executed
	const uint8_t *rd[256];
	uint8_t *wr[256];
	uint8_t (*io_read)(void *ctx, uint16_t a);
	void (*io_write)(void *ctx, uint16_t a, uint8_t v);
	void *ctx;
#ifdef NS1_PROFILE
	uint32_t *prof;                 // cycles per PC (65536 entries), if set
#endif
} m6809_t;

void m6809_reset(m6809_t *c);
// Run for about `cycles` cycles (stops at the first instruction boundary at or
// past it). Returns the cycles actually used.
int m6809_execute(m6809_t *c, int cycles);

#endif
