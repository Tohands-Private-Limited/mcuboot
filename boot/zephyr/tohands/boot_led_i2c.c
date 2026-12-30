/*
 * Bit-banged I2C writes to the TCA8418 for MCUboot's boot LED; see
 * boot_led_i2c.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>

#include "boot_led_i2c.h"

#define HALF BOOT_LED_I2C_HALF_PERIOD_US

static void line_set(const struct boot_led_i2c *bus, enum boot_led_i2c_line line, int level)
{
	bus->set(bus->ctx, line, level);
}

static int line_get(const struct boot_led_i2c *bus, enum boot_led_i2c_line line)
{
	return bus->get(bus->ctx, line);
}

static void wait_us(const struct boot_led_i2c *bus, uint32_t us)
{
	bus->delay_us(bus->ctx, us);
}

/* Releases SCL, waits for it to rise (or for a stretching target), then holds it a half period. */
static int scl_high(const struct boot_led_i2c *bus)
{
	line_set(bus, BOOT_LED_I2C_SCL, 1);
	for (uint32_t waited = 0; line_get(bus, BOOT_LED_I2C_SCL) != 1; waited++) {
		if (waited >= BOOT_LED_I2C_SCL_TIMEOUT_US) {
			return -ETIMEDOUT;
		}
		wait_us(bus, 1);
	}
	wait_us(bus, HALF);
	return 0;
}

/* One SCL clock with SDA driven low (0) or released (1); returns SDA as sampled at its end. */
static int clock_bit(const struct boot_led_i2c *bus, int out)
{
	int in;

	line_set(bus, BOOT_LED_I2C_SDA, out);
	wait_us(bus, HALF);
	if (scl_high(bus) < 0) {
		return -ETIMEDOUT;
	}
	in = line_get(bus, BOOT_LED_I2C_SDA);
	line_set(bus, BOOT_LED_I2C_SCL, 0);
	return in;
}

static int start(const struct boot_led_i2c *bus)
{
	line_set(bus, BOOT_LED_I2C_SDA, 1);
	wait_us(bus, HALF);
	if (scl_high(bus) < 0) {
		return -ETIMEDOUT;
	}
	line_set(bus, BOOT_LED_I2C_SDA, 0);
	wait_us(bus, HALF);
	line_set(bus, BOOT_LED_I2C_SCL, 0);
	return 0;
}

static int stop(const struct boot_led_i2c *bus)
{
	int ret;

	line_set(bus, BOOT_LED_I2C_SDA, 0);
	wait_us(bus, HALF);
	ret = scl_high(bus);
	line_set(bus, BOOT_LED_I2C_SDA, 1);
	wait_us(bus, HALF);
	return ret;
}

/* 0 on an ACK, -EIO on a NACK. */
static int write_byte(const struct boot_led_i2c *bus, uint8_t byte)
{
	int ack;

	for (int bit = 7; bit >= 0; bit--) {
		if (clock_bit(bus, (byte >> bit) & 1) < 0) {
			return -ETIMEDOUT;
		}
	}
	ack = clock_bit(bus, 1);
	if (ack < 0) {
		return ack;
	}
	return ack == 0 ? 0 : -EIO;
}

int boot_led_i2c_recover(const struct boot_led_i2c *bus)
{
	int clocks = 0;

	line_set(bus, BOOT_LED_I2C_SDA, 1);
	line_set(bus, BOOT_LED_I2C_SCL, 1);
	wait_us(bus, HALF);
	/* The bus is idle: no clock, no STOP. */
	if (line_get(bus, BOOT_LED_I2C_SDA) == 1) {
		return 0;
	}
	/* Each clock lets the target shift out one more bit, until it releases SDA. */
	line_set(bus, BOOT_LED_I2C_SCL, 0);
	while (clocks < 9 && line_get(bus, BOOT_LED_I2C_SDA) != 1) {
		if (clock_bit(bus, 1) < 0) {
			return -ETIMEDOUT;
		}
		clocks++;
	}
	if (line_get(bus, BOOT_LED_I2C_SDA) != 1) {
		return -EBUSY;
	}
	/* SCL is low: a STOP ends whatever transfer the target thought it was in. */
	return stop(bus);
}

int boot_led_i2c_write_reg(const struct boot_led_i2c *bus, uint8_t addr, uint8_t reg,
			   uint8_t value)
{
	int ret = start(bus);

	if (ret == 0) {
		ret = write_byte(bus, (uint8_t)(addr << 1));
	}
	if (ret == 0) {
		ret = write_byte(bus, reg);
	}
	if (ret == 0) {
		ret = write_byte(bus, value);
	}
	const int stop_ret = stop(bus);

	return ret != 0 ? ret : stop_ret;
}

int boot_led_tca8418_set_outputs(const struct boot_led_i2c *bus, uint8_t addr, uint32_t mask,
				 uint32_t high)
{
	for (uint8_t bank = 0; bank < TCA8418_GPIO_BANKS; bank++) {
		const uint8_t bits = (uint8_t)(mask >> (8U * bank));
		const uint8_t regs[][2] = {
			{TCA8418_REG_GPIO_DAT_OUT1 + bank, (uint8_t)(high >> (8U * bank)) & bits},
			{TCA8418_REG_GPIO_DIR1 + bank, bits},
			/* A set PULL bit turns the pull-up off. */
			{TCA8418_REG_GPIO_PULL1 + bank, bits},
		};

		if (bits == 0U) {
			continue;
		}
		for (unsigned int i = 0; i < sizeof(regs) / sizeof(regs[0]); i++) {
			const int ret = boot_led_i2c_write_reg(bus, addr, regs[i][0], regs[i][1]);

			if (ret != 0) {
				return ret;
			}
		}
	}
	return 0;
}
