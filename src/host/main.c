// Host harness for the Namco System 1 core: runs the game headless with a
// scripted input sequence, writes frames (PPM, display orientation) and the
// audio (WAV), and prints CPU state for debugging.
//
// usage: ns1host <rom.bin> [options]
//   -n FRAMES        frames to run (default 600)
//   -s FRAME         save frame FRAME as frame_NNNNN.ppm (repeatable)
//   -e N             save every Nth frame
//   -o DIR           output directory (default .)
//   -w FILE          write the audio to FILE (WAV, 16-bit stereo)
//   -i SCRIPT        input script: "frame:what,frame:what..." where what is
//                    coin, start, fire, left, right, up, down, service,
//                    or -what to release (e.g. 300:coin,310:-coin)
//   -r               native orientation (no rotation)
//   -t               print timing
//   -v               print CPU PCs every 60 frames

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ns1.h"
#include "ns1_video.h"
#include "romblob.h"

static uint8_t *load_file(const char *path, long *size) {
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *buf = malloc((size_t)n);
	if (fread(buf, 1, (size_t)n, f) != (size_t)n) {
		fclose(f);
		free(buf);
		return NULL;
	}
	fclose(f);
	*size = n;
	return buf;
}

static void write_ppm(const char *path, const uint16_t *fb, int w, int h, const uint32_t *rgb) {
	FILE *f = fopen(path, "wb");
	if (!f)
		return;
	fprintf(f, "P6\n%d %d\n255\n", w, h);
	for (int i = 0; i < w * h; i++) {
		uint32_t c = rgb[fb[i]];
		uint8_t px[3] = {(uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c};
		fwrite(px, 1, 3, f);
	}
	fclose(f);
}

static void wav_header(FILE *f, uint32_t samples, int rate) {
	uint32_t data = samples * 4;
	uint8_t h[44];
	memcpy(h, "RIFF", 4);
	uint32_t v = 36 + data;
	memcpy(h + 4, &v, 4);
	memcpy(h + 8, "WAVEfmt ", 8);
	v = 16;
	memcpy(h + 16, &v, 4);
	uint16_t s = 1;
	memcpy(h + 20, &s, 2);
	s = 2;
	memcpy(h + 22, &s, 2);
	v = (uint32_t)rate;
	memcpy(h + 24, &v, 4);
	v = (uint32_t)rate * 4;
	memcpy(h + 28, &v, 4);
	s = 4;
	memcpy(h + 32, &s, 2);
	s = 16;
	memcpy(h + 34, &s, 2);
	memcpy(h + 36, "data", 4);
	memcpy(h + 40, &data, 4);
	fseek(f, 0, SEEK_SET);
	fwrite(h, 1, 44, f);
}

typedef struct {
	int frame;
	char what[16];
	int press;
} event_t;

static int parse_script(const char *s, event_t *ev, int max) {
	int n = 0;
	while (*s && n < max) {
		int fr;
		char what[16];
		if (sscanf(s, "%d:%15[^,]", &fr, what) != 2)
			break;
		ev[n].frame = fr;
		ev[n].press = what[0] != '-';
		strcpy(ev[n].what, what[0] == '-' ? what + 1 : what);
		n++;
		const char *c = strchr(s, ',');
		if (!c)
			break;
		s = c + 1;
	}
	return n;
}

static void apply(ns1_t *m, const event_t *e) {
	struct { const char *name; uint8_t *reg; uint8_t bit; } map[] = {
		{"coin", &m->in_coin, NS1_COIN_1},
		{"coin2", &m->in_coin, NS1_COIN_2},
		{"service", &m->in_coin, NS1_SERVICE1},
		{"start", &m->in_p1, NS1_IN_START},
		{"start2", &m->in_p2, NS1_IN_START},
		{"fire", &m->in_p1, NS1_IN_B1},
		{"b2", &m->in_p1, NS1_IN_B2},
		{"left", &m->in_p1, NS1_IN_LEFT},
		{"right", &m->in_p1, NS1_IN_RIGHT},
		{"up", &m->in_p1, NS1_IN_UP},
		{"down", &m->in_p1, NS1_IN_DOWN},
	};
	for (size_t i = 0; i < sizeof map / sizeof map[0]; i++) {
		if (!strcmp(map[i].name, e->what)) {
			if (e->press)
				*map[i].reg &= (uint8_t)~map[i].bit;
			else
				*map[i].reg |= map[i].bit;
			return;
		}
	}
	if (!strcmp(e->what, "test")) {                 // test switch (DIP 1)
		if (e->press) m->dipsw &= (uint8_t)~1; else m->dipsw |= 1;
		return;
	}
	fprintf(stderr, "unknown input %s\n", e->what);
}

int main(int argc, char **argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: ns1host <rom.bin> [-n frames] [-s frame]... [-e every] [-o dir] [-w wav] [-i script] [-r] [-t] [-v]\n");
		return 2;
	}
	long size;
	uint8_t *blob = load_file(argv[1], &size);
	if (!blob) {
		fprintf(stderr, "can't read %s\n", argv[1]);
		return 2;
	}
	int frames = 600, every = 0, timing = 0, verbose = 0, native = 0;
	int saves[64], nsaves = 0;
	const char *outdir = ".", *wavpath = NULL;
	event_t ev[256];
	int nev = 0;
	for (int i = 2; i < argc; i++) {
		if (!strcmp(argv[i], "-n") && i + 1 < argc) frames = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-s") && i + 1 < argc && nsaves < 64) saves[nsaves++] = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-e") && i + 1 < argc) every = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-o") && i + 1 < argc) outdir = argv[++i];
		else if (!strcmp(argv[i], "-w") && i + 1 < argc) wavpath = argv[++i];
		else if (!strcmp(argv[i], "-i") && i + 1 < argc) nev = parse_script(argv[++i], ev, 256);
		else if (!strcmp(argv[i], "-r")) native = 1;
		else if (!strcmp(argv[i], "-t")) timing = 1;
		else if (!strcmp(argv[i], "-v")) verbose = 1;
		else {
			fprintf(stderr, "bad option %s\n", argv[i]);
			return 2;
		}
	}

	static ns1_t m;
	static ns1_video_t video;
	static ns1_frame_t fr;
	static uint16_t fb[NS1_WIDTH * NS1_HEIGHT];
	static uint32_t rgb[NS1_BLACK + 1];
	if (ns1_init(&m, blob) != 0) {
		fprintf(stderr, "bad ROM blob\n");
		return 2;
	}
	ns1_video_init(&m);
	const romblob_header_t *h = (const romblob_header_t *)blob;
	int rot = native ? NS1_ROT0 : (h->flags & ROMBLOB_FLAG_ROT270) ? NS1_ROT270 : NS1_ROT90;

	FILE *wav = NULL;
	if (wavpath) {
		wav = fopen(wavpath, "wb");
		uint8_t z[44] = {0};
		fwrite(z, 1, 44, wav);
	}
	uint32_t wav_samples = 0;
	int16_t audio[2 * 1024];
	// samples per frame at 60.606 Hz, with the fraction carried
	double spf = (double)NS1_AUDIO_RATE * NS1_FRAME_CYCLES / NS1_CPU_HZ, acc = 0;

	clock_t t0 = clock();
	double render_s = 0;
	for (int f = 0; f < frames; f++) {
		for (int k = 0; k < nev; k++)
			if (ev[k].frame == f)
				apply(&m, &ev[k]);
		acc += spf;
		int n = (int)acc;
		acc -= n;
		ns1_run_frame(&m, &video, audio, n);
		if (wav) {
			fwrite(audio, 4, (size_t)n, wav);
			wav_samples += (uint32_t)n;
		}
		int save = every && f % every == 0;
		for (int k = 0; k < nsaves; k++)
			if (saves[k] == f)
				save = 1;
		if (save || timing) {
			clock_t r0 = clock();
			ns1_frame_setup(&fr, &video, &m, rot);
			for (int x = 0; x < NS1_WIDTH; x += 8)
				ns1_draw_strip(&fr, x, x + 8, fb);
			render_s += (double)(clock() - r0) / CLOCKS_PER_SEC;
			if (save) {
				ns1_palette_rgb(&m, rgb);
				char path[512];
				snprintf(path, sizeof path, "%s/frame_%05d.ppm", outdir, f);
				write_ppm(path, fb, NS1_FB_W(rot), NS1_FB_H(rot), rgb);
			}
		}
		if (verbose && f % 60 == 0)
			printf("frame %5d main pc=%04x sub pc=%04x snd pc=%04x mcu pc=%04x subres=%d\n", f,
			       m.cpu[0].pc, m.cpu[1].pc, m.cpu[2].pc, m.mcu.pc, m.subres);
	}
	double total = (double)(clock() - t0) / CLOCKS_PER_SEC;
	if (timing)
		printf("%d frames: %.3f s (%.1f fps), render %.3f s\n", frames, total, frames / total, render_s);
	if (wav) {
		wav_header(wav, wav_samples, NS1_AUDIO_RATE);
		fclose(wav);
	}
	return 0;
}
