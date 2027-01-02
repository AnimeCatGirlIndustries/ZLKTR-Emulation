/*
 * The i.MX6Q's pad controller (IOMUXC): its general-purpose registers GPR0 to GPR13, a mux
 * register for each of 197 pads (SW_MUX_CTL_PAD_*), 276 pad control registers, single and
 * grouped (SW_PAD_CTL_PAD_*, SW_PAD_CTL_GRP_*), and 103 select-input registers
 * (*_SELECT_INPUT): 590 registers in a 16 KiB window.
 *
 * Each register is storage, as written, with the part's reset value at a power-on reset, and
 * a count of the writes to it. Any other reset of the SoC leaves the registers as they were:
 * on the unit (2027-01-01) the audio pads' mux registers read the function the kernel before
 * had given them, after a restart through the watchdog. That the pad control, select-input
 * and general-purpose registers are kept with them is assumed. The window's other offsets are
 * no register: they read 0, take nothing, and are counted. No effect of a register reaches a
 * modelled device: a mux mode routes nothing and a pull drives no line (the board's pull-ups on the
 * I2C lines are pullup.c's).
 *
 * Source: i.MX 6Dual/6Quad Applications Processor Reference Manual, rev. 2, chapter 36,
 * table "IOMUXC memory map": each register's offset,
 * name and reset value. 565 of the 590 reset values agree with the register's own bit
 * diagram in 36.4; the other 25 diagrams (the GPRs with named fields) were not read by
 * machine. The 197 mux and 197 pad offsets of the pads Linux names are where its
 * imx6q-pinfunc.h has them.
 *
 * Not modelled: the reserved bits, which the part reads as 0 and the model keeps as written
 * (no client sets one); the GPRs' fields' own effects (GPR2's LVDS modes are read back by a
 * kernel, nothing more).
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_IOMUXC_H
#define HW_ARM_XDJ_XZ_IOMUXC_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

#define IOMUXC_WINDOW 0x4000
#define IOMUXC_REGISTERS 590

typedef enum {
    IOMUXC_COUNT_NO_REGISTER,   /* an access to an offset that is no register */
    IOMUXC_COUNT_WRITES,        /* writes to the registers, all together */
    IOMUXC_COUNT_KINDS,
} IomuxcCount;

extern const char *const iomuxc_count_name[IOMUXC_COUNT_KINDS];

typedef struct {
    uint16_t offset;
    uint32_t reset;
    const char *name;           /* the manual's, without "IOMUXC_" */
} IomuxcRegister;

extern const IomuxcRegister iomuxc_registers[IOMUXC_REGISTERS];

typedef struct {
    uint32_t value[IOMUXC_REGISTERS];
    uint32_t writes[IOMUXC_REGISTERS];
    uint32_t count[IOMUXC_COUNT_KINDS];
    int16_t index[IOMUXC_WINDOW / 4];   /* a word's register, or -1 */
} Iomuxc;

/* At power-on: every register its reset value, every count zero. */
void iomuxc_init(Iomuxc *m);
/* A reset of the SoC: at a power-on reset every register its reset value, at any other as
 * written; the counts kept. */
void iomuxc_reset(Iomuxc *m, bool power_on);
/* The register at `offset` (a multiple of 4 in the window), or -1. */
int iomuxc_find(const Iomuxc *m, uint32_t offset);
/* False for an offset that is no register: then *value is 0. */
bool iomuxc_read(Iomuxc *m, uint32_t offset, uint32_t *value);
bool iomuxc_write(Iomuxc *m, uint32_t offset, uint32_t value);

#endif
