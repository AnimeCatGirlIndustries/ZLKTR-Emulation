/*
 * The deck's touch controller, a TSC2007 (Texas Instruments, data sheet SBAS405) on a
 * four-wire resistive panel, with no QEMU in it: the chip's one command byte, its
 * conversions and its pen line, and the panel as two resistive plates touched at a point.
 *
 * The chip (data sheet, "Digital interface"): a byte written is a command: the function in
 * bits 7 to 4, the power-down mode in bits 3 and 2, the resolution in bit 1. A measuring
 * command converts when it is written; a read gives the result, twelve bits in two bytes
 * with the high bits first and four zeros after, or eight bits in one byte. The pen line is
 * low while the panel is touched and the last command left the line enabled (power-down
 * bit 0 clear).
 *
 * The panel: X and Y are what the chip reads for the point, given by the caller in the
 * chip's own raw values. The two pressure readings come from the plates (the driver's
 * formula for the touch's resistance, run backwards): with the Y plate's high end driven
 * and the X plate's low end grounded, Z1 is the voltage on the X plate at the point and Z2
 * the voltage on the Y plate at the point, the touch's resistance between them.
 *
 * From the unit and its software (xz-linux, xz/docs/kernel/notes/board-values.md): the X
 * plate is 4005 ohms; raw X runs from about 3984 at the left edge to near 0 at the right,
 * raw Y from about 105 at the top to 4070 at the bottom.
 *
 * Assumed, and marked where used: the Y plate's resistance, which no reading of the driver
 * depends on; what X and Y read with nothing touching (the sampled plate floats: here it
 * stays where the last touch left it); the pen line high while the last command left it
 * disabled.
 *
 * Seen with the kernel's driver on the machine: a release that falls between the driver's
 * look at the pen line and its four readings is read as Z1 zero, which the driver takes
 * for no resistance at all and reports once as its greatest pressure, at whatever X and Y
 * read, before the release. Z1 zero with the plates apart is the circuit; whether the
 * unit's chip reads exactly zero there, and so whether a deck shows that report, is to
 * measure. The temperature and auxiliary
 * inputs have no model: they convert to zero and are counted.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_TSC2007_H
#define HW_ARM_XDJ_XZ_TSC2007_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    TSC2007_MAX = 4095,
    /* the command's function, bits 7 to 4 */
    TSC2007_TEMP0 = 0x0,
    TSC2007_AUX = 0x2,
    TSC2007_TEMP1 = 0x4,
    TSC2007_ACTIVATE_X = 0x8,
    TSC2007_ACTIVATE_Y = 0x9,
    TSC2007_ACTIVATE_YX = 0xa,
    TSC2007_SETUP = 0xb,
    TSC2007_MEASURE_X = 0xc,
    TSC2007_MEASURE_Y = 0xd,
    TSC2007_MEASURE_Z1 = 0xe,
    TSC2007_MEASURE_Z2 = 0xf,
    /* the unit's X plate; the Y plate's is assumed */
    TSC2007_X_PLATE_OHMS = 4005,
    TSC2007_Y_PLATE_OHMS = 1000,
};

#define TSC2007_PEN_LINE_OFF (1u << 2)      /* power-down bit 0: the pen line disabled */
#define TSC2007_EIGHT_BITS (1u << 1)

typedef enum {
    TSC2007_COUNT_COMMANDS,         /* command bytes written */
    TSC2007_COUNT_CONVERSIONS,      /* of X, Y, Z1 and Z2 */
    TSC2007_COUNT_UNMODELLED,       /* a conversion of temperature or the auxiliary input */
    TSC2007_COUNT_NO_COMMAND,       /* a function the chip does not have */
    TSC2007_COUNT_KINDS,
} Tsc2007Count;

extern const char *const tsc2007_count_name[TSC2007_COUNT_KINDS];

typedef struct Tsc2007 {
    /* the panel */
    bool touched;
    uint16_t x, y;
    uint32_t ohms;
    /* the chip */
    uint8_t command;
    uint16_t value;
    uint8_t given;                  /* bytes of the value read in this transfer */
    uint32_t count[TSC2007_COUNT_KINDS];
} Tsc2007;

/* Power on: the pen line enabled. The panel stays as it is. */
void tsc2007_reset(Tsc2007 *t);
/* A touch at raw (x, y), each 0 to 4095, with `ohms` between the plates; and its end. */
void tsc2007_touch(Tsc2007 *t, uint16_t x, uint16_t y, uint32_t ohms);
void tsc2007_release(Tsc2007 *t);
/* A byte written to the chip: a command. */
void tsc2007_write(Tsc2007 *t, uint8_t byte);
/* A read transfer begins, and gives its bytes. */
void tsc2007_read_begins(Tsc2007 *t);
uint8_t tsc2007_read(Tsc2007 *t);
/* The pen line's level: false is low, a touch. */
bool tsc2007_pen_line(const Tsc2007 *t);

#endif
