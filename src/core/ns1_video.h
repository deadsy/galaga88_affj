// Namco System 1 video: four scrolling and two fixed 8 bpp tilemaps with
// per-layer priority (C123/C133), 127 sprites with priority and shadow
// (CUS39/CUS48), the C116 clip window. Output is palette indices
// (0 .. NS1_BLACK) into ns1_palette_rgb's table.
//
// Drawing is by strips of native columns, so a display that scans the native
// screen column by column (it is mounted vertically) can be drawn just behind
// the scan.
#ifndef NS1_VIDEO_H
#define NS1_VIDEO_H

#include <stdint.h>

#include "ns1.h"

enum { NS1_ROT270, NS1_ROT90, NS1_ROT0 };   // output orientation

typedef struct {
	int16_t x, y;               // native coordinates of the top left
	uint8_t w, h, tx, ty;       // size and offset inside the 32x32 cell
	uint8_t flipx, flipy, shadow, pmask;
	uint16_t color;             // pen base (color * 16)
	const uint8_t *gfx;         // the 32x32 cell (512 bytes), or NULL: empty (pen 0)
} ns1_sprite_t;

typedef struct {
	const ns1_video_t *v;
	const uint8_t *chr, *mask, *obj;
	int cx0, cx1, cy0, cy1;     // clip window, native, half open; empty: all black
	int nlayers;
	struct {
		int idx;                // 0-5
		int pri;
		uint16_t colbase;
		int sx, sy;             // tilemap pixel = dir * native + (sx, sy), wrapped
		int dir;                // 1, or -1 when the screen is flipped
	} layer[6];                 // enabled layers in drawing order
	int nspr;
	ns1_sprite_t spr[127];      // in drawing order
	int rot;
} ns1_frame_t;

#define NS1_FB_W(rot) ((rot) == NS1_ROT0 ? NS1_WIDTH : NS1_HEIGHT)
#define NS1_FB_H(rot) ((rot) == NS1_ROT0 ? NS1_HEIGHT : NS1_WIDTH)

// Once, after ns1_init: tables from the character mask ROM.
void ns1_video_init(const ns1_t *m);
// tile cache misses so far
uint32_t ns1_video_cache_misses(void);

void ns1_frame_setup(ns1_frame_t *f, const ns1_video_t *v, const ns1_t *m, int rot);
// Draw native columns [x0, x1) (at most 16) into fb (NS1_FB_W x NS1_FB_H, row major).
void ns1_draw_strip(const ns1_frame_t *f, int x0, int x1, uint16_t *fb);
// The output rows (fb rows) that native columns [x0, x1) land on.
void ns1_strip_rows(int rot, int x0, int x1, int *row0, int *row1);

#endif
