/*
 * Host test for boot/zephyr/tohands/boot_led_i2c.c, MCUboot's bit-banged I2C writes to
 * the TCA8418 for the boot LED. The bus lines are simulated as open-drain
 * wires with a model of an I2C target on them, which decodes START, STOP,
 * address, data and ACK from the line changes as a real target would (it
 * samples SDA on the rising SCL edge, and SDA may change only while SCL is
 * low). Checked:
 *
 * - the register writes and their order for each colour on the Calci V6
 *   Lite's pins (red ROW6, green ROW7, high active), and for a low-active
 *   LED and a pin in another bank;
 * - every transfer is well formed: START, address 0x34 write, register,
 *   value, STOP, each byte ACKed (an SDA change while SCL is high outside
 *   START and STOP would show as an extra START or STOP);
 * - no chip on the bus (every byte NACKed): the first write stops after the
 *   address byte, nothing else is sent, and the time spent is small;
 * - SCL held low: the transfer gives up after the SCL timeout, once;
 * - a target holding SDA low after a cut transfer: the recovery clocks it
 *   free and ends with a STOP, and an idle bus gets no clock at all;
 * - the bus time of the three writes (the boot time the LED costs).
 *
 *   boot/zephyr/tohands/tests/boot_led_i2c/run.sh
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../boot_led_i2c.h"

static int failures;

#define CHECK(cond, ...)                                                                           \
	do {                                                                                       \
		if (!(cond)) {                                                                     \
			printf("FAIL %s:%d: ", __FILE__, __LINE__);                                \
			printf(__VA_ARGS__);                                                       \
			printf("\n");                                                              \
			failures++;                                                                \
		}                                                                                  \
	} while (0)

#define MAX_WRITES 16

struct reg_write {
	uint8_t reg;
	uint8_t value;
};

/* The bus and its target. */
struct sim {
	/* Controller side: 1 = released. */
	int ctl_sda;
	int ctl_scl;
	/* Target side: 0 = pulls the line low. */
	int tgt_sda;
	bool scl_stuck_low;
	bool present;   /* answers its address */
	uint8_t address;
	/* A target cut in a read: it drives these bits out on SDA, one per SCL clock. */
	int stuck_bits;

	/* Decoder state. */
	int last_sda;
	int last_scl;
	bool in_transfer;
	int bit;          /* bits of the current byte received, 0 to 8 */
	uint8_t shift;
	int byte_index;   /* in this transfer: 0 address, 1 register, 2 value */
	bool addressed;
	bool ack_phase;   /* the 9th clock, the target's ACK */
	uint8_t reg;

	/* Results. */
	struct reg_write writes[MAX_WRITES];
	int n_writes;
	int starts;
	int stops;
	int nacked_bytes;
	int scl_rises;
	uint64_t time_us;
};

static int wire_sda(const struct sim *s)
{
	return s->ctl_sda && s->tgt_sda;
}

static int wire_scl(const struct sim *s)
{
	return s->ctl_scl && !s->scl_stuck_low;
}

/* Called after every line change: the target sees the new levels. */
static void target_update(struct sim *s)
{
	const int sda = wire_sda(s);
	const int scl = wire_scl(s);

	if (scl && s->last_scl && sda != s->last_sda) {
		if (!sda) {
			/* START (or repeated START). */
			s->starts++;
			s->in_transfer = true;
			s->bit = 0;
			s->shift = 0;
			s->byte_index = 0;
			s->addressed = false;
			s->ack_phase = false;
			s->tgt_sda = 1;
		} else {
			/* STOP. */
			s->stops++;
			s->in_transfer = false;
			s->tgt_sda = 1;
		}
	} else if (scl && !s->last_scl) {
		s->scl_rises++;
		if (s->stuck_bits > 0) {
			/* The cut read goes on: one more bit shifted out on this clock. */
		} else if (s->in_transfer && !s->ack_phase) {
			s->shift = (uint8_t)((s->shift << 1) | (sda ? 1U : 0U));
			s->bit++;
		}
	} else if (!scl && s->last_scl) {
		/* Falling SCL: the target changes SDA now. */
		if (s->stuck_bits > 0) {
			s->stuck_bits--;
			s->tgt_sda = s->stuck_bits > 0 ? 0 : 1;
		} else if (s->in_transfer && s->ack_phase) {
			/* End of the ACK clock: release SDA for the next byte. */
			s->ack_phase = false;
			s->tgt_sda = 1;
		} else if (s->in_transfer && s->bit == 8) {
			bool ack = false;

			if (s->byte_index == 0) {
				s->addressed = s->present && s->shift == (uint8_t)(s->address << 1);
				ack = s->addressed;
			} else if (s->addressed) {
				ack = true;
				if (s->byte_index == 1) {
					s->reg = s->shift;
				} else if (s->n_writes < MAX_WRITES) {
					s->writes[s->n_writes].reg = s->reg;
					s->writes[s->n_writes].value = s->shift;
					s->n_writes++;
					/* Auto-increment is off at reset (CFG AI = 0): one value per write. */
				}
			}
			if (!ack) {
				s->nacked_bytes++;
			}
			s->tgt_sda = ack ? 0 : 1;
			s->ack_phase = true;
			s->byte_index++;
			s->bit = 0;
			s->shift = 0;
		}
	}
	s->last_sda = wire_sda(s);
	s->last_scl = wire_scl(s);
}

static void sim_set(void *ctx, enum boot_led_i2c_line line, int level)
{
	struct sim *s = ctx;

	if (line == BOOT_LED_I2C_SDA) {
		s->ctl_sda = level;
	} else {
		s->ctl_scl = level;
	}
	target_update(s);
}

static int sim_get(void *ctx, enum boot_led_i2c_line line)
{
	struct sim *s = ctx;

	return line == BOOT_LED_I2C_SDA ? wire_sda(s) : wire_scl(s);
}

static void sim_delay(void *ctx, uint32_t us)
{
	struct sim *s = ctx;

	s->time_us += us;
}

static void sim_init(struct sim *s, bool present)
{
	memset(s, 0, sizeof(*s));
	s->ctl_sda = 1;
	s->ctl_scl = 1;
	s->tgt_sda = 1;
	s->present = present;
	s->address = 0x34;
	s->last_sda = 1;
	s->last_scl = 1;
}

static struct boot_led_i2c bus_of(struct sim *s)
{
	struct boot_led_i2c bus = {
		.set = sim_set,
		.get = sim_get,
		.delay_us = sim_delay,
		.ctx = s,
	};

	return bus;
}

/* What boot_led.c computes from the devicetree: mask of the two pins and their levels. */
static void led_bits(int red_pin, int green_pin, bool active_low, bool red_on, bool green_on,
		     uint32_t *mask, uint32_t *high)
{
	*mask = (1U << red_pin) | (1U << green_pin);
	*high = ((red_on != active_low) ? (1U << red_pin) : 0U) |
		((green_on != active_low) ? (1U << green_pin) : 0U);
}

static void expect_writes(const struct sim *s, const struct reg_write *want, int n,
			  const char *what)
{
	CHECK(s->n_writes == n, "%s: %d writes, want %d", what, s->n_writes, n);
	for (int i = 0; i < n && i < s->n_writes; i++) {
		CHECK(s->writes[i].reg == want[i].reg && s->writes[i].value == want[i].value,
		      "%s: write %d is 0x%02x=0x%02x, want 0x%02x=0x%02x", what, i,
		      s->writes[i].reg, s->writes[i].value, want[i].reg, want[i].value);
	}
	CHECK(s->starts == n && s->stops == n, "%s: %d STARTs, %d STOPs, want %d each", what,
	      s->starts, s->stops, n);
	CHECK(s->nacked_bytes == 0, "%s: %d bytes NACKed", what, s->nacked_bytes);
	CHECK(wire_sda(s) == 1 && wire_scl(s) == 1, "%s: bus not released at the end", what);
}

static void test_colours(void)
{
	static const struct {
		const char *name;
		bool red;
		bool green;
		uint8_t dat_out;
	} colours[] = {
		{"off", false, false, 0x00},
		{"red", true, false, 0x40},
		{"green", false, true, 0x80},
		{"amber", true, true, 0xc0},
	};

	for (size_t c = 0; c < sizeof(colours) / sizeof(colours[0]); c++) {
		struct sim s;
		struct boot_led_i2c bus;
		uint32_t mask;
		uint32_t high;
		int ret;

		sim_init(&s, true);
		bus = bus_of(&s);
		/* Calci V6 Lite: red ROW6, green ROW7, high active. */
		led_bits(6, 7, false, colours[c].red, colours[c].green, &mask, &high);
		ret = boot_led_i2c_recover(&bus);
		CHECK(ret == 0, "%s: recover on an idle bus gave %d", colours[c].name, ret);
		CHECK(s.scl_rises == 0 && s.starts == 0 && s.stops == 0,
		      "%s: recover on an idle bus touched it", colours[c].name);
		ret = boot_led_tca8418_set_outputs(&bus, 0x34, mask, high);
		CHECK(ret == 0, "%s: set_outputs gave %d", colours[c].name, ret);

		const struct reg_write want[] = {
			{0x17, colours[c].dat_out}, /* GPIO_DAT_OUT1 first: the level */
			{0x23, 0xc0},               /* GPIO_DIR1: ROW6 and ROW7 outputs */
			{0x2c, 0xc0},               /* GPIO_PULL1: their pull-ups off */
		};
		expect_writes(&s, want, 3, colours[c].name);
		printf("%-5s: DAT_OUT1 0x%02x, DIR1 0xc0, PULL1 0xc0; bus time %llu us, %d SCL clocks\n",
		       colours[c].name, colours[c].dat_out, (unsigned long long)s.time_us,
		       s.scl_rises);
		CHECK(s.time_us < 1500, "%s: %llu us on the bus", colours[c].name,
		      (unsigned long long)s.time_us);
	}
}

static void test_active_low_and_banks(void)
{
	struct sim s;
	struct boot_led_i2c bus;
	uint32_t mask;
	uint32_t high;

	/* Low active, green on: red's pin high (off), green's low (on). */
	sim_init(&s, true);
	bus = bus_of(&s);
	led_bits(6, 7, true, false, true, &mask, &high);
	CHECK(boot_led_tca8418_set_outputs(&bus, 0x34, mask, high) == 0, "active low");
	const struct reg_write want_low[] = {{0x17, 0x40}, {0x23, 0xc0}, {0x2c, 0xc0}};
	expect_writes(&s, want_low, 3, "active low");

	/* Red on ROW6, green on COL9 (bank 3, bit 1): one set of writes per bank. */
	sim_init(&s, true);
	bus = bus_of(&s);
	led_bits(6, 17, false, true, true, &mask, &high);
	CHECK(boot_led_tca8418_set_outputs(&bus, 0x34, mask, high) == 0, "two banks");
	const struct reg_write want_banks[] = {
		{0x17, 0x40}, {0x23, 0x40}, {0x2c, 0x40},
		{0x19, 0x02}, {0x25, 0x02}, {0x2e, 0x02},
	};
	expect_writes(&s, want_banks, 6, "two banks");
}

static void test_no_chip(void)
{
	struct sim s;
	struct boot_led_i2c bus;
	uint32_t mask;
	uint32_t high;
	int ret;

	sim_init(&s, false);
	bus = bus_of(&s);
	led_bits(6, 7, false, false, true, &mask, &high);
	ret = boot_led_i2c_recover(&bus);
	CHECK(ret == 0, "no chip: recover gave %d", ret);
	ret = boot_led_tca8418_set_outputs(&bus, 0x34, mask, high);
	CHECK(ret == -EIO, "no chip: set_outputs gave %d, want -EIO", ret);
	CHECK(s.starts == 1 && s.stops == 1, "no chip: %d STARTs, %d STOPs, want 1 each", s.starts,
	      s.stops);
	CHECK(s.nacked_bytes == 1, "no chip: %d bytes sent past the address", s.nacked_bytes);
	CHECK(s.n_writes == 0, "no chip: %d writes", s.n_writes);
	CHECK(wire_sda(&s) == 1 && wire_scl(&s) == 1, "no chip: bus not released");
	printf("no chip: -EIO after the address byte; bus time %llu us\n",
	       (unsigned long long)s.time_us);
	CHECK(s.time_us < 200, "no chip: %llu us", (unsigned long long)s.time_us);
}

static void test_scl_stuck(void)
{
	struct sim s;
	struct boot_led_i2c bus;
	int ret;

	sim_init(&s, true);
	s.scl_stuck_low = true;
	bus = bus_of(&s);
	ret = boot_led_i2c_recover(&bus);
	/* SDA reads high: the idle check passes without a clock. */
	CHECK(ret == 0, "SCL stuck: recover gave %d", ret);
	ret = boot_led_tca8418_set_outputs(&bus, 0x34, 0xc0, 0x80);
	CHECK(ret == -ETIMEDOUT, "SCL stuck: set_outputs gave %d, want -ETIMEDOUT", ret);
	CHECK(s.n_writes == 0, "SCL stuck: %d writes", s.n_writes);
	printf("SCL held low: -ETIMEDOUT; bus time %llu us\n", (unsigned long long)s.time_us);
	/* START's SCL wait, then STOP's: two timeouts at most. */
	CHECK(s.time_us <= 2U * (BOOT_LED_I2C_SCL_TIMEOUT_US + 4U * BOOT_LED_I2C_HALF_PERIOD_US),
	      "SCL stuck: %llu us", (unsigned long long)s.time_us);
}

static void test_sda_stuck(void)
{
	struct sim s;
	struct boot_led_i2c bus;
	int ret;

	/* A target cut 5 bits into a read byte holds SDA low for the next bits. */
	sim_init(&s, true);
	s.stuck_bits = 3;
	s.tgt_sda = 0;
	s.last_sda = 0;
	bus = bus_of(&s);
	ret = boot_led_i2c_recover(&bus);
	const int recovery_clocks = s.scl_rises;

	CHECK(ret == 0, "SDA stuck: recover gave %d", ret);
	CHECK(s.scl_rises >= 1 && s.scl_rises <= 9, "SDA stuck: %d clocks", s.scl_rises);
	CHECK(s.stops == 1, "SDA stuck: %d STOPs, want 1", s.stops);
	CHECK(wire_sda(&s) == 1 && wire_scl(&s) == 1, "SDA stuck: bus not released");
	ret = boot_led_tca8418_set_outputs(&bus, 0x34, 0xc0, 0x80);
	CHECK(ret == 0 && s.n_writes == 3, "SDA stuck: then %d writes (%d)", s.n_writes, ret);
	printf("SDA held low: freed after %d clocks, then the 3 writes\n", recovery_clocks);

	/* SDA held low for good: -EBUSY after 9 clocks, no write tried. */
	sim_init(&s, true);
	s.stuck_bits = 1000;
	s.tgt_sda = 0;
	s.last_sda = 0;
	bus = bus_of(&s);
	ret = boot_led_i2c_recover(&bus);
	CHECK(ret == -EBUSY, "SDA held: recover gave %d, want -EBUSY", ret);
	CHECK(s.scl_rises == 9, "SDA held: %d clocks, want 9", s.scl_rises);
}

int main(void)
{
	test_colours();
	test_active_low_and_banks();
	test_no_chip();
	test_scl_stuck();
	test_sda_stuck();
	if (failures != 0) {
		printf("%d failure(s)\n", failures);
		return 1;
	}
	printf("boot_led_i2c: all checks passed\n");
	return 0;
}
