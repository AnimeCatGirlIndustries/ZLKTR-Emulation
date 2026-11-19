/*
 * The i.MX6's temperature sensor: see tempmon.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tempmon.h"

const char *const tempmon_count_name[TEMPMON_COUNT_KINDS] = {
    [TEMPMON_COUNT_NO_REGISTER] = "no-register",
    [TEMPMON_COUNT_MEASURE_POWERED_DOWN] = "measure-powered-down",
    [TEMPMON_COUNT_ALARM] = "alarm",
    [TEMPMON_COUNT_MEASURED] = "measured",
};

void tempmon_reset(Tempmon *t)
{
    t->sense0 = TEMPMON_SENSE0_RESET;
    t->sense1 = TEMPMON_SENSE1_RESET;
}

/* One measurement: the result and FINISHED. */
static void measure(Tempmon *t)
{
    uint32_t alarm = (t->sense0 & TEMPMON_SENSE0_ALARM) >> TEMPMON_SENSE0_ALARM_SHIFT;

    t->sense0 = (t->sense0 & ~TEMPMON_SENSE0_TEMP_CNT) |
                ((uint32_t)(t->die_count & 0xfff) << TEMPMON_SENSE0_TEMP_CNT_SHIFT) |
                TEMPMON_SENSE0_FINISHED;
    t->count[TEMPMON_COUNT_MEASURED]++;
    /* the count falls as the die warms: at or below the alarm count is too hot */
    if (alarm && t->die_count <= alarm) {
        t->count[TEMPMON_COUNT_ALARM]++;
    }
}

static bool running(const Tempmon *t)
{
    return (t->sense0 & TEMPMON_SENSE0_MEASURE_TEMP) && !(t->sense0 & TEMPMON_SENSE0_POWER_DOWN);
}

uint32_t tempmon_read(Tempmon *t, uint32_t offset)
{
    switch (offset) {
    case TEMPMON_SENSE0:
        /* a repeating measurement has its next result once the last was acknowledged, and
         * follows the die without being acknowledged: the kernel's driver never clears
         * FINISHED and reads the count the sensor last put there */
        if (running(t) && (t->sense1 & TEMPMON_SENSE1_MEASURE_FREQ) &&
            (!(t->sense0 & TEMPMON_SENSE0_FINISHED) ||
             ((t->sense0 & TEMPMON_SENSE0_TEMP_CNT) >> TEMPMON_SENSE0_TEMP_CNT_SHIFT) != (t->die_count & 0xfffu))) {
            measure(t);
        }
        return t->sense0;
    case TEMPMON_SENSE1:
        return t->sense1;
    default:
        t->count[TEMPMON_COUNT_NO_REGISTER]++;
        return 0;
    }
}

void tempmon_write(Tempmon *t, uint32_t offset, uint32_t value)
{
    uint32_t base = offset & ~0xfu;
    unsigned alias = offset & 0xf;
    uint32_t now, next;
    bool was_measuring;

    if (alias & 3 || base > TEMPMON_SENSE1) {
        t->count[TEMPMON_COUNT_NO_REGISTER]++;
        return;
    }
    now = base == TEMPMON_SENSE0 ? t->sense0 : t->sense1;
    next = alias == 0x4 ? now | value : alias == 0x8 ? now & ~value : alias == 0xc ? now ^ value : value;
    if (base == TEMPMON_SENSE1) {
        t->sense1 = next & TEMPMON_SENSE1_MEASURE_FREQ;
        return;
    }
    was_measuring = now & TEMPMON_SENSE0_MEASURE_TEMP;
    /* the result is the sensor's; FINISHED is the sensor's to set and the guest's to clear */
    next = (next & ~TEMPMON_SENSE0_TEMP_CNT) | (now & TEMPMON_SENSE0_TEMP_CNT);
    if (!(now & TEMPMON_SENSE0_FINISHED)) {
        next &= ~TEMPMON_SENSE0_FINISHED;
    }
    next &= TEMPMON_SENSE0_POWER_DOWN | TEMPMON_SENSE0_MEASURE_TEMP | TEMPMON_SENSE0_FINISHED |
            TEMPMON_SENSE0_TEMP_CNT | TEMPMON_SENSE0_ALARM;
    t->sense0 = next;
    if ((next & TEMPMON_SENSE0_MEASURE_TEMP) && !was_measuring) {
        if (next & TEMPMON_SENSE0_POWER_DOWN) {
            t->count[TEMPMON_COUNT_MEASURE_POWERED_DOWN]++;
            return;
        }
        measure(t);
    }
}
