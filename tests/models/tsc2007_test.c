/*
 * Host tests of the touch controller and its panel (machine/tsc2007.c): the kernel driver's
 * four readings of a touch and what it makes of them, the pen line around them, a release,
 * the chip's two resolutions, what has no model.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tsc2007.h"
#include "check.h"

static Tsc2007 t;

static void power_on(void)
{
    memset(&t, 0, sizeof(t));
    tsc2007_reset(&t);
}

/* The kernel driver's transfer: the command written, then two bytes read, the value in the
 * high twelve bits. */
static unsigned transfer(uint8_t command)
{
    unsigned high, low;

    tsc2007_write(&t, command);
    tsc2007_read_begins(&t);
    high = tsc2007_read(&t);
    low = tsc2007_read(&t);
    CHECK((low & 0xf) == 0);
    return (high << 8 | low) >> 4;
}

/* The driver's commands: each measurement with the converter on and the pen line off, then
 * the power-down that gives the line back. */
enum {
    READ_Y = TSC2007_MEASURE_Y << 4 | TSC2007_PEN_LINE_OFF,
    READ_X = TSC2007_MEASURE_X << 4 | TSC2007_PEN_LINE_OFF,
    READ_Z1 = TSC2007_MEASURE_Z1 << 4 | TSC2007_PEN_LINE_OFF,
    READ_Z2 = TSC2007_MEASURE_Z2 << 4 | TSC2007_PEN_LINE_OFF,
    POWER_DOWN = TSC2007_MEASURE_X << 4,
};

/* The driver's arithmetic for the touch's resistance (drivers/input/touchscreen/
 * tsc2007_core.c, tsc2007_calculate_resistance), with the tree's X plate. */
static unsigned drivers_resistance(unsigned x, unsigned z1, unsigned z2)
{
    uint64_t rt;

    if (x == TSC2007_MAX) {
        x = 0;
    }
    if (!x || !z1) {
        return 0;
    }
    rt = z2 - z1;
    rt *= x;
    rt *= TSC2007_X_PLATE_OHMS;
    rt /= z1;
    return (unsigned)((rt + 2047) >> 12);
}

static void at_rest_the_line_is_high_and_the_plates_apart(void)
{
    power_on();
    CHECK(tsc2007_pen_line(&t));
    CHECK(transfer(READ_Z1) == 0 && transfer(READ_Z2) == TSC2007_MAX);
    CHECK(transfer(READ_X) == 0 && transfer(READ_Y) == 0);
    /* which the driver's arithmetic gives no resistance */
    CHECK(drivers_resistance(0, 0, TSC2007_MAX) == 0);
    transfer(POWER_DOWN);
    CHECK(tsc2007_pen_line(&t));
}

/* A touch: the line falls; the driver reads its four values with the line off, finds the
 * point and the resistance given, and powers down, after which the line is low again for
 * as long as the touch lasts. */
static void a_touch_is_read_as_the_driver_reads_it(void)
{
    static const struct { uint16_t x, y; uint32_t ohms; } touches[] = {
        { 2000, 2000, 500 }, { 3984, 105, 300 }, { 100, 4070, 1200 }, { 2990, 3820, 3300 },
        { 1500, 700, 50 }, { 3000, 3000, 2500 },
    };

    for (size_t i = 0; i < sizeof(touches) / sizeof(touches[0]); i++) {
        unsigned x, y, z1, z2, rt, slack;

        power_on();
        tsc2007_touch(&t, touches[i].x, touches[i].y, touches[i].ohms);
        CHECK(!tsc2007_pen_line(&t));
        y = transfer(READ_Y);
        CHECK(tsc2007_pen_line(&t));
        x = transfer(READ_X);
        z1 = transfer(READ_Z1);
        z2 = transfer(READ_Z2);
        CHECK(x == touches[i].x && y == touches[i].y);
        CHECK(z1 > 0 && z2 > z1 && z2 <= TSC2007_MAX);
        /* twelve bits of each reading: the resistance comes back to within what one count
         * of Z1 is worth */
        rt = drivers_resistance(x, z1, z2);
        slack = touches[i].ohms / 20 + 40 + (z1 < 200 ? touches[i].ohms / 4 : 0);
        CHECK(rt + slack >= touches[i].ohms && rt <= touches[i].ohms + slack);
        transfer(POWER_DOWN);
        CHECK(!tsc2007_pen_line(&t));
        CHECK(t.count[TSC2007_COUNT_CONVERSIONS] == 5 && t.count[TSC2007_COUNT_COMMANDS] == 5);
    }
}

/* A harder press is a lower resistance, and a move changes the point and nothing else. */
static void pressure_and_a_move(void)
{
    unsigned light, hard;

    power_on();
    tsc2007_touch(&t, 2000, 2000, 1500);
    light = drivers_resistance(transfer(READ_X), transfer(READ_Z1), transfer(READ_Z2));
    tsc2007_touch(&t, 2000, 2000, 200);
    hard = drivers_resistance(transfer(READ_X), transfer(READ_Z1), transfer(READ_Z2));
    CHECK(hard < light);
    tsc2007_touch(&t, 1800, 2100, 200);
    CHECK(transfer(READ_X) == 1800 && transfer(READ_Y) == 2100);
    transfer(POWER_DOWN);
    CHECK(!tsc2007_pen_line(&t));
}

static void a_release_raises_the_line(void)
{
    power_on();
    tsc2007_touch(&t, 2000, 2000, 500);
    transfer(POWER_DOWN);
    CHECK(!tsc2007_pen_line(&t));
    tsc2007_release(&t);
    CHECK(tsc2007_pen_line(&t));
    CHECK(transfer(READ_Z1) == 0 && transfer(READ_Z2) == TSC2007_MAX);
    /* the point reads where the touch left it */
    CHECK(transfer(READ_X) == 2000 && transfer(READ_Y) == 2000);
    /* a reset of the chip does not lift a finger */
    tsc2007_touch(&t, 2000, 2000, 500);
    tsc2007_reset(&t);
    CHECK(!tsc2007_pen_line(&t));
}

static void the_two_resolutions_and_a_read_with_no_command(void)
{
    power_on();
    tsc2007_touch(&t, 0xabc, 0x123, 500);
    /* twelve bits: AB, C0, then nothing more */
    tsc2007_write(&t, READ_X);
    tsc2007_read_begins(&t);
    CHECK(tsc2007_read(&t) == 0xab && tsc2007_read(&t) == 0xc0 && tsc2007_read(&t) == 0);
    /* eight bits: the high eight in one byte */
    tsc2007_write(&t, READ_X | TSC2007_EIGHT_BITS);
    tsc2007_read_begins(&t);
    CHECK(tsc2007_read(&t) == 0xab && tsc2007_read(&t) == 0);
    /* a second read transfer with no command converts the same again, at the point as it
     * then is */
    tsc2007_write(&t, READ_X);
    tsc2007_read_begins(&t);
    CHECK(tsc2007_read(&t) == 0xab);
    tsc2007_touch(&t, 0x456, 0x123, 500);
    tsc2007_read_begins(&t);
    CHECK(tsc2007_read(&t) == 0x45 && tsc2007_read(&t) == 0x60);
    /* values past twelve bits are held to twelve */
    tsc2007_touch(&t, 5000, 9000, 500);
    CHECK(transfer(READ_X) == TSC2007_MAX && transfer(READ_Y) == TSC2007_MAX);
}

static void what_has_no_model(void)
{
    power_on();
    tsc2007_touch(&t, 2000, 2000, 500);
    CHECK(transfer(TSC2007_TEMP0 << 4) == 0 && transfer(TSC2007_TEMP1 << 4) == 0 && transfer(TSC2007_AUX << 4) == 0);
    CHECK(t.count[TSC2007_COUNT_UNMODELLED] == 3 && t.count[TSC2007_COUNT_CONVERSIONS] == 0);
    /* the functions the chip does not have */
    tsc2007_write(&t, 0x10);
    tsc2007_write(&t, 0x70);
    CHECK(t.count[TSC2007_COUNT_NO_COMMAND] == 2);
    /* the set-up byte and the drivers' switches convert nothing */
    tsc2007_write(&t, TSC2007_SETUP << 4);
    tsc2007_write(&t, TSC2007_ACTIVATE_X << 4);
    CHECK(t.count[TSC2007_COUNT_CONVERSIONS] == 0 && t.count[TSC2007_COUNT_COMMANDS] == 7);
}

int main(void)
{
    RUN(at_rest_the_line_is_high_and_the_plates_apart);
    RUN(a_touch_is_read_as_the_driver_reads_it);
    RUN(pressure_and_a_move);
    RUN(a_release_raises_the_line);
    RUN(the_two_resolutions_and_a_read_with_no_command);
    RUN(what_has_no_model);
    return check_report("tsc2007");
}
