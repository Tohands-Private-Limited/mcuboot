/*
 * The install progress (install_progress.c) owns the display once it starts
 * to draw. Another user of the display in MCUboot asks it first and then
 * draws nothing, so the progress screen's last text stays until the
 * application draws.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef TOHANDS_MCUBOOT_BOOT_DISPLAY_H_
#define TOHANDS_MCUBOOT_BOOT_DISPLAY_H_

#include <stdbool.h>

#if defined(CONFIG_TOHANDS_MCUBOOT_INSTALL_PROGRESS)
/* True once the install progress started to draw (or found no display). */
bool tohands_mcuboot_install_progress_started(void);
#else
static inline bool tohands_mcuboot_install_progress_started(void)
{
	return false;
}
#endif

#endif /* TOHANDS_MCUBOOT_BOOT_DISPLAY_H_ */
