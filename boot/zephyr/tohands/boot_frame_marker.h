/*
 * The boot frame marker: the boot picture (boot_splash.c) leaves it after
 * its last frame, when the panel is initialized and shows the finished
 * logo. An application whose display driver knows the marker takes it at
 * its init and keeps the panel as MCUboot left it (no reset, no clear),
 * with the pixel format the marker gives; the Calci V6 Lite's ST7586S
 * driver does (CONFIG_TOHANDS_ST7586S_KEEP_BOOT_FRAME, with its own copy of
 * this format and place).
 *
 * The marker is a 32-bit word: a magic in the upper 24 bits and the pixel
 * format the frame was drawn in (bit 0: PIXEL_FORMAT_MONO01, the panel's
 * inverse mode). It lives where the jump to the application keeps it and a
 * power-on clears it: on the ESP32-S3, RTC_CNTL_STORE0_REG
 * (boot_frame_marker_esp32s3.c). MCUboot clears it at PRE_KERNEL_2, so a
 * reset never leaves a stale one, and the application clears it when it
 * takes it.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef TOHANDS_MCUBOOT_BOOT_FRAME_MARKER_H_
#define TOHANDS_MCUBOOT_BOOT_FRAME_MARKER_H_

#include <stdbool.h>
#include <stdint.h>

#define TOHANDS_BOOT_FRAME_MAGIC  0x7586B700U
#define TOHANDS_BOOT_FRAME_MONO01 0x01U

/* Writes the marker's word: 0 for none. */
void tohands_boot_frame_marker_write(uint32_t value);

/* The marker for a frame drawn in MONO01 (the inverse mode) or MONO10. */
static inline uint32_t tohands_boot_frame_marker(bool mono01)
{
	return TOHANDS_BOOT_FRAME_MAGIC | (mono01 ? TOHANDS_BOOT_FRAME_MONO01 : 0U);
}

#endif /* TOHANDS_MCUBOOT_BOOT_FRAME_MARKER_H_ */
