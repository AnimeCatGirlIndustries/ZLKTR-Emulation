/*
 * Host tests of the temperature sensor core (emulator/machine/tempmon.c): the measurement
 * sequence of each client. docs/components/emulator/reference/fuses-and-power-domains.md,
 * section 4.4.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tempmon.h"
#include "check.h"

#define SET 4
#define CLR 8

static uint32_t result(Tempmon *t)
{
    return (tempmon_read(t, TEMPMON_SENSE0) & TEMPMON_SENSE0_TEMP_CNT) >> TEMPMON_SENSE0_TEMP_CNT_SHIFT;
}

static void power_on(Tempmon *t, uint16_t die_count)
{
    memset(t, 0, sizeof(*t));
    t->die_count = die_count;
    tempmon_reset(t);
}

static void reset_values(void)
{
    Tempmon t;

    power_on(&t, 1464);
    CHECK(tempmon_read(&t, TEMPMON_SENSE0) == 0x00000001);
    CHECK(tempmon_read(&t, TEMPMON_SENSE1) == 0x00000001);
}

/* U-Boot: power up, period 327, start once, then five readings each acknowledged. */
static void five_readings_from_one_start(void)
{
    Tempmon t;

    power_on(&t, 1464);
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_POWER_DOWN);
    tempmon_write(&t, TEMPMON_SENSE1, 327);
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_MEASURE_TEMP);
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_FINISHED);
    tempmon_write(&t, TEMPMON_SENSE0 + SET, TEMPMON_SENSE0_MEASURE_TEMP);
    for (int i = 0; i < 5; i++) {
        CHECK(tempmon_read(&t, TEMPMON_SENSE0) & TEMPMON_SENSE0_FINISHED);
        CHECK(result(&t) == 1464);
        tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_FINISHED);
    }
    CHECK(t.count[TEMPMON_COUNT_MEASURED] == 5);
    tempmon_write(&t, TEMPMON_SENSE0 + SET, TEMPMON_SENSE0_POWER_DOWN);
    /* powered down: acknowledged, and no new result appears */
    CHECK(!(tempmon_read(&t, TEMPMON_SENSE0) & TEMPMON_SENSE0_FINISHED));
    CHECK(t.count[TEMPMON_COUNT_MEASURED] == 5);
}

/* A repeating measurement follows the die with no acknowledgement, as the kernel's driver
 * reads it. */
static void a_repeating_measurement_follows_the_die(void)
{
    Tempmon t;

    power_on(&t, 1464);
    tempmon_write(&t, TEMPMON_SENSE1 + SET, 3277);
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_POWER_DOWN);
    tempmon_write(&t, TEMPMON_SENSE0 + SET, TEMPMON_SENSE0_MEASURE_TEMP);
    CHECK(result(&t) == 1464 && result(&t) == 1464);
    CHECK(t.count[TEMPMON_COUNT_MEASURED] == 1);
    t.die_count = 1437;
    CHECK(result(&t) == 1437);
    CHECK(tempmon_read(&t, TEMPMON_SENSE0) & TEMPMON_SENSE0_FINISHED);
    CHECK(t.count[TEMPMON_COUNT_MEASURED] == 2);
}

/* Mainline: one read after the start; a single measurement does not repeat. */
static void one_reading_after_a_start(void)
{
    Tempmon t;

    power_on(&t, 1392);
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_POWER_DOWN | TEMPMON_SENSE0_MEASURE_TEMP);
    tempmon_write(&t, TEMPMON_SENSE1 + CLR, 0xffff);
    tempmon_write(&t, TEMPMON_SENSE0 + SET, TEMPMON_SENSE0_MEASURE_TEMP);
    CHECK(tempmon_read(&t, TEMPMON_SENSE0) & TEMPMON_SENSE0_FINISHED);
    CHECK(result(&t) == 1392);
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_FINISHED);
    CHECK(!(tempmon_read(&t, TEMPMON_SENSE0) & TEMPMON_SENSE0_FINISHED));
    /* the die warms: the next start reports it */
    t.die_count = 1380;
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_MEASURE_TEMP);
    tempmon_write(&t, TEMPMON_SENSE0 + SET, TEMPMON_SENSE0_MEASURE_TEMP);
    CHECK(result(&t) == 1380);
}

static void what_the_guest_cannot_set(void)
{
    Tempmon t;

    power_on(&t, 1464);
    /* the result and FINISHED are the sensor's */
    tempmon_write(&t, TEMPMON_SENSE0, 0x000fff04 | TEMPMON_SENSE0_POWER_DOWN);
    CHECK(tempmon_read(&t, TEMPMON_SENSE0) == TEMPMON_SENSE0_POWER_DOWN);
    /* a start while powered down measures nothing */
    tempmon_write(&t, TEMPMON_SENSE0 + SET, TEMPMON_SENSE0_MEASURE_TEMP);
    CHECK(!(tempmon_read(&t, TEMPMON_SENSE0) & TEMPMON_SENSE0_FINISHED));
    CHECK(t.count[TEMPMON_COUNT_MEASURE_POWERED_DOWN] == 1 && t.count[TEMPMON_COUNT_MEASURED] == 0);
    tempmon_write(&t, 0x20, 1);
    tempmon_write(&t, TEMPMON_SENSE0 + 2, 1);
    CHECK(tempmon_read(&t, TEMPMON_SENSE0 + SET) == 0);
    CHECK(t.count[TEMPMON_COUNT_NO_REGISTER] == 3);
}

/* The alarm count is kept, through clear then set as the clients write it, and a result at
 * or below it is counted. */
static void alarm(void)
{
    Tempmon t;

    power_on(&t, 1464);
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_ALARM | TEMPMON_SENSE0_POWER_DOWN);
    tempmon_write(&t, TEMPMON_SENSE0 + SET, 1353u << TEMPMON_SENSE0_ALARM_SHIFT);
    tempmon_write(&t, TEMPMON_SENSE0 + SET, TEMPMON_SENSE0_MEASURE_TEMP);
    CHECK((tempmon_read(&t, TEMPMON_SENSE0) >> TEMPMON_SENSE0_ALARM_SHIFT) == 1353);
    CHECK(t.count[TEMPMON_COUNT_ALARM] == 0);
    t.die_count = 1350;
    tempmon_write(&t, TEMPMON_SENSE0 + CLR, TEMPMON_SENSE0_MEASURE_TEMP);
    tempmon_write(&t, TEMPMON_SENSE0 + SET, TEMPMON_SENSE0_MEASURE_TEMP);
    CHECK(t.count[TEMPMON_COUNT_ALARM] == 1);
}

int main(void)
{
    RUN(reset_values);
    RUN(five_readings_from_one_start);
    RUN(a_repeating_measurement_follows_the_die);
    RUN(one_reading_after_a_start);
    RUN(what_the_guest_cannot_set);
    RUN(alarm);
    return check_report("tempmon");
}
