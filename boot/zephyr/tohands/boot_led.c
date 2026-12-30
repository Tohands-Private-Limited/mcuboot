/*
 * MCUboot's boot LED: at the start of MCUboot the status LED shows the
 * colour set in TOHANDS_MCUBOOT_BOOT_LED_COLOUR_*, and stays so through
 * MCUboot and the jump to the application, until the application's TCA8418
 * driver initializes the pins.
 *
 * The LED channels are the devicetree aliases led-red and led-green: pins of
 * a TCA8418 keypad controller (ti,tca8418) as GPIO outputs, high or low
 * active as their flags say. The chip is on I2C, written by bit-banged I2C
 * on the bus's pins (taken from the bus's pinctrl) through the GPIO API, as
 * MCUboot on the ESP32 has no threads for the I2C and TCA8418 drivers. Only
 * writes, no reset of the chip: three register writes, about 1 ms. When the
 * chip does not answer (a NACK, or SCL held low), the first error stops the
 * writes and the boot goes on; the bus lines are released either way.
 *
 * It runs from SYS_INIT at PRE_KERNEL_2, the first init level after the
 * GPIO driver (PRE_KERNEL_1), before MCUboot's flash and display drivers and
 * before main().
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/dt-bindings/pinctrl/esp-pinctrl-common.h>
#include <zephyr/dt-bindings/pinctrl/esp32s3-gpio-sigmap.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include "boot_led_i2c.h"

#define LED_RED_NODE   DT_ALIAS(led_red)
#define LED_GREEN_NODE DT_ALIAS(led_green)
#define CHIP_NODE      DT_GPIO_CTLR(LED_RED_NODE, gpios)
#define I2C_NODE       DT_BUS(CHIP_NODE)

BUILD_ASSERT(DT_SAME_NODE(CHIP_NODE, DT_GPIO_CTLR(LED_GREEN_NODE, gpios)),
	     "boot LED: led-red and led-green must be pins of the same controller");
BUILD_ASSERT(DT_NODE_HAS_COMPAT(CHIP_NODE, ti_tca8418),
	     "boot LED: the LED pins must be on a ti,tca8418");
BUILD_ASSERT(DT_GPIO_PIN(LED_RED_NODE, gpios) < 18 && DT_GPIO_PIN(LED_GREEN_NODE, gpios) < 18,
	     "boot LED: a TCA8418 pin is 0 to 17");

#define LED_BIT(node)         BIT(DT_GPIO_PIN(node, gpios))
#define LED_ACTIVE_LOW(node)  ((DT_GPIO_FLAGS(node, gpios) & GPIO_ACTIVE_LOW) != 0)
/* The pin level of a channel, on (1) or off (0). */
#define LED_LEVEL(node, on)   (((on) != LED_ACTIVE_LOW(node)) ? LED_BIT(node) : 0U)

#define RED_ON   (IS_ENABLED(CONFIG_TOHANDS_MCUBOOT_BOOT_LED_COLOUR_RED) || \
		  IS_ENABLED(CONFIG_TOHANDS_MCUBOOT_BOOT_LED_COLOUR_AMBER))
#define GREEN_ON (IS_ENABLED(CONFIG_TOHANDS_MCUBOOT_BOOT_LED_COLOUR_GREEN) || \
		  IS_ENABLED(CONFIG_TOHANDS_MCUBOOT_BOOT_LED_COLOUR_AMBER))

static const uint32_t led_mask = LED_BIT(LED_RED_NODE) | LED_BIT(LED_GREEN_NODE);
static const uint32_t led_high = LED_LEVEL(LED_RED_NODE, RED_ON) |
				 LED_LEVEL(LED_GREEN_NODE, GREEN_ON);
static const uint8_t chip_address = DT_REG_ADDR(CHIP_NODE);

/* Every pinmux value of the bus's default pinctrl state; each holds the GPIO and its signals. */
#define I2C_PINMUX_ELEM(node_id, prop, idx) DT_PROP_BY_IDX(node_id, prop, idx),
#define I2C_PINMUX_GROUP(node_id)           DT_FOREACH_PROP_ELEM(node_id, pinmux, I2C_PINMUX_ELEM)
static const uint32_t i2c_pinmux[] = {
	DT_FOREACH_CHILD(DT_PINCTRL_BY_IDX(I2C_NODE, 0, 0), I2C_PINMUX_GROUP)
};

/* GPIO0 to 31 are gpio0's pins, GPIO32 and up gpio1's. */
static const struct device *const gpio_ports[] = {
	DEVICE_DT_GET(DT_NODELABEL(gpio0)),
	DEVICE_DT_GET(DT_NODELABEL(gpio1)),
};

struct bb_line {
	const struct device *port;
	gpio_pin_t pin;
};

/* SDA and SCL, in the order of enum boot_led_i2c_line. */
static struct bb_line lines[2];

/* The GPIO that carries one of the two output signals in the bus's pinctrl. */
static int bb_line_get(uint32_t signal, uint32_t signal_alt, struct bb_line *line)
{
	for (size_t i = 0; i < ARRAY_SIZE(i2c_pinmux); i++) {
		const uint32_t sig = (i2c_pinmux[i] >> ESP32_PIN_SIGO_SHIFT) & ESP32_PIN_SIGO_MASK;
		const uint32_t gpio = (i2c_pinmux[i] >> ESP32_PIN_NUM_SHIFT) & ESP32_PIN_NUM_MASK;

		if (sig == signal || sig == signal_alt) {
			line->port = gpio_ports[gpio / 32U];
			line->pin = gpio % 32U;
			return device_is_ready(line->port) ? 0 : -ENODEV;
		}
	}
	return -ENOENT;
}

static void bb_set(void *ctx, enum boot_led_i2c_line line, int level)
{
	ARG_UNUSED(ctx);
	(void)gpio_pin_set_raw(lines[line].port, lines[line].pin, level);
}

static int bb_get(void *ctx, enum boot_led_i2c_line line)
{
	ARG_UNUSED(ctx);
	return gpio_pin_get_raw(lines[line].port, lines[line].pin);
}

static void bb_delay_us(void *ctx, uint32_t us)
{
	ARG_UNUSED(ctx);
	k_busy_wait(us);
}

static const struct boot_led_i2c bus = {
	.set = bb_set,
	.get = bb_get,
	.delay_us = bb_delay_us,
};

static int boot_led_init(void)
{
	int ret = 0;

	if (bb_line_get(ESP_I2CEXT0_SDA_OUT, ESP_I2CEXT1_SDA_OUT, &lines[BOOT_LED_I2C_SDA]) < 0 ||
	    bb_line_get(ESP_I2CEXT0_SCL_OUT, ESP_I2CEXT1_SCL_OUT, &lines[BOOT_LED_I2C_SCL]) < 0) {
		return 0;
	}
	/* The bus lines: open drain, released, with the pad pull-ups as the bus's pinctrl sets. */
	for (size_t i = 0; i < ARRAY_SIZE(lines); i++) {
		ret = gpio_pin_configure(lines[i].port, lines[i].pin,
					 GPIO_INPUT | GPIO_OUTPUT_HIGH | GPIO_OPEN_DRAIN |
						 GPIO_PULL_UP);
		if (ret < 0) {
			break;
		}
	}
	if (ret == 0) {
		ret = boot_led_i2c_recover(&bus);
	}
	if (ret == 0) {
		(void)boot_led_tca8418_set_outputs(&bus, chip_address, led_mask, led_high);
	}
	for (size_t i = 0; i < ARRAY_SIZE(lines); i++) {
		(void)gpio_pin_configure(lines[i].port, lines[i].pin, GPIO_INPUT | GPIO_PULL_UP);
	}
	/* A boot never waits on the LED, and MCUboot has no log this early. */
	return 0;
}

SYS_INIT(boot_led_init, PRE_KERNEL_2, 0);
