// Hitachi HD63701 (6801-family MCU) interpreter: the CPU, its internal
// registers (ports 1 and 2, the 16-bit timer with output compare and
// overflow, a stub SCI) and its 128 bytes of internal RAM at 0x80-0xFF.
//
// External memory goes through 256-byte page tables like m6809.h. Page 0 is
// always internal (registers 0x00-0x1F, RAM 0x80-0xFF); the rest of page 0
// reads as 0.
#ifndef HD63701_H
#define HD63701_H

#include <stdint.h>

typedef struct hd63701 {
	uint16_t pc, x, s;
	uint8_t a, b, cc;
	uint8_t irq1;                   // external IRQ1 line (level)
	uint8_t nmi;                    // NMI request (edge)
	uint8_t wait;                   // 0 running, 1 WAI (state stacked), 2 SLP
	uint8_t halted;                 // held in reset
	int32_t icount;
	uint64_t cycles;

	// internal peripherals
	uint8_t ram[128];
	uint8_t ddr1, ddr2, port1, port2;
	uint16_t counter, ocr, icr;
	uint8_t tcsr, pending_tcsr, latch09;
	uint8_t trcsr, rmcr, rcr;

	const uint8_t *rd[256];
	uint8_t *wr[256];
	uint8_t (*io_read)(void *ctx, uint16_t a);
	void (*io_write)(void *ctx, uint16_t a, uint8_t v);
	uint8_t (*port_read)(void *ctx, int port);              // port 1 or 2 pins
	void (*port_write)(void *ctx, int port, uint8_t v);     // the driven value
	void *ctx;
#ifdef NS1_PROFILE
	uint32_t *prof;
#endif
} hd63701_t;

void hd63701_reset(hd63701_t *c);
int hd63701_execute(hd63701_t *c, int cycles);

#endif
