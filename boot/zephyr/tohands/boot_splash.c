/*
 * MCUboot's boot picture: at every boot MCUboot plays the boot animation
 * (boot_splash_anim.h, "icon unfold") on the display, ends on the finished
 * logo, and starts the application with the logo on the screen and the
 * backlight on.
 *
 * - PRE_KERNEL_2: the panel's driver may pulse its reset (the ST7586S
 *   driver's CONFIG_TOHANDS_ST7586S_EARLY_RESET, at priority 1); then the
 *   backlight turns on here and the animation's clock starts (frame 0). The
 *   panel stays blank (display off) until its init.
 * - MCUboot checks the images while the panel's 120 ms reset time runs.
 * - At MCUboot's status hook for a found image (MCUBOOT_ACTION_HOOKS), the
 *   last point before the jump: the panel's init (zephyr,deferred-init in
 *   MCUboot's devicetree; OTP read and sleep out, 80 ms, and the RAM clear),
 *   then the frames, one every CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_FRAME_MS.
 *   Frames 0 to 3 are blank, so MCUboot's work and the panel's start take
 *   their place; when the panel's start makes a frame late, the later frames
 *   move by the same time, so the animation keeps its steps and its rate.
 *   Each frame sends only the area that changed, on whole 3-pixel groups.
 *
 * The frames are drawn in the pixel format the application uses
 * (CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_MONO01: MONO01, the panel's inverse
 * mode, as the application's display uses it): the screen goes to that
 * format with the display off and a full light frame. After the last frame
 * MCUboot leaves the boot frame marker (CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_MARKER,
 * boot_frame_marker.h; cleared at PRE_KERNEL_2), so an application driver
 * that knows it keeps the frame: no reset, no clear.
 *
 * The bus is write only: a panel that does not answer costs the same time and
 * never stops the boot; a write error stops the animation, leaves no marker,
 * and the boot goes on.
 *
 * When MCUboot showed its install progress in this boot (install_progress.c),
 * the progress screen keeps the display: no animation, and its end text stays
 * until the application draws.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include "boot_display.h"
#include "boot_frame_marker.h"
#include "boot_splash_anim.h"
#include "bootutil/bootutil_log.h"
#include "bootutil/mcuboot_status.h"
#include "mcuboot_config/mcuboot_config.h"

BOOT_LOG_MODULE_DECLARE(mcuboot);

#define DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define USER_NODE    DT_PATH(zephyr_user)

BUILD_ASSERT(DT_PROP(DISPLAY_NODE, zephyr_deferred_init),
	     "boot picture: give the zephyr,display node zephyr,deferred-init in MCUboot's "
	     "devicetree, or the display initializes before MCUboot's image checks");
BUILD_ASSERT(DT_PROP(DISPLAY_NODE, width) == BOOT_SPLASH_W &&
		     DT_PROP(DISPLAY_NODE, height) == BOOT_SPLASH_H,
	     "boot picture: the animation is drawn for a 384 x 128 screen");

/* The last frame played; the finished logo follows. */
#if defined(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_PLAY_FULL)
#define PLAY_LAST (BOOT_SPLASH_FRAMES - 1U)
#elif defined(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_PLAY_ICON)
#define PLAY_LAST (BOOT_SPLASH_ICON_FRAMES - 1U)
#else
#define PLAY_LAST 0U
#endif

/* A RAM byte of the ST7586S holds 3 pixels; without its screen copy a write covers whole bytes. */
#define GROUP      3U
#define BAND_ROWS  16U
#define BAND_PITCH (BOOT_SPLASH_W / 8U)

static uint8_t band[BAND_PITCH * BAND_ROWS];

/* Frame 0: the uptime in ticks at PRE_KERNEL_2. */
static int64_t start_ticks;

#if defined(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_LOG)
#include <esp_rom_sys.h>

/* Times from frame 0, in ticks: the status hook, the panel up, the first and last frame drawn. */
static struct {
	int64_t hook;
	int64_t panel;
	int64_t first;
	int64_t last;
	unsigned int frames;
} times;

#define MARK_TIME(field) (times.field = k_uptime_ticks() - start_ticks)
#define TICKS_MS(t)      ((uint32_t)k_ticks_to_ms_floor64(t))
#else
#define MARK_TIME(field) ((void)0)
#endif

static void backlight_on(void)
{
#if DT_NODE_HAS_PROP(USER_NODE, backlight_gpios) &&                                               \
	defined(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_BACKLIGHT)
	const struct gpio_dt_spec backlight = GPIO_DT_SPEC_GET(USER_NODE, backlight_gpios);

	if (gpio_is_ready_dt(&backlight)) {
		(void)gpio_pin_configure_dt(&backlight, GPIO_OUTPUT_ACTIVE);
	}
#endif
}

/* After the panel's reset (the driver's, PRE_KERNEL_2 1): the screen lights at once, blank. */
static int boot_splash_early(void)
{
	start_ticks = k_uptime_ticks();
#if defined(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_MARKER)
	/* No marker from an earlier boot: it is set again only after this boot's last frame. */
	tohands_boot_frame_marker_write(0U);
#endif
	backlight_on();
	return 0;
}

SYS_INIT(boot_splash_early, PRE_KERNEL_2, 2);

/* Sends the area r of `frame`. */
static int draw_area(const struct device *dev, bool inverted, unsigned int frame,
		     const struct boot_splash_rect *rect)
{
	const struct boot_splash_rect r = *rect;
	uint16_t x0;
	uint16_t x1;
	size_t pitch;

	x0 = ROUND_DOWN(r.x0, GROUP);
	x1 = MIN(ROUND_UP(r.x1, GROUP), BOOT_SPLASH_W);
	pitch = DIV_ROUND_UP(x1 - x0, 8U);
	for (uint16_t y = r.y0; y < r.y1; y += BAND_ROWS) {
		const uint16_t rows = MIN(BAND_ROWS, r.y1 - y);
		const struct display_buffer_descriptor desc = {
			.buf_size = pitch * rows,
			.width = x1 - x0,
			.height = rows,
			.pitch = pitch * 8U,
		};
		int rc;

		boot_splash_render(frame, x0, y, x1 - x0, rows, band, pitch);
		if (inverted) {
			for (size_t i = 0; i < desc.buf_size; i++) {
				band[i] = (uint8_t)~band[i];
			}
		}
		rc = display_write(dev, x0, y, &desc, band);
		if (rc != 0) {
			return rc;
		}
	}
	return 0;
}

/* Sends the area of `frame` that differs from frame `shown`. */
static int draw_step(const struct device *dev, bool inverted, unsigned int shown,
		     unsigned int frame)
{
	struct boot_splash_rect r;

	boot_splash_changed(shown, frame, &r);
	return (r.x1 > r.x0) ? draw_area(dev, inverted, frame, &r) : 0;
}

/*
 * The pixel format the application uses, with the display off while the RAM
 * changes to it: the init's cleared RAM would show dark in MONO01. Returns
 * whether the frames are drawn in MONO01.
 */
static bool use_app_format(const struct device *dev)
{
	static const struct boot_splash_rect screen = {0, 0, BOOT_SPLASH_W, BOOT_SPLASH_H};
	bool mono01 = false;

	if (IS_ENABLED(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_MONO01)) {
		(void)display_blanking_on(dev);
		if (display_set_pixel_format(dev, PIXEL_FORMAT_MONO01) == 0) {
			mono01 = true;
			if (draw_area(dev, true, 0, &screen) != 0) {
				/* Back to the cleared RAM's format, so the screen is not dark. */
				(void)display_set_pixel_format(dev, PIXEL_FORMAT_MONO10);
				mono01 = false;
			}
		}
	}
	(void)display_blanking_off(dev);
	return mono01;
}

/* Waits until `due` (uptime ticks); returns how late it already was (0 when on time). */
static int64_t wait_until(int64_t due)
{
	const int64_t now = k_uptime_ticks();

	if (now < due) {
		k_sleep(K_TICKS(due - now));
		return 0;
	}
	return now - due;
}

/* Frames 1 to PLAY_LAST, then the finished logo; frame 0 is the cleared screen. True when all drew. */
static bool play(const struct device *dev, bool inverted)
{
	const int64_t period = k_ms_to_ticks_ceil64(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_FRAME_MS);
	int64_t late = 0;
	unsigned int shown = 0;

	for (unsigned int f = 1; f <= BOOT_SPLASH_FINAL; f++) {
		struct boot_splash_rect r;

		/* The finished logo comes one frame after the last frame played. */
		if (f > PLAY_LAST && f < BOOT_SPLASH_FINAL) {
			continue;
		}
		boot_splash_changed(shown, f, &r);
		if (r.x1 <= r.x0) {
			/* A blank or held frame: nothing to send, its time passes. */
			continue;
		}
		/* A static logo (PLAY_LAST 0) is drawn as soon as the panel is up. */
		if (PLAY_LAST > 0U) {
			const unsigned int at = (f == BOOT_SPLASH_FINAL) ? PLAY_LAST + 1U : f;

			late += wait_until(start_ticks + (int64_t)at * period + late);
		}
		if (draw_step(dev, inverted, shown, f) != 0) {
			BOOT_LOG_ERR("splash: display write failed");
			return false;
		}
#if defined(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_LOG)
		if (times.frames++ == 0U) {
			MARK_TIME(first);
		}
		MARK_TIME(last);
#endif
		shown = f;
		MCUBOOT_WATCHDOG_FEED();
	}
	return true;
}

static void boot_splash_show(void)
{
	const struct device *dev = DEVICE_DT_GET(DISPLAY_NODE);
	struct display_capabilities caps;
	int rc;

	MARK_TIME(hook);
	if (tohands_mcuboot_install_progress_started()) {
		return;
	}
	rc = device_init(dev);
	if ((rc != 0 && rc != -EALREADY) || !device_is_ready(dev)) {
		BOOT_LOG_ERR("splash: no display");
		return;
	}
	display_get_capabilities(dev, &caps);
	if ((caps.current_pixel_format != PIXEL_FORMAT_MONO10 &&
	     caps.current_pixel_format != PIXEL_FORMAT_MONO01) ||
	    (caps.screen_info & SCREEN_INFO_MONO_VTILED) != 0U ||
	    (caps.screen_info & SCREEN_INFO_MONO_MSB_FIRST) == 0U) {
		BOOT_LOG_ERR("splash: display format");
		return;
	}
	const bool mono01 = use_app_format(dev);
	bool done;

	MARK_TIME(panel);
	done = play(dev, mono01);
#if defined(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_MARKER)
	if (done) {
		tohands_boot_frame_marker_write(tohands_boot_frame_marker(mono01));
	}
#endif
#if defined(CONFIG_TOHANDS_MCUBOOT_BOOT_SPLASH_LOG)
	/* Milliseconds from frame 0 (PRE_KERNEL_2), which is at the given MCUboot uptime. */
	esp_rom_printf("I (splash): frame 0 at %u ms; hook %u, panel up %u, first frame %u, "
		       "last frame %u ms; %u frames drawn, %s%s, jump %u ms\n",
		       TICKS_MS(start_ticks), TICKS_MS(times.hook), TICKS_MS(times.panel),
		       TICKS_MS(times.first), TICKS_MS(times.last), times.frames,
		       mono01 ? "MONO01" : "MONO10", done ? ", marker set" : ", no marker",
		       TICKS_MS(k_uptime_ticks() - start_ticks));
#endif
}

void mcuboot_status_change(mcuboot_status_type_t status)
{
	if (status == MCUBOOT_STATUS_BOOTABLE_IMAGE_FOUND) {
		boot_splash_show();
	}
}
