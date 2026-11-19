/*
 * The i.MX6's temperature sensor (TEMPMON): two registers in the anatop block that start
 * a measurement and hold its result, a count that falls as the die warms.
 *
 * This is the sensor alone, with no QEMU in it and no time: a measurement ends inside the
 * access that starts it, and a repeating one has a new result at the next read after the
 * last was acknowledged or the die's temperature changed, since the stock boot loader
 * waits by reading, without limit, and the kernel's driver reads without acknowledging. The
 * die's temperature is an input, given as the count the sensor would report. What the
 * model does not implement is refused and counted: see TempmonCount.
 *
 * Sources: i.MX 6Dual/6Quad Reference Manual rev. 2, chapter 62, and the three clients, as
 * digested in docs/components/emulator/reference/fuses-and-power-domains.md, section 4.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_TEMPMON_H
#define HW_ARM_XDJ_XZ_TEMPMON_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

/* Offsets from the first register, TEMPSENSE0 (0x180 in the anatop block). Each of the
 * two has set, clear and toggle aliases at +4, +8, +12. */
enum {
    TEMPMON_SENSE0 = 0x00,
    TEMPMON_SENSE1 = 0x10,
    TEMPMON_REGION = 0x20,
};

#define TEMPMON_SENSE0_POWER_DOWN (1u << 0)
#define TEMPMON_SENSE0_MEASURE_TEMP (1u << 1)
#define TEMPMON_SENSE0_FINISHED (1u << 2)
#define TEMPMON_SENSE0_TEMP_CNT_SHIFT 8
#define TEMPMON_SENSE0_TEMP_CNT (0xfffu << TEMPMON_SENSE0_TEMP_CNT_SHIFT)
#define TEMPMON_SENSE0_ALARM_SHIFT 20
#define TEMPMON_SENSE0_ALARM (0xfffu << TEMPMON_SENSE0_ALARM_SHIFT)
#define TEMPMON_SENSE0_RESET 0x00000001u
#define TEMPMON_SENSE1_MEASURE_FREQ 0x0000ffffu
#define TEMPMON_SENSE1_RESET 0x00000001u

typedef enum TempmonCount {
    /* an offset that is no register of the sensor */
    TEMPMON_COUNT_NO_REGISTER,
    /* a measurement asked for with the sensor powered down: none is made */
    TEMPMON_COUNT_MEASURE_POWERED_DOWN,
    /* a result at or below the alarm count the guest set: the alarm interrupt, which the
     * model does not raise */
    TEMPMON_COUNT_ALARM,
    /* measurements made (not a refusal) */
    TEMPMON_COUNT_MEASURED,
    TEMPMON_COUNT_KINDS,
} TempmonCount;

extern const char *const tempmon_count_name[TEMPMON_COUNT_KINDS];

typedef struct Tempmon {
    uint32_t sense0;
    uint32_t sense1;
    /* what the sensor reports for the die's temperature now: an input */
    uint16_t die_count;
    uint32_t count[TEMPMON_COUNT_KINDS];
} Tempmon;

void tempmon_reset(Tempmon *t);
uint32_t tempmon_read(Tempmon *t, uint32_t offset);
void tempmon_write(Tempmon *t, uint32_t offset, uint32_t value);

#endif
