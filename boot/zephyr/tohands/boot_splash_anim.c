/*
 * MCUboot's boot animation, frame by frame from the three bitmaps
 * (boot_splash_anim.h says what each frame shows). The bitmaps are stored
 * coded (boot_splash_bitmaps.h, tests/boot_splash/gen_bitmaps.py): each row
 * XORed with the row above, the runs of 0s and 1s of all rows as Rice codes.
 * They are decoded a row at a time into one row buffer per bitmap, no copy
 * of a whole bitmap.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "boot_splash_anim.h"
#include "boot_splash_bitmaps.h"

/* The tagline: "Your Helping Hand", one character a frame. */
#define TAG_CHARS   17
/* The cursor starts one pixel after the revealed part, on the tagline's last rows. */
#define CURSOR_GAP  1
#define SLIDE_STEPS 10

#define MAX2(a, b) ((a) > (b) ? (a) : (b))
#define ROW_BYTES  ((MAX2(MAX2(SPLASH_ICON_W, SPLASH_WORD_W), SPLASH_TAG_W) + 7U) / 8U)

enum part {
	ICON,
	WORD,
	TAG,
	PARTS,
};

struct bitmap {
	const uint8_t *code;
	uint16_t w;
	uint16_t h;
	uint8_t k[2]; /* Rice parameters of the 0-runs and the 1-runs */
};

static const struct bitmap bitmaps[PARTS] = {
	[ICON] = {splash_icon_code, SPLASH_ICON_W, SPLASH_ICON_H, {SPLASH_ICON_K0, SPLASH_ICON_K1}},
	[WORD] = {splash_word_code, SPLASH_WORD_W, SPLASH_WORD_H, {SPLASH_WORD_K0, SPLASH_WORD_K1}},
	[TAG] = {splash_tag_code, SPLASH_TAG_W, SPLASH_TAG_H, {SPLASH_TAG_K0, SPLASH_TAG_K1}},
};

/* A bitmap's decoder: line[] holds row `next` - 1 (all 0 before the first row). */
static struct decoder {
	uint32_t bit; /* the next bit of the code */
	uint32_t run; /* bits left in the current run */
	uint16_t next;
	uint8_t val; /* the current run's bit */
	uint8_t line[ROW_BYTES];
} decoders[PARTS];

static unsigned int code_bit(const struct bitmap *bm, struct decoder *d)
{
	const unsigned int b = (bm->code[d->bit >> 3] >> (7U - (d->bit & 7U))) & 1U;

	d->bit++;
	return b;
}

static uint32_t code_rice(const struct bitmap *bm, struct decoder *d, unsigned int k)
{
	uint32_t v = 0;

	while (code_bit(bm, d) != 0U) {
		v++;
	}
	for (unsigned int i = 0; i < k; i++) {
		v = (v << 1) | code_bit(bm, d);
	}
	return v;
}

/* Row r of a bitmap, 1 = ink, leftmost pixel in the most significant bit. */
static const uint8_t *row_of(enum part p, unsigned int r)
{
	const struct bitmap *bm = &bitmaps[p];
	struct decoder *d = &decoders[p];

	if (d->next > r + 1U || d->next == 0U) {
		memset(d, 0, sizeof(*d));
		d->run = code_rice(bm, d, bm->k[0]);
	}
	while (d->next <= r) {
		for (unsigned int x = 0; x < bm->w; x++) {
			while (d->run == 0U) {
				d->val ^= 1U;
				d->run = code_rice(bm, d, bm->k[d->val]);
			}
			if (d->val != 0U) {
				d->line[x / 8U] ^= (uint8_t)(0x80U >> (x % 8U));
			}
			d->run--;
		}
		d->next++;
	}
	return d->line;
}

/* What a frame shows. */
struct state {
	unsigned int quads; /* icon quadrants shown, 0 to 4 */
	int icon_x;
	bool word;
	int word_x;
	bool tag;
	int tag_edge; /* tagline columns shown */
	bool cursor;
};

/* num / den rounded half up, for num >= 0 and den > 0 (the preview's Math.round). */
static int round_div(int num, int den)
{
	return (2 * num + den) / (2 * den);
}

static void state_of(unsigned int frame, struct state *s)
{
	memset(s, 0, sizeof(*s));
	s->icon_x = SPLASH_ICON_CX;
	if (frame < 4U) {
		return;
	}
	if (frame < 22U) {
		s->quads = (frame - 4U) / 3U + 1U;
		if (s->quads > 4U) {
			s->quads = 4U;
		}
		return;
	}
	s->quads = 4U;
	s->word = true;
	if (frame < 32U) {
		const int k = (int)frame - 21;

		s->icon_x = round_div(SPLASH_ICON_CX * SLIDE_STEPS + (SPLASH_ICON_X - SPLASH_ICON_CX) * k,
				      SLIDE_STEPS);
		s->word_x = round_div((int)BOOT_SPLASH_W * SLIDE_STEPS +
					      (SPLASH_WORD_X - (int)BOOT_SPLASH_W) * k,
				      SLIDE_STEPS);
		return;
	}
	s->icon_x = SPLASH_ICON_X;
	s->word_x = SPLASH_WORD_X;
	if (frame < 36U) {
		return;
	}

	const int n = (frame - 35U < (unsigned int)TAG_CHARS) ? (int)frame - 35 : TAG_CHARS;

	s->tag = true;
	s->tag_edge = round_div((int)SPLASH_TAG_W * n, TAG_CHARS);
	s->cursor = n < TAG_CHARS;
}

static bool bit_at(const uint8_t *line, int x)
{
	return (line[(unsigned int)x / 8U] & (0x80U >> ((unsigned int)x % 8U))) != 0U;
}

/* Adds the box (x0, y0, w, h), clipped to the screen, to r. */
static void add_box(struct boot_splash_rect *r, int x0, int y0, unsigned int w, unsigned int h)
{
	int x1 = x0 + (int)w;
	int y1 = y0 + (int)h;

	x0 = x0 < 0 ? 0 : x0;
	y0 = y0 < 0 ? 0 : y0;
	x1 = x1 > (int)BOOT_SPLASH_W ? (int)BOOT_SPLASH_W : x1;
	y1 = y1 > (int)BOOT_SPLASH_H ? (int)BOOT_SPLASH_H : y1;
	if (x1 <= x0 || y1 <= y0) {
		return;
	}
	if (r->x1 <= r->x0) {
		*r = (struct boot_splash_rect){(uint16_t)x0, (uint16_t)y0, (uint16_t)x1, (uint16_t)y1};
		return;
	}
	r->x0 = (uint16_t)(x0 < r->x0 ? x0 : r->x0);
	r->y0 = (uint16_t)(y0 < r->y0 ? y0 : r->y0);
	r->x1 = (uint16_t)(x1 > r->x1 ? x1 : r->x1);
	r->y1 = (uint16_t)(y1 > r->y1 ? y1 : r->y1);
}

/* Adds the boxes of the parts of s that differ from o. */
static void add_changed(struct boot_splash_rect *r, const struct state *s, const struct state *o)
{
	if (s->quads > 0U && (s->quads != o->quads || s->icon_x != o->icon_x)) {
		add_box(r, s->icon_x, SPLASH_ICON_Y, SPLASH_ICON_W, SPLASH_ICON_H);
	}
	if (s->word && (!o->word || s->word_x != o->word_x)) {
		add_box(r, s->word_x, SPLASH_WORD_Y, SPLASH_WORD_W, SPLASH_WORD_H);
	}
	if (s->tag && (s->tag != o->tag || s->tag_edge != o->tag_edge || s->cursor != o->cursor)) {
		/* The tagline and the cursor, wherever it is. */
		add_box(r, SPLASH_TAG_X, SPLASH_TAG_Y, SPLASH_TAG_W + CURSOR_GAP + SPLASH_CURSOR_W,
			SPLASH_TAG_H);
	}
}

void boot_splash_changed(unsigned int from, unsigned int to, struct boot_splash_rect *r)
{
	struct state a;
	struct state b;

	state_of(from, &a);
	state_of(to, &b);
	*r = (struct boot_splash_rect){0};
	add_changed(r, &a, &b);
	add_changed(r, &b, &a);
}

/* Row y's line of a part at row `top` and `h` rows high, or NULL when y is outside it. */
static const uint8_t *line_at(bool shown, enum part p, int top, int y)
{
	return (shown && y >= top && y < top + (int)bitmaps[p].h) ? row_of(p, (unsigned int)(y - top))
								  : NULL;
}

void boot_splash_render(unsigned int frame, unsigned int x0, unsigned int y0, unsigned int w,
			unsigned int rows, uint8_t *out, size_t pitch)
{
	struct state s;

	state_of(frame, &s);
	for (unsigned int r = 0; r < rows; r++) {
		const int y = (int)(y0 + r);
		const uint8_t *icon = line_at(s.quads > 0U, ICON, SPLASH_ICON_Y, y);
		const uint8_t *word = line_at(s.word, WORD, SPLASH_WORD_Y, y);
		const uint8_t *tag = line_at(s.tag, TAG, SPLASH_TAG_Y, y);
		const int ty = y - SPLASH_TAG_Y;
		const bool cursor_row = s.cursor && ty >= (int)(SPLASH_TAG_H - SPLASH_CURSOR_H) &&
					ty < (int)SPLASH_TAG_H;
		/* The icon's lower quadrants are 2 and 3. */
		const unsigned int quad_y =
			(icon != NULL && 2 * (y - SPLASH_ICON_Y) >= (int)SPLASH_ICON_H) ? 2U : 0U;
		uint8_t *row = &out[r * pitch];

		memset(row, 0, pitch);
		for (unsigned int c = 0; c < w; c++) {
			const int x = (int)(x0 + c);
			const int ix = x - s.icon_x;
			const int wx = x - s.word_x;
			const int tx = x - SPLASH_TAG_X;
			bool ink = false;

			if (icon != NULL && ix >= 0 && ix < (int)SPLASH_ICON_W) {
				const unsigned int quad = (2 * ix >= (int)SPLASH_ICON_W ? 1U : 0U) + quad_y;

				ink = quad < s.quads && bit_at(icon, ix);
			}
			if (!ink && word != NULL && wx >= 0 && wx < (int)SPLASH_WORD_W) {
				ink = bit_at(word, wx);
			}
			if (!ink && tag != NULL && tx >= 0 && tx < s.tag_edge) {
				ink = bit_at(tag, tx);
			}
			if (!ink && cursor_row) {
				ink = tx >= s.tag_edge + CURSOR_GAP &&
				      tx < s.tag_edge + CURSOR_GAP + (int)SPLASH_CURSOR_W;
			}
			if (ink) {
				row[c / 8U] |= (uint8_t)(0x80U >> (c % 8U));
			}
		}
	}
}
