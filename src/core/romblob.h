// The ROM blob built by tools/mkroms.py.
#ifndef ROMBLOB_H
#define ROMBLOB_H

#include <stdint.h>

enum {
	ROM_MAIN,       // 8 x 64 KB: program ROM slot n at virtual 0x400000 + n * 0x80000
	ROM_AUDIO,      // 128 KB sound CPU program
	ROM_MCU,        // 4 KB 63701 internal ROM
	ROM_VOICE,      // 6 x 64 KB MCU voice ROMs
	ROM_MASK,       // 128 KB character mask (1 bpp)
	ROM_CHR,        // 512 KB characters (8 bpp)
	ROM_OBJ,        // 768 KB sprites (4 bpp)
	ROM_COUNT
};

#define ROMBLOB_FLAG_ROT270 1

typedef struct {
	char magic[4];              // "NS1R"
	uint32_t version;           // 1
	uint32_t flags;
	uint32_t main_present;      // bit n: main slot n has a ROM
	struct { uint32_t offset, size; } region[ROM_COUNT];
	char name[16];
} romblob_header_t;

#endif
