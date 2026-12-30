/*
 * MCUboot's install progress on the display. While MCUboot is busy and the
 * application is not running, the screen shows what MCUboot does, so that
 * the panel does not keep the application's last frame (a swap of a 7.6 MB
 * image takes about 155 s on the Calci V6 Lite):
 *
 * - "Checking update" when an image needs a swap (an update or a revert),
 *   while MCUboot validates it;
 * - "Installing update" (update) or "Restoring previous version" (revert),
 *   with a progress bar and the percent done, also when a swap resumes after
 *   a reset (its first frame shows the percent already done);
 * - "Update installed. Starting..." (or "Version restored. Starting...")
 *   at the end of the swap, until the application draws;
 * - "Removing invalid update" while MCUboot scrambles an image that is not
 *   valid.
 *
 * Every screen also says "Do not turn off.". The data comes from MCUboot's
 * progress hooks (CONFIG_BOOT_PROGRESS_HOOKS; prototypes in
 * bootutil/boot_hooks.h).
 *
 * The display initializes when one of these starts, or for the boot picture
 * (boot_splash.c, TOHANDS_MCUBOOT_BOOT_SPLASH) just before the jump: its
 * devicetree node must have zephyr,deferred-init (MCUboot's overlay for the
 * board). Without the boot picture a normal boot neither resets nor clears
 * the panel. Once this starts, the boot picture draws nothing. The backlight turns on
 * with the first frame when the /zephyr,user node has backlight-gpios and
 * TOHANDS_MCUBOOT_INSTALL_PROGRESS_BACKLIGHT is set (the default). A
 * display error stops the drawing and never changes what MCUboot does.
 *
 * MCUboot on the ESP32 runs from IRAM and DRAM only (no code or data in
 * flash-mapped memory), and the hooks run between flash operations, never
 * during one, so the flash cache state does not matter here.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/util.h>

#include "boot_display.h"
#include "bootutil/boot_hooks.h"
#include "bootutil/bootutil_log.h"
#include "bootutil/bootutil_public.h"

#if !defined(MCUBOOT_PROGRESS_HOOKS)
#error "TOHANDS_MCUBOOT_INSTALL_PROGRESS needs MCUboot's progress hooks (CONFIG_BOOT_PROGRESS_HOOKS)"
#endif

BOOT_LOG_MODULE_DECLARE(mcuboot);

#define DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define USER_NODE    DT_PATH(zephyr_user)

BUILD_ASSERT(DT_PROP(DISPLAY_NODE, zephyr_deferred_init),
	     "install progress: give the zephyr,display node zephyr,deferred-init in MCUboot's "
	     "devicetree, or every boot resets and clears the panel");

#define SCREEN_W DT_PROP(DISPLAY_NODE, width)
#define SCREEN_H DT_PROP(DISPLAY_NODE, height)

/* The tallest band drawn at once: the percent at scale 4 (7 x 4 rows). */
#define BAND_ROWS  32
#define BAND_PITCH DIV_ROUND_UP(SCREEN_W, 8)

BUILD_ASSERT(SCREEN_H >= 64, "install progress: the layout needs 64 rows or more");

enum phase {
	PHASE_NONE,
	PHASE_CHECK,
	PHASE_INSTALL,
	PHASE_RESTORE,
	PHASE_ERASE,
};

static const char *const phase_text[] = {
	[PHASE_CHECK] = "Checking update",
	[PHASE_INSTALL] = "Installing update",
	[PHASE_RESTORE] = "Restoring previous version",
	[PHASE_ERASE] = "Removing invalid update",
};

static const char installed_text[] = "Update installed. Starting...";
static const char restored_text[] = "Version restored. Starting...";
static const char warning_text[] = "Do not turn off.";

/*
 * 5 x 7 glyphs, only the characters of the texts above, the digits and '%'.
 * One byte per column, left to right; bit 0 is the top row. The usual 5 x 7
 * LCD glyph shapes, checked by rendering every text on the host.
 */
struct glyph {
	char c;
	uint8_t col[5];
};

static const struct glyph font[] = {
	{' ', {0x00, 0x00, 0x00, 0x00, 0x00}}, {'%', {0x23, 0x13, 0x08, 0x64, 0x62}},
	{'.', {0x00, 0x60, 0x60, 0x00, 0x00}}, {'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}},
	{'1', {0x00, 0x42, 0x7F, 0x40, 0x00}}, {'2', {0x42, 0x61, 0x51, 0x49, 0x46}},
	{'3', {0x21, 0x41, 0x45, 0x4B, 0x31}}, {'4', {0x18, 0x14, 0x12, 0x7F, 0x10}},
	{'5', {0x27, 0x45, 0x45, 0x45, 0x39}}, {'6', {0x3C, 0x4A, 0x49, 0x49, 0x30}},
	{'7', {0x01, 0x71, 0x09, 0x05, 0x03}}, {'8', {0x36, 0x49, 0x49, 0x49, 0x36}},
	{'9', {0x06, 0x49, 0x49, 0x29, 0x1E}}, {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}},
	{'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}}, {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}},
	{'R', {0x7F, 0x09, 0x19, 0x29, 0x46}}, {'S', {0x46, 0x49, 0x49, 0x49, 0x31}},
	{'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}}, {'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}},
	{'a', {0x20, 0x54, 0x54, 0x54, 0x78}}, {'c', {0x38, 0x44, 0x44, 0x44, 0x20}},
	{'d', {0x38, 0x44, 0x44, 0x48, 0x7F}}, {'e', {0x38, 0x54, 0x54, 0x54, 0x18}},
	{'f', {0x08, 0x7E, 0x09, 0x01, 0x02}}, {'g', {0x0C, 0x52, 0x52, 0x52, 0x3E}},
	{'h', {0x7F, 0x08, 0x04, 0x04, 0x78}}, {'i', {0x00, 0x44, 0x7D, 0x40, 0x00}},
	{'k', {0x7F, 0x10, 0x28, 0x44, 0x00}}, {'l', {0x00, 0x41, 0x7F, 0x40, 0x00}},
	{'m', {0x7C, 0x04, 0x18, 0x04, 0x78}}, {'n', {0x7C, 0x08, 0x04, 0x04, 0x78}},
	{'o', {0x38, 0x44, 0x44, 0x44, 0x38}}, {'p', {0x7C, 0x14, 0x14, 0x14, 0x08}},
	{'r', {0x7C, 0x08, 0x04, 0x04, 0x08}}, {'s', {0x48, 0x54, 0x54, 0x54, 0x20}},
	{'t', {0x04, 0x3F, 0x44, 0x40, 0x20}}, {'u', {0x3C, 0x40, 0x40, 0x20, 0x7C}},
	{'v', {0x1C, 0x20, 0x40, 0x20, 0x1C}},
};

#define GLYPH_W 5
#define GLYPH_H 7
#define CELL_W  6 /* one blank column between characters */

#define PERCENT_NONE -1  /* no bar and no percent on the screen */
#define PERCENT_DONE 101 /* the end text instead of the bar */

static struct {
	const struct device *dev;
	bool started;
	bool failed;
	bool msb_first;
	bool inverted; /* MONO01: 1 = pixel off */
	enum phase phase;
	int percent;
	/* Text scale, and the top row of each band. */
	uint8_t scale;
	uint16_t title_y;
	uint16_t bar_y;
	uint16_t bar_h;
	uint16_t percent_y;
	uint16_t warning_y;
} ui;

static uint8_t band[BAND_PITCH * BAND_ROWS];

static void band_set(uint16_t x, uint16_t y)
{
	if (x >= SCREEN_W || y >= BAND_ROWS) {
		return;
	}
	band[y * BAND_PITCH + x / 8U] |= ui.msb_first ? BIT(7 - (x % 8U)) : BIT(x % 8U);
}

static void band_fill(uint16_t x0, uint16_t x1, uint16_t y0, uint16_t y1)
{
	for (uint16_t y = y0; y < y1; y++) {
		for (uint16_t x = x0; x < x1; x++) {
			band_set(x, y);
		}
	}
}

static const struct glyph *glyph_of(char c)
{
	for (size_t i = 0; i < ARRAY_SIZE(font); i++) {
		if (font[i].c == c) {
			return &font[i];
		}
	}
	return &font[0];
}

/* Draws s centred, from row y of the band. */
static void band_text(const char *s, uint8_t scale, uint16_t y)
{
	const size_t n = strlen(s);
	const uint16_t w = n ? (uint16_t)((n * CELL_W - 1U) * scale) : 0U;
	uint16_t x = (w < SCREEN_W) ? (SCREEN_W - w) / 2U : 0U;

	for (; *s != '\0'; s++, x += CELL_W * scale) {
		const struct glyph *g = glyph_of(*s);

		for (uint16_t c = 0; c < GLYPH_W; c++) {
			for (uint16_t r = 0; r < GLYPH_H; r++) {
				if (g->col[c] & BIT(r)) {
					band_fill(x + c * scale, x + (c + 1U) * scale,
						  y + r * scale, y + (r + 1U) * scale);
				}
			}
		}
	}
}

/* Sends the first rows of the band to the screen rows y..y+rows-1, then clears it. */
static void band_flush(uint16_t y, uint16_t rows)
{
	const struct display_buffer_descriptor desc = {
		.buf_size = BAND_PITCH * rows,
		.width = SCREEN_W,
		.height = rows,
		.pitch = BAND_PITCH * 8U,
	};

	if (ui.failed || rows == 0U || y + rows > SCREEN_H) {
		goto out;
	}
	if (ui.inverted) {
		for (size_t i = 0; i < desc.buf_size; i++) {
			band[i] = (uint8_t)~band[i];
		}
	}
	if (display_write(ui.dev, 0, y, &desc, band) != 0) {
		ui.failed = true;
	}
out:
	memset(band, 0, sizeof(band));
}

static void draw_title(void)
{
	band_text(phase_text[ui.phase], ui.scale, 0);
	band_flush(ui.title_y, GLYPH_H * ui.scale);
}

/* The bar and percent bands: empty, a bar and its percent, or the end text. */
static void draw_progress(void)
{
	const uint16_t margin = SCREEN_W / 24U;
	const uint16_t x0 = margin;
	const uint16_t x1 = SCREEN_W - margin;
	const uint16_t inner = x1 - x0 - 8U;

	if (ui.percent == PERCENT_DONE) {
		band_text(ui.phase == PHASE_RESTORE ? restored_text : installed_text, ui.scale,
			  (ui.bar_h - GLYPH_H * ui.scale) / 2U);
	} else if (ui.percent >= 0) {
		/* A 2-pixel frame, then the done part with a 2-pixel gap inside it. */
		band_fill(x0, x1, 0, 2);
		band_fill(x0, x1, ui.bar_h - 2U, ui.bar_h);
		band_fill(x0, x0 + 2U, 0, ui.bar_h);
		band_fill(x1 - 2U, x1, 0, ui.bar_h);
		band_fill(x0 + 4U, x0 + 4U + (uint16_t)(inner * ui.percent / 100), 4,
			  ui.bar_h - 4U);
	}
	band_flush(ui.bar_y, ui.bar_h);

	if (ui.percent >= 0 && ui.percent <= 100) {
		char text[5];
		int n = 0;

		if (ui.percent >= 100) {
			text[n++] = '1';
		}
		if (ui.percent >= 10) {
			text[n++] = (char)('0' + (ui.percent / 10) % 10);
		}
		text[n++] = (char)('0' + ui.percent % 10);
		text[n++] = '%';
		text[n] = '\0';
		band_text(text, 2U * ui.scale, 0);
	}
	band_flush(ui.percent_y, GLYPH_H * 2U * ui.scale);
}

static void backlight_on(void)
{
#if DT_NODE_HAS_PROP(USER_NODE, backlight_gpios) && \
	defined(CONFIG_TOHANDS_MCUBOOT_INSTALL_PROGRESS_BACKLIGHT)
	const struct gpio_dt_spec backlight = GPIO_DT_SPEC_GET(USER_NODE, backlight_gpios);

	if (gpio_is_ready_dt(&backlight)) {
		(void)gpio_pin_configure_dt(&backlight, GPIO_OUTPUT_ACTIVE);
	}
#endif
}

static bool screen_start(void)
{
	struct display_capabilities caps;
	int rc;

	ui.dev = DEVICE_DT_GET(DISPLAY_NODE);
	rc = device_init(ui.dev);
	if ((rc != 0 && rc != -EALREADY) || !device_is_ready(ui.dev)) {
		return false;
	}

	display_get_capabilities(ui.dev, &caps);
	if ((caps.current_pixel_format != PIXEL_FORMAT_MONO10 &&
	     caps.current_pixel_format != PIXEL_FORMAT_MONO01) ||
	    (caps.screen_info & SCREEN_INFO_MONO_VTILED) != 0U ||
	    caps.x_resolution != SCREEN_W || caps.y_resolution != SCREEN_H) {
		return false;
	}
	ui.inverted = caps.current_pixel_format == PIXEL_FORMAT_MONO01;
	ui.msb_first = (caps.screen_info & SCREEN_INFO_MONO_MSB_FIRST) != 0U;

	/* Scale 2 for text 14 rows high on a screen of 128 rows or more, else 1. */
	ui.scale = (SCREEN_H >= 128 && SCREEN_W >= 320) ? 2U : 1U;
	ui.title_y = SCREEN_H * 6U / 100U;
	ui.bar_y = SCREEN_H * 25U / 100U;
	ui.bar_h = MAX(SCREEN_H * 16U / 100U, 10U);
	ui.percent_y = SCREEN_H * 47U / 100U;
	ui.warning_y = SCREEN_H * 78U / 100U;

	/* Clear the screen (the driver's init may already have), then the fixed text. */
	for (uint16_t y = 0; y < SCREEN_H; y += BAND_ROWS) {
		band_flush(y, MIN(BAND_ROWS, SCREEN_H - y));
	}
	band_text(warning_text, ui.scale, 0);
	band_flush(ui.warning_y, GLYPH_H * ui.scale);
	(void)display_blanking_off(ui.dev);
	backlight_on();
	return !ui.failed;
}

bool tohands_mcuboot_install_progress_started(void)
{
	return ui.started;
}

/* Shows the phase and the percent (or PERCENT_NONE, PERCENT_DONE); redraws only what changed. */
static void show(enum phase phase, int percent)
{
	if (ui.failed) {
		return;
	}
	if (!ui.started) {
		ui.started = true;
		ui.percent = PERCENT_NONE;
		if (!screen_start()) {
			ui.failed = true;
			BOOT_LOG_ERR("progress: no display");
			return;
		}
	}
	if (phase != ui.phase) {
		ui.phase = phase;
		draw_title();
		BOOT_LOG_INF("progress: %s", phase_text[phase]);
	}
	if (percent != ui.percent) {
		/* The log gets every 10 % and the end, the screen every 1 %. */
		if (percent == PERCENT_DONE ||
		    (percent >= 0 && (ui.percent < 0 || percent / 10 != ui.percent / 10))) {
			if (percent == PERCENT_DONE) {
				BOOT_LOG_INF("progress: end text");
			} else {
				BOOT_LOG_INF("progress: %d%%", percent);
			}
		}
		ui.percent = percent;
		draw_progress();
		if (ui.failed) {
			BOOT_LOG_ERR("progress: display write failed");
		}
	}
}

/*
 * Swap-move does N move steps, then 2N swap steps (total = 3N). On the Calci
 * V6 Lite a move step (internal flash only) takes about 18 ms and a swap step
 * (one side on the NOR) about 33 ms (board log, 2026-11-21: 34 s for the
 * move steps, 122 s for the swap steps of a 7.6 MB image). Weights 4 and 7
 * make the percent follow the time. 32 bits are enough: N <= 3072 here.
 */
#define MOVE_STEP_WEIGHT 4U
#define SWAP_STEP_WEIGHT 7U

static int swap_percent(uint32_t done, uint32_t total)
{
	const uint32_t n = total / 3U;
	const uint32_t moved = MIN(done, n);
	const uint32_t swapped = done - moved;
	const uint32_t all = n * MOVE_STEP_WEIGHT + 2U * n * SWAP_STEP_WEIGHT;

	if (all == 0U) {
		return 0;
	}
	return (int)((moved * MOVE_STEP_WEIGHT + swapped * SWAP_STEP_WEIGHT) * 100U / all);
}

void boot_swap_pending_hook(int img_index, int swap_type)
{
	ARG_UNUSED(img_index);
	ARG_UNUSED(swap_type);

	show(PHASE_CHECK, PERCENT_NONE);
}

void boot_swap_progress_hook(int img_index, int swap_type, uint32_t done, uint32_t total)
{
	const enum phase phase =
		(swap_type == BOOT_SWAP_TYPE_REVERT) ? PHASE_RESTORE : PHASE_INSTALL;

	ARG_UNUSED(img_index);

	if (total == 0U) {
		return;
	}
	if (done >= total) {
		/* 100 % once, then the end text until the application draws. */
		show(phase, 100);
		show(phase, PERCENT_DONE);
		return;
	}
	show(phase, swap_percent(done, total));
}

void boot_scramble_progress_hook(const struct flash_area *fa, uint32_t done, uint32_t total)
{
	ARG_UNUSED(fa);

	if (total == 0U) {
		return;
	}
	show(PHASE_ERASE, done >= total ? 100 : (int)((uint64_t)done * 100U / total));
}
