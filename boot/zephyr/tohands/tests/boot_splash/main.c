/*
 * Host test for boot_splash_anim.c, MCUboot's boot animation, and its
 * stored bitmaps (boot_splash_bitmaps.h). A reference renderer here
 * follows the approved preview's layout() and compose() (the 1.5x set) on
 * the text rows of bitmaps.json (preview_bitmaps.h), with JavaScript's
 * Math.round. Checked:
 *
 * - every pixel of frames 0 to 60 against the reference (the packed bitmaps
 *   decode to the text rows, and the frame rules match the preview's);
 * - the finished logo (frames 52 and 53): 5,525 ink pixels from x 52 to 329
 *   and y 40 to 108, as the preview's 1.5x set; rows rendered one at a time
 *   bottom to top (each restarts the bitmaps' decoding) equal the frame;
 * - for each step MCUboot draws (every frame to the next, and the jumps to
 *   the finished logo of the shorter choices), every changed pixel is inside
 *   the changed area, and the area rendered on whole 3-pixel groups equals
 *   the frame, with the padding bits 0;
 * - the bytes each step sends to the ST7586S (its RAM holds 3 pixels a
 *   byte), printed with the bus time at the measured 1.18 us a byte.
 *
 *   boot/zephyr/tohands/tests/boot_splash/run.sh [directory for PBM files of every frame]
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../boot_splash_anim.h"
#include "preview_bitmaps.h"

#define W BOOT_SPLASH_W
#define H BOOT_SPLASH_H

static int failures;

#define CHECK(cond, ...)                                                                           \
	do {                                                                                       \
		if (!(cond)) {                                                                     \
			printf("FAIL %s:%d: ", __FILE__, __LINE__);                                \
			printf(__VA_ARGS__);                                                       \
			printf("\n");                                                              \
			failures++;                                                                \
		}                                                                                  \
	} while (0)

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* The preview's layout(), from the bitmaps' sizes: the block centred on (191, 74). */
static int pos_icon[2], pos_word[2], pos_tag[2], cxi;

static int js_round(double v)
{
	return (int)floor(v + 0.5);
}

static void layout(void)
{
	const int iw = (int)strlen(ref_icon[0]), ih = (int)ARRAY_LEN(ref_icon);
	const int ww = (int)strlen(ref_word[0]), wh = (int)ARRAY_LEN(ref_word);
	const int tw = (int)strlen(ref_tag[0]), th = (int)ARRAY_LEN(ref_tag);
	const int gap = js_round(iw * 14 / 46.0), tgap = js_round(wh * 5 / 24.0);
	const int total = iw + gap + ww, x0 = js_round(191 - total / 2.0);
	const int block_h = ih > wh + tgap + th ? ih : wh + tgap + th;
	int y0 = js_round(74 - block_h / 2.0);
	int wy;

	y0 = y0 < (int)H - block_h - 1 ? y0 : (int)H - block_h - 1;
	y0 = y0 > 8 ? y0 : 8;
	wy = y0 + js_round((block_h - (wh + tgap + th)) / 2.0);
	pos_icon[0] = x0;
	pos_icon[1] = y0 + js_round((block_h - ih) / 2.0);
	pos_word[0] = x0 + iw + gap;
	pos_word[1] = wy;
	pos_tag[0] = x0 + iw + gap + js_round((ww - tw) / 2.0);
	pos_tag[1] = wy + wh + tgap;
	cxi = js_round((W - iw) / 2.0);
}

enum keep {
	KEEP_ALL,
	KEEP_QUADS,
	KEEP_LEFT_OF,
};

/* The preview's put(): sets the ink of rows at (ox, oy), with its keep() rules. */
static void put(uint8_t *buf, const char *const *rows, size_t n, int ox, int oy, enum keep keep,
		int arg)
{
	const int iw = (int)strlen(rows[0]);
	const int ih = (int)n;

	for (int y = 0; y < ih; y++) {
		for (int x = 0; x < iw; x++) {
			bool k = true;

			if (rows[y][x] != '#') {
				continue;
			}
			if (keep == KEEP_QUADS) {
				const int q = (x >= iw / 2.0 ? 1 : 0) + (y >= ih / 2.0 ? 2 : 0);

				k = q < arg;
			} else if (keep == KEEP_LEFT_OF) {
				k = x < arg;
			}
			if (k && ox + x >= 0 && ox + x < (int)W && oy + y >= 0 && oy + y < (int)H) {
				buf[(oy + y) * W + ox + x] = 1;
			}
		}
	}
}

/* The preview's compose(f, buf). */
static void compose(int f, uint8_t *buf)
{
	const int iw = (int)strlen(ref_icon[0]), ih = (int)ARRAY_LEN(ref_icon);

	memset(buf, 0, W * H);
	if (f < 4) {
		return;
	}
	if (f < 22) {
		int n = (int)floor((f - 4) / 3.0) + 1;

		n = n < 4 ? n : 4;
		put(buf, ref_icon, ARRAY_LEN(ref_icon), cxi, pos_icon[1], KEEP_QUADS, n);
		return;
	}
	if (f < 32) {
		const int k = f - 21;

		put(buf, ref_icon, ARRAY_LEN(ref_icon), js_round(cxi + (pos_icon[0] - cxi) * k / 10.0),
		    pos_icon[1], KEEP_ALL, 0);
		put(buf, ref_word, ARRAY_LEN(ref_word), js_round(W + (pos_word[0] - (int)W) * k / 10.0),
		    pos_word[1], KEEP_ALL, 0);
		return;
	}
	put(buf, ref_icon, ARRAY_LEN(ref_icon), pos_icon[0], pos_icon[1], KEEP_ALL, 0);
	put(buf, ref_word, ARRAY_LEN(ref_word), pos_word[0], pos_word[1], KEEP_ALL, 0);
	if (f < 36) {
		return;
	}

	const int n = (f - 35) < 17 ? f - 35 : 17;
	const int tw = (int)strlen(ref_tag[0]);
	const int edge = js_round(tw * n / 17.0);
	const int th = (int)ARRAY_LEN(ref_tag);

	put(buf, ref_tag, ARRAY_LEN(ref_tag), pos_tag[0], pos_tag[1], KEEP_LEFT_OF, edge);
	if (n < 17) {
		const int cw = js_round(iw / 9.0) > 5 ? js_round(iw / 9.0) : 5;
		const int ch = js_round(ih / 46.0) > 1 ? js_round(ih / 46.0) : 1;

		for (int d = 0; d < cw; d++) {
			for (int e = 0; e < ch; e++) {
				const int x = pos_tag[0] + edge + 1 + d;
				const int y = pos_tag[1] + th - 1 - e;

				if (x < (int)W && y < (int)H) {
					buf[y * W + x] = 1;
				}
			}
		}
	}
}

static uint8_t ref[W * H];
static uint8_t prev[W * H];
static uint8_t got[W * H];

static unsigned int count(const uint8_t *buf)
{
	unsigned int n = 0;

	for (size_t i = 0; i < W * H; i++) {
		n += buf[i];
	}
	return n;
}

/* A whole frame from boot_splash_render(), one byte a pixel. */
static void frame_of(unsigned int f, uint8_t *buf)
{
	static uint8_t packed[W / 8U * H];

	boot_splash_render(f, 0, 0, W, H, packed, W / 8U);
	for (unsigned int y = 0; y < H; y++) {
		for (unsigned int x = 0; x < W; x++) {
			buf[y * W + x] = (packed[y * (W / 8U) + x / 8U] >> (7U - x % 8U)) & 1U;
		}
	}
}

static void write_pbm(const char *dir, unsigned int f, const uint8_t *buf)
{
	char path[512];
	FILE *fp;

	snprintf(path, sizeof(path), "%s/frame-%02u.pbm", dir, f);
	fp = fopen(path, "w");
	if (fp == NULL) {
		CHECK(false, "cannot write %s", path);
		return;
	}
	fprintf(fp, "P1\n%u %u\n", W, H);
	for (unsigned int y = 0; y < H; y++) {
		for (unsigned int x = 0; x < W; x++) {
			fputc(buf[y * W + x] ? '1' : '0', fp);
		}
		fputc('\n', fp);
	}
	fclose(fp);
}

/* The bytes one step sends; checks the step's area and its rendering. */
static unsigned int check_step(unsigned int from, unsigned int to)
{
	static uint8_t out[W / 8U * H];
	struct boot_splash_rect r;
	uint8_t a[W * H];
	uint8_t b[W * H];
	unsigned int x0;
	unsigned int x1;
	unsigned int pitch;

	frame_of(from, a);
	frame_of(to, b);
	boot_splash_changed(from, to, &r);
	for (unsigned int y = 0; y < H; y++) {
		for (unsigned int x = 0; x < W; x++) {
			if (a[y * W + x] != b[y * W + x]) {
				CHECK(r.x0 < r.x1 && x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1,
				      "step %u to %u: pixel (%u, %u) changes outside (%u-%u, %u-%u)", from,
				      to, x, y, r.x0, r.x1, r.y0, r.y1);
			}
		}
	}
	if (r.x1 <= r.x0) {
		return 0;
	}
	/* On whole 3-pixel groups, as MCUboot sends it. */
	x0 = r.x0 / 3U * 3U;
	x1 = (r.x1 + 2U) / 3U * 3U;
	x1 = x1 < W ? x1 : W;
	pitch = (x1 - x0 + 7U) / 8U;
	memset(out, 0xA5, sizeof(out));
	boot_splash_render(to, x0, r.y0, x1 - x0, r.y1 - r.y0, out, pitch);
	for (unsigned int y = r.y0; y < r.y1; y++) {
		for (unsigned int c = 0; c < pitch * 8U; c++) {
			const unsigned int v = (out[(y - r.y0) * pitch + c / 8U] >> (7U - c % 8U)) & 1U;
			const unsigned int want = (c < x1 - x0) ? b[y * W + x0 + c] : 0U;

			CHECK(v == want, "step %u to %u: rendered (%u, %u) is %u", from, to, x0 + c, y, v);
		}
	}
	return (x1 - x0) / 3U * (r.y1 - r.y0);
}

int main(int argc, char **argv)
{
	static const struct {
		unsigned int frame;
		unsigned int ink;
	} key[] = {{52, 5525}, {53, 5525}};
	static const unsigned int shown[] = {4, 13, 26, 31, 52, 53};
	unsigned int total = 0;
	unsigned int most = 0;
	unsigned int most_at = 0;

	layout();
	printf("layout: icon (%d, %d), wordmark (%d, %d), tagline (%d, %d), icon centred at x %d\n",
	       pos_icon[0], pos_icon[1], pos_word[0], pos_word[1], pos_tag[0], pos_tag[1], cxi);

	/* Every pixel of every frame against the preview's rules. */
	for (unsigned int f = 0; f <= 60U; f++) {
		compose((int)f, ref);
		frame_of(f, got);
		for (size_t i = 0; i < W * H; i++) {
			CHECK(got[i] == ref[i], "frame %u: pixel (%zu, %zu) is %u, the preview %u", f,
			      i % W, i / W, got[i], ref[i]);
			if (got[i] != ref[i]) {
				break;
			}
		}
		if (argc > 1) {
			write_pbm(argv[1], f, got);
		}
	}
	for (size_t i = 0; i < ARRAY_LEN(key); i++) {
		frame_of(key[i].frame, got);
		CHECK(count(got) == key[i].ink, "frame %u: %u ink pixels, the preview %u", key[i].frame,
		      count(got), key[i].ink);
	}
	for (size_t i = 0; i < ARRAY_LEN(shown); i++) {
		frame_of(shown[i], got);
		printf("frame %2u: %4u ink pixels\n", shown[i], count(got));
	}
	/* The finished logo's ink spans x 52..329, y 40..108. */
	{
		unsigned int bx0 = W, by0 = H, bx1 = 0, by1 = 0;

		frame_of(BOOT_SPLASH_FINAL, got);
		for (unsigned int y = 0; y < H; y++) {
			for (unsigned int x = 0; x < W; x++) {
				if (got[y * W + x]) {
					bx0 = x < bx0 ? x : bx0;
					by0 = y < by0 ? y : by0;
					bx1 = x > bx1 ? x : bx1;
					by1 = y > by1 ? y : by1;
				}
			}
		}
		CHECK(bx0 == 52 && bx1 == 329 && by0 == 40 && by1 == 108,
		      "the finished logo spans x %u..%u, y %u..%u", bx0, bx1, by0, by1);
		printf("finished logo: x %u..%u, y %u..%u\n", bx0, bx1, by0, by1);
	}
	/* Rows asked for bottom to top (each one starts the bitmaps' decoding again). */
	{
		static uint8_t row[W / 8U];

		frame_of(BOOT_SPLASH_FINAL, ref);
		for (int y = (int)H - 1; y >= 0; y--) {
			boot_splash_render(BOOT_SPLASH_FINAL, 0, (unsigned int)y, W, 1, row, sizeof(row));
			for (unsigned int x = 0; x < W; x++) {
				CHECK(((row[x / 8U] >> (7U - x % 8U)) & 1U) == ref[y * W + x],
				      "row %d rendered alone differs at x %u", y, x);
			}
		}
	}
	frame_of(BOOT_SPLASH_FRAMES - 1U, prev);
	frame_of(BOOT_SPLASH_FINAL, got);
	CHECK(memcmp(prev, got, sizeof(got)) == 0, "frame 52 differs from the finished logo");

	/* The whole animation, a frame at a time. */
	for (unsigned int f = 1; f <= BOOT_SPLASH_FINAL; f++) {
		const unsigned int bytes = check_step(f - 1U, f);

		total += bytes;
		if (bytes > most) {
			most = bytes;
			most_at = f;
		}
	}
	printf("full: %u bytes to the panel in all, the most %u at frame %u "
	       "(%.1f ms at 1.18 us a byte)\n",
	       total, most, most_at, most * 1.18e-3);
	/* The shorter choices: the icon, then the finished logo; the finished logo at once. */
	printf("icon then logo: %u bytes in the last step\n",
	       check_step(BOOT_SPLASH_ICON_FRAMES - 1U, BOOT_SPLASH_FINAL));
	printf("static logo: %u bytes\n", check_step(0, BOOT_SPLASH_FINAL));

	if (failures != 0) {
		printf("boot_splash: %d checks failed\n", failures);
		return 1;
	}
	printf("boot_splash: all checks passed\n");
	return 0;
}
