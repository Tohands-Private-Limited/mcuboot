/*
 * The boot frame marker (boot_frame_marker.h) on the ESP32-S3:
 * RTC_CNTL_STORE0_REG. The RTC store registers keep their value through the
 * jump to the application and a CPU or system reset, and a power-on clears
 * them. The ROM's own list (esp_rom/esp32s3/include/esp32s3/rom/rtc.h)
 * gives STORE1 to STORE7 to the slow clock calibration, the boot time, the
 * XTAL frequency and the RTC entry, and lists STORE0 as reserved; nothing in
 * hal_espressif or Zephyr reads or writes STORE0.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/arch/cpu.h>
#include <soc/rtc_cntl_reg.h>

#include "boot_frame_marker.h"

void tohands_boot_frame_marker_write(uint32_t value)
{
	sys_write32(value, RTC_CNTL_STORE0_REG);
}
