/*
 * MCUboot's boot animation, "icon unfold", on a 384 x 128 1-bit screen: each
 * frame drawn by rule from three stored bitmaps (boot_splash_bitmaps.h). No
 * Zephyr header, so tests/boot_splash renders every frame on the host.
 *
 * - frames 0-3: blank;
 * - frames 4-15: the icon's four quadrants appear one by one, three frames
 *   apart, the icon at the horizontal centre;
 * - frames 16-21: hold;
 * - frames 22-31: the icon slides left to its place while the wordmark
 *   slides in from the right edge (10 steps);
 * - frames 32-35: hold;
 * - frames 36-52: the tagline is revealed in 17 steps, one character a frame,
 *   with a cursor that scales with the icon;
 * - frame 53 and later (BOOT_SPLASH_FINAL): the finished logo, the same as
 *   frame 52.
 *
 * The approved preview's compose() and layout() (its 1.5x set), with its
 * rounding (half up).
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef TOHANDS_MCUBOOT_BOOT_SPLASH_ANIM_H_
#define TOHANDS_MCUBOOT_BOOT_SPLASH_ANIM_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOOT_SPLASH_W 384U
#define BOOT_SPLASH_H 128U

/* Frames 0 to 52 move; frame 53 and later show the finished logo. */
#define BOOT_SPLASH_FRAMES 53U
#define BOOT_SPLASH_FINAL  BOOT_SPLASH_FRAMES
/* Frames 0 to 15: the icon builds up at the centre. */
#define BOOT_SPLASH_ICON_FRAMES 16U

/* A screen area: columns x0 to x1 - 1, rows y0 to y1 - 1; empty when x1 <= x0. */
struct boot_splash_rect {
	uint16_t x0;
	uint16_t y0;
	uint16_t x1;
	uint16_t y1;
};

/*
 * The area where frame `to` can differ from frame `from`: every pixel that
 * differs is inside it (it may be larger). Empty when nothing changes.
 */
void boot_splash_changed(unsigned int from, unsigned int to, struct boot_splash_rect *r);

/*
 * Renders the `rows` rows from y0 of the columns x0 to x0 + w - 1 of `frame`
 * into `out`: `pitch` bytes per row, the leftmost pixel in the most
 * significant bit, 1 = ink; the bits after the last pixel of a row are 0.
 * Fastest with rows asked for top to bottom: the bitmaps are decoded row by
 * row, and a row above the last one decoded starts its bitmap again.
 */
void boot_splash_render(unsigned int frame, unsigned int x0, unsigned int y0, unsigned int w,
			unsigned int rows, uint8_t *out, size_t pitch);

#endif /* TOHANDS_MCUBOOT_BOOT_SPLASH_ANIM_H_ */
