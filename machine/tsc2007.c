/*
 * The deck's touch controller and its panel: tsc2007.h says what they are.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tsc2007.h"

const char *const tsc2007_count_name[TSC2007_COUNT_KINDS] = {
    [TSC2007_COUNT_COMMANDS] = "commands",
    [TSC2007_COUNT_CONVERSIONS] = "conversions",
    [TSC2007_COUNT_UNMODELLED] = "unmodelled",
    [TSC2007_COUNT_NO_COMMAND] = "no-command",
};

void tsc2007_reset(Tsc2007 *t)
{
    t->command = 0;
    t->value = 0;
    t->given = 0;
}

void tsc2007_touch(Tsc2007 *t, uint16_t x, uint16_t y, uint32_t ohms)
{
    t->touched = true;
    t->x = x > TSC2007_MAX ? TSC2007_MAX : x;
    t->y = y > TSC2007_MAX ? TSC2007_MAX : y;
    t->ohms = ohms;
}

void tsc2007_release(Tsc2007 *t)
{
    t->touched = false;
}

/* The two pressure readings. From the point, the X plate has `low` ohms to its grounded
 * end and the Y plate `high` ohms to its driven end; the touch is between the plates. */
static uint16_t pressure(const Tsc2007 *t, bool second)
{
    uint64_t low = (uint64_t)TSC2007_X_PLATE_OHMS * t->x / 4096;
    uint64_t high = (uint64_t)TSC2007_Y_PLATE_OHMS * (4096 - t->y) / 4096;
    uint64_t all = low + t->ohms + high;
    uint64_t value;

    if (!t->touched || !all) {
        /* the plates apart: the X plate at its grounded end's level, the Y plate at its
         * driven end's */
        return second ? TSC2007_MAX : 0;
    }
    value = 4096 * (second ? low + t->ohms : low) / all;
    return value > TSC2007_MAX ? TSC2007_MAX : (uint16_t)value;
}

static void convert(Tsc2007 *t)
{
    switch (t->command >> 4) {
    case TSC2007_MEASURE_X:
        /* assumed: with nothing touching, the plate the chip samples floats where the
         * last touch left it; before any touch, zero */
        t->value = t->x;
        break;
    case TSC2007_MEASURE_Y:
        t->value = t->y;
        break;
    case TSC2007_MEASURE_Z1:
        t->value = pressure(t, false);
        break;
    case TSC2007_MEASURE_Z2:
        t->value = pressure(t, true);
        break;
    case TSC2007_TEMP0:
    case TSC2007_TEMP1:
    case TSC2007_AUX:
        t->value = 0;
        t->count[TSC2007_COUNT_UNMODELLED]++;
        return;
    case TSC2007_ACTIVATE_X:
    case TSC2007_ACTIVATE_Y:
    case TSC2007_ACTIVATE_YX:
    case TSC2007_SETUP:
        /* drivers switched on, or the set-up byte: nothing is converted */
        return;
    default:
        t->count[TSC2007_COUNT_NO_COMMAND]++;
        return;
    }
    t->count[TSC2007_COUNT_CONVERSIONS]++;
}

void tsc2007_write(Tsc2007 *t, uint8_t byte)
{
    t->command = byte;
    t->given = 0;
    t->count[TSC2007_COUNT_COMMANDS]++;
    convert(t);
}

void tsc2007_read_begins(Tsc2007 *t)
{
    /* a read with no command before it in the transfer converts the last command's again */
    if (t->given) {
        convert(t);
    }
    t->given = 0;
}

uint8_t tsc2007_read(Tsc2007 *t)
{
    uint8_t n = t->given;

    if (t->given < 2) {
        t->given++;
    }
    if (t->command & TSC2007_EIGHT_BITS) {
        return n == 0 ? t->value >> 4 : 0;
    }
    return n == 0 ? t->value >> 4 : n == 1 ? (uint8_t)(t->value << 4) : 0;
}

bool tsc2007_pen_line(const Tsc2007 *t)
{
    /* assumed: high while the last command left the line disabled */
    return !(t->touched && !(t->command & TSC2007_PEN_LINE_OFF));
}
