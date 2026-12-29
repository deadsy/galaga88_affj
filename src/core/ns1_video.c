// Namco System 1 video (see ns1_video.h). Follows MAME's namcos1 screen_update,
// namco_c123tmap and namcos1_sprite.

#include "ns1_video.h"

#include <string.h>

#include "platform.h"

#define VIS_X0 73               // MAME's visible area in its screen coordinates
#define VIS_Y0 16
#define CHR_TILES 8192          // 512 KB of 8x8x8 characters; codes above read as 0
#define OBJ_CELLS 1536          // 768 KB of 32x32x4 sprites; cells above read as 0

static const uint8_t zero_tile[64] __attribute__((aligned(4)));

void ns1_strip_rows(int rot, int x0, int x1, int *row0, int *row1) {
	switch (rot) {
	case NS1_ROT270: *row0 = NS1_WIDTH - x1; *row1 = NS1_WIDTH - x0; break;
	case NS1_ROT90: *row0 = x0; *row1 = x1; break;
	default: *row0 = 0; *row1 = NS1_HEIGHT; break;
	}
}

void ns1_frame_setup(ns1_frame_t *f, const ns1_video_t *v, const ns1_t *m, int rot) {
	f->v = v;
	f->chr = m->rom_chr;
	f->mask = m->rom_mask;
	f->obj = m->rom_obj;
	f->rot = rot;

	// C116 clip window (MAME screen coordinates, inclusive) to native, half open
	int x0 = (int)v->c116[0] - 1 - VIS_X0;
	int x1 = (int)v->c116[1] - 2 - VIS_X0 + 1;
	int y0 = (int)v->c116[2] - 0x11 - VIS_Y0;
	int y1 = (int)v->c116[3] - 0x12 - VIS_Y0 + 1;
	f->cx0 = x0 < 0 ? 0 : x0;
	f->cx1 = x1 > NS1_WIDTH ? NS1_WIDTH : x1;
	f->cy0 = y0 < 0 ? 0 : y0;
	f->cy1 = y1 > NS1_HEIGHT ? NS1_HEIGHT : y1;
	if (f->cx1 <= f->cx0 || f->cy1 <= f->cy0) {
		f->cx0 = f->cx1 = f->cy0 = f->cy1 = 0;
		f->nlayers = 0;
		f->nspr = 0;
		return;
	}

	// layers, by priority then index (as MAME's draw loop)
	static const int adj[4] = {4, 2, 1, 0};
	f->nlayers = 0;
	for (int pri = 0; pri < 8; pri++) {
		for (int i = 0; i < 6; i++) {
			uint8_t c = v->ctrl[0x10 + i];
			if ((c & 7) != pri || (c & 8))
				continue;
			int n = f->nlayers++;
			f->layer[n].idx = i;
			f->layer[n].pri = pri;
			f->layer[n].colbase = (uint16_t)(0x800 + ((v->ctrl[0x18 + i] & 7) << 8));
			// MAME's tilemap offsets: set_scrolldx/dy in namco_c123tmap, and a
			// flipped tilemap mirrors around the centre of the visible area
			// (434 x 256 in MAME's screen coordinates) with the scroll negated
			f->layer[n].dir = v->flip ? -1 : 1;
			if (i < 4) {
				int scrollx = (v->ctrl[i * 4] << 8) | v->ctrl[i * 4 + 1];
				int scrolly = (v->ctrl[i * 4 + 2] << 8) | v->ctrl[i * 4 + 3];
				if (!v->flip) {
					f->layer[n].sx = scrollx + 44 + adj[i];
					f->layer[n].sy = scrolly + 24;
				} else {
					f->layer[n].sx = -45 - adj[i] - scrollx;
					f->layer[n].sy = -25 - scrolly;
				}
			} else {
				f->layer[n].sx = v->flip ? NS1_WIDTH - 1 : 0;
				f->layer[n].sy = v->flip ? NS1_HEIGHT - 1 : 0;
			}
		}
	}

	// sprites: entries 126 down to 0
	static const int size[4] = {16, 8, 32, 4};
	const uint8_t *spr = v->spr;
	int xoffs = spr[0x7f5] + ((spr[0x7f4] & 1) << 8);
	int yoffs = spr[0x7f7];
	f->nspr = 0;
	for (int e = 126; e >= 0; e--) {
		const uint8_t *s = spr + e * 16;
		uint8_t attr1 = s[10], attr2 = s[14], color = s[12];
		int flipx = (attr1 >> 5) & 1, flipy = attr2 & 1;
		int w = size[(attr1 & 0xc0) >> 6], h = size[(attr2 & 6) >> 1];
		int tx = (attr1 & 0x18) & ~(w - 1), ty = (attr2 & 0x18) & ~(h - 1);
		int sx = s[13] + ((color & 1) << 8);
		int sy = -s[15] - h;
		uint32_t code = s[11] + ((uint32_t)(attr1 & 7) << 8);
		int pri = (attr2 & 0xe0) >> 5;
		color >>= 1;
		sx += xoffs;
		sy -= yoffs;
		if (v->flip) {
			sx = -sx - w;
			sy = -sy - h;
			flipx = !flipx;
			flipy = !flipy;
		}
		sy++;
		int X = (sx & 0x1ff) - VIS_X0;
		int Y = (((sy + 16) & 0xff) - 16) - VIS_Y0;
		if (X >= f->cx1 || X + w <= f->cx0 || Y >= f->cy1 || Y + h <= f->cy0)
			continue;
		ns1_sprite_t *o = &f->spr[f->nspr++];
		o->x = (int16_t)X;
		o->y = (int16_t)Y;
		o->w = (uint8_t)w;
		o->h = (uint8_t)h;
		o->tx = (uint8_t)tx;
		o->ty = (uint8_t)ty;
		o->flipx = (uint8_t)flipx;
		o->flipy = (uint8_t)flipy;
		o->shadow = color == 0x7f;
		o->pmask = (uint8_t)((0xff << (pri + 1)) & 0xff);
		o->color = (uint16_t)(color * 16);
		o->gfx = code < OBJ_CELLS ? f->obj + code * 512 : NULL;
	}
}

#define SW 16                   // widest strip

// --- tile cache ---
//
// The character ROM is in flash on the RP2350, and drawing touches each tile
// row about once a frame: through the 16 KB XIP cache nearly every row is a
// miss (~0.5 us). Tiles are reused from frame to frame, so they are kept here,
// mask and pixels together: 512 tiles, 2-way set associative. Fully
// transparent tiles are known from a bitmap and never looked up.

#define TC_SETS 256
#define TC_WAYS 2

typedef struct {
	uint8_t mask[8];
	uint8_t pix[64];
} tc_entry_t;

static tc_entry_t tc[TC_SETS][TC_WAYS];
static uint16_t tc_tag[TC_SETS][TC_WAYS];      // code + 1; 0: empty
static uint8_t tc_mru[TC_SETS];
static uint8_t tile_empty[16384 / 8];          // bit set: the tile's mask is all zero
static uint32_t tc_misses;

void ns1_video_init(const ns1_t *m) {
	for (uint32_t code = 0; code < 16384; code++) {
		const uint8_t *mk = m->rom_mask + code * 8;
		uint8_t any = 0;
		for (int i = 0; i < 8; i++)
			any |= mk[i];
		if (!any)
			tile_empty[code >> 3] |= (uint8_t)(1 << (code & 7));
		else
			tile_empty[code >> 3] &= (uint8_t)~(1 << (code & 7));
	}
	for (int s = 0; s < TC_SETS; s++) {
		tc_tag[s][0] = tc_tag[s][1] = 0;
		tc_mru[s] = 0;
	}
}

uint32_t ns1_video_cache_misses(void) {
	return tc_misses;
}

static inline const tc_entry_t *tile_get(const ns1_frame_t *f, uint32_t code) {
	uint32_t set = code & (TC_SETS - 1);
	uint16_t tag = (uint16_t)(code + 1);
	if (tc_tag[set][0] == tag) {
		tc_mru[set] = 0;
		return &tc[set][0];
	}
	if (tc_tag[set][1] == tag) {
		tc_mru[set] = 1;
		return &tc[set][1];
	}
	int way = tc_mru[set] ^ 1;
	tc_entry_t *e = &tc[set][way];
	const uint32_t *mk = (const uint32_t *)(f->mask + code * 8);
	const uint32_t *px = (const uint32_t *)(code < CHR_TILES ? f->chr + code * 64 : zero_tile);
	uint32_t *dm = (uint32_t *)e->mask, *dp = (uint32_t *)e->pix;
	dm[0] = mk[0];
	dm[1] = mk[1];
	for (int i = 0; i < 16; i++)
		dp[i] = px[i];
	tc_tag[set][way] = tag;
	tc_mru[set] = (uint8_t)way;
	tc_misses++;
	return e;
}

// one layer into the strip's columns [x0, x1), a band of tile rows at a time
static void PLATFORM_HOT(draw_layer)(const ns1_frame_t *f, int n, int x0, int x1, uint32_t (*buf)[SW]) {
	const uint8_t *vram = f->v->vram;
	int i = f->layer[n].idx;
	uint32_t cb = f->layer[n].colbase | ((uint32_t)f->layer[n].pri << 16);   // pen base | priority
	int sx = f->layer[n].sx, sy = f->layer[n].sy, dir = f->layer[n].dir;
	int xa = x0 < f->cx0 ? f->cx0 : x0;
	int xb = x1 > f->cx1 ? f->cx1 : x1;
	if (xa >= xb)
		return;
	int hmask = i < 3 ? 511 : i == 3 ? 255 : 0x7fffffff;
	int wmask = i < 4 ? 511 : 0x7fffffff;
	const uint8_t *base = i < 4 ? vram + i * 0x2000 : vram + (i == 4 ? 0x7010 : 0x7810);
	int stride = i < 4 ? 128 : 72;
	int y = f->cy0;
	while (y < f->cy1) {
		int ty = (dir * y + sy) & hmask;
		int py0 = ty & 7;
		int rows = dir > 0 ? 8 - py0 : py0 + 1;     // rows left in this band of tiles
		if (rows > f->cy1 - y)
			rows = f->cy1 - y;
		const uint8_t *row = base + (ty >> 3) * stride;
		int x = xa;
		while (x < xb) {
			int tx = (dir * x + sx) & wmask;
			int col = tx >> 3, px = tx & 7;
			int run = dir > 0 ? 8 - px : px + 1;    // pixels left in this tile
			if (run > xb - x)
				run = xb - x;
			uint32_t code = (((uint32_t)row[col * 2] << 8) | row[col * 2 + 1]) & 0x3fff;
			if (!(tile_empty[code >> 3] & (1 << (code & 7)))) {
				const tc_entry_t *e = tile_get(f, code);
				for (int r = 0; r < rows; r++) {
					int py = py0 + dir * r;
					uint8_t mbits = e->mask[py];
					if (!mbits)
						continue;
					const uint8_t *g = e->pix + py * 8;
					uint32_t *pp = &buf[y + r][x - x0];
					if (dir > 0) {
						if (mbits == 0xff) {
							for (int k = 0; k < run; k++)
								pp[k] = cb + g[px + k];
						} else {
							for (int k = 0; k < run; k++)
								if (mbits & (0x80 >> (px + k)))
									pp[k] = cb + g[px + k];
						}
					} else {
						for (int k = 0; k < run; k++) {
							int q = px - k;
							if (mbits & (0x80 >> q))
								pp[k] = cb + g[q];
						}
					}
				}
			}
			x += run;
		}
		y += rows;
	}
}

static void PLATFORM_HOT(draw_sprite)(const ns1_frame_t *f, const ns1_sprite_t *s, int x0, int x1, uint32_t (*buf)[SW]) {
	int xa = s->x, xb = s->x + s->w;
	if (xa < x0) xa = x0;
	if (xa < f->cx0) xa = f->cx0;
	if (xb > x1) xb = x1;
	if (xb > f->cx1) xb = f->cx1;
	int ya = s->y, yb = s->y + s->h;
	if (ya < f->cy0) ya = f->cy0;
	if (yb > f->cy1) yb = f->cy1;
	if (xa >= xb || ya >= yb)
		return;
	uint32_t pmask = s->pmask;
	for (int y = ya; y < yb; y++) {
		int dy = y - s->y;
		int srcy = s->ty + (s->flipy ? s->h - 1 - dy : dy);
		const uint8_t *rowp = s->gfx ? s->gfx + (srcy >= 16 ? 256 : 0) + (srcy & 15) * 8 : NULL;
		for (int x = xa; x < xb; x++) {
			int dx = x - s->x;
			int srcx = s->tx + (s->flipx ? s->w - 1 - dx : dx);
			int pen = 0;
			if (rowp) {
				uint8_t b = rowp[(srcx >= 16 ? 128 : 0) + ((srcx & 15) >> 1)];
				pen = (srcx & 1) ? (b & 15) : (b >> 4);
			}
			if (pen == 15)
				continue;
			uint32_t *d = &buf[y][x - x0];
			uint32_t v = *d;
			if ((1u << (v >> 16)) & pmask)
				continue;
			if (s->shadow) {
				v &= 0xffff;
				if (v >= 0x800 && v < 0x1000)
					v += 0x800;
				*d = v | (31u << 16);
			} else {
				*d = (s->color + (uint32_t)pen) | (31u << 16);
			}
		}
	}
}

// strip work buffer: pen | priority << 16 (not on the stack: 14 KB; one renderer at a time)
static uint32_t buf[NS1_HEIGHT][SW];

void PLATFORM_HOT(ns1_draw_strip)(const ns1_frame_t *f, int x0, int x1, uint16_t *fb) {
	int w = x1 - x0;
	for (int y = 0; y < NS1_HEIGHT; y++)
		for (int x = 0; x < w; x++)
			buf[y][x] = NS1_BLACK;
	if (f->cx1 > f->cx0) {
		for (int n = 0; n < f->nlayers; n++)
			draw_layer(f, n, x0, x1, buf);
		for (int n = 0; n < f->nspr; n++) {
			const ns1_sprite_t *s = &f->spr[n];
			if (s->x < x1 && s->x + s->w > x0)
				draw_sprite(f, s, x0, x1, buf);
		}
	}
	// out to the frame buffer in its orientation
	switch (f->rot) {
	case NS1_ROT270:
		for (int x = 0; x < w; x++) {
			uint16_t *o = fb + (NS1_WIDTH - 1 - (x0 + x)) * NS1_HEIGHT;
			for (int y = 0; y < NS1_HEIGHT; y++)
				o[y] = (uint16_t)buf[y][x];
		}
		break;
	case NS1_ROT90:
		for (int x = 0; x < w; x++) {
			uint16_t *o = fb + (x0 + x) * NS1_HEIGHT + (NS1_HEIGHT - 1);
			for (int y = 0; y < NS1_HEIGHT; y++)
				o[-y] = (uint16_t)buf[y][x];
		}
		break;
	default:
		for (int y = 0; y < NS1_HEIGHT; y++)
			for (int x = 0; x < w; x++)
				fb[y * NS1_WIDTH + x0 + x] = (uint16_t)buf[y][x];
		break;
	}
}
