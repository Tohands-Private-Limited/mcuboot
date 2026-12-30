/*
 * Bit-banged I2C writes to the TCA8418 keypad controller, for MCUboot's boot
 * LED (boot_led.c). MCUboot on the ESP32 is built without threads, which
 * Zephyr's ESP32 I2C driver and the board's TCA8418 driver need, so the
 * bus is driven through its two lines here. No Zephyr header: the bus lines
 * and the delay come from the caller, so tests/boot_led_i2c runs this code
 * on the host against a model of the chip.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef TOHANDS_MCUBOOT_BOOT_LED_I2C_H_
#define TOHANDS_MCUBOOT_BOOT_LED_I2C_H_

#include <stdint.h>

/* Half an SCL period: 100 kHz at most, standard mode. */
#define BOOT_LED_I2C_HALF_PERIOD_US 5U
/* How long a released SCL may stay low (a target stretching it) before the transfer stops. */
#define BOOT_LED_I2C_SCL_TIMEOUT_US 1000U

/* TCA8418 GPIO registers of bank 1 (ROW0 to ROW7); banks 2 and 3 follow (datasheet Table 9). */
#define TCA8418_REG_GPIO_DAT_OUT1 0x17U
#define TCA8418_REG_GPIO_DIR1     0x23U
#define TCA8418_REG_GPIO_PULL1    0x2CU
#define TCA8418_GPIO_BANKS        3U

enum boot_led_i2c_line {
	BOOT_LED_I2C_SDA,
	BOOT_LED_I2C_SCL,
};

struct boot_led_i2c {
	/* Drives the line low (0) or releases it (1); the lines are open drain. */
	void (*set)(void *ctx, enum boot_led_i2c_line line, int level);
	/* The level on the line. */
	int (*get)(void *ctx, enum boot_led_i2c_line line);
	void (*delay_us)(void *ctx, uint32_t us);
	void *ctx;
};

/*
 * Frees SDA when a target holds it low (a transfer cut by a reset of the SoC
 * alone): up to 9 SCL clocks, then a STOP. 0, or -EBUSY when SDA stays low.
 */
int boot_led_i2c_recover(const struct boot_led_i2c *bus);

/* One register write: START, address, register, value, STOP. 0, -EIO on a NACK, -ETIMEDOUT. */
int boot_led_i2c_write_reg(const struct boot_led_i2c *bus, uint8_t addr, uint8_t reg,
			   uint8_t value);

/*
 * Makes the TCA8418 pins in mask (bit 0 to 7 = ROW0 to ROW7, bit 8 to 17 =
 * COL0 to COL9) push-pull outputs at the levels in high, as the board's
 * TCA8418 driver does for gpio-outputs-low: per bank the data first, then
 * the direction (so a pin never drives the other level), then the pull-up
 * off. Whole-register writes, no reads: the other pins of a bank get the
 * chip's reset value 0 (input with pull-up, which a key matrix pin keeps,
 * since KP_GPIO decides for those). Stops at the first error and returns it.
 */
int boot_led_tca8418_set_outputs(const struct boot_led_i2c *bus, uint8_t addr, uint32_t mask,
				 uint32_t high);

#endif /* TOHANDS_MCUBOOT_BOOT_LED_I2C_H_ */
