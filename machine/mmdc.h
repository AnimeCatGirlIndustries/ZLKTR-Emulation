/*
 * The i.MX6's DDR memory controller (MMDC), as far as software that sets memory up drives
 * it: the registers as stored words, the request bits that the controller acknowledges, and
 * the bits that start a calibration and clear themselves when it is done.
 *
 * There is no memory behind it to train: QEMU's memory works whatever is written here. A
 * calibration therefore ends inside the write that starts it, with no error, and leaves the
 * delay registers as software last wrote them. Nothing here takes time. What is not a
 * register of the block is refused and counted.
 *
 * Sources: i.MX 6Dual/6Quad Reference Manual rev. 2, chapter 44, and what the unit's boot
 * loader writes and waits for (docs/components/emulator/reference/boot-rom.md).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_MMDC_H
#define HW_ARM_XDJ_XZ_MMDC_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    /* one controller's window; the part has two, for the two halves of the data bus */
    MMDC_REGION = 0x4000,
    /* the logic registers, 0x000 to 0x040, and 0x400 to 0x410 */
    MMDC_MDCTL = 0x000,
    MMDC_MDMISC = 0x018,
    MMDC_MDSCR = 0x01c,
    MMDC_MAPSR = 0x404,
    /* the PHY registers, 0x800 to 0x8c0 */
    MMDC_MPZQHWCTRL = 0x800,
    MMDC_MPWLGCR = 0x808,
    MMDC_MPDGCTRL0 = 0x83c,
    MMDC_MPRDDLHWCTL = 0x860,
    MMDC_MPWRDLHWCTL = 0x864,
    MMDC_MPSWDAR0 = 0x894,
    MMDC_MPMUR0 = 0x8b8,
    MMDC_WORDS = 0x8c4 / 4,
};

/* configuration request and its acknowledgement */
#define MMDC_MDSCR_CON_REQ (1u << 15)
#define MMDC_MDSCR_CON_ACK (1u << 14)
/* software reset of the controller: clears itself */
#define MMDC_MDMISC_RST (1u << 1)
/* forced ZQ calibration: clears itself when done */
#define MMDC_MPZQHWCTRL_ZQ_HW_FOR (1u << 16)
/* write-levelling calibration: the two start bits clear themselves; [11:8] are its errors */
#define MMDC_MPWLGCR_START ((1u << 0) | (1u << 2))
#define MMDC_MPWLGCR_ERRORS (0xfu << 8)
/* read DQS gating calibration: start, FIFO reset and the comparator's reset clear
 * themselves; bit 12 is its error */
#define MMDC_MPDGCTRL0_START ((1u << 28) | (1u << 31) | (1u << 30))
#define MMDC_MPDGCTRL0_ERROR (1u << 12)
/* read and write delay-line calibrations: start bit 4 clears itself; [3:0] are errors */
#define MMDC_MPDLHWCTL_START (1u << 4)
#define MMDC_MPDLHWCTL_ERRORS 0xfu
/* software dummy access: the write (bit 0) and read (bit 1) starts clear themselves; a
 * dummy read leaves "compared equal" for each byte in [5:2] */
#define MMDC_MPSWDAR0_START ((1u << 0) | (1u << 1))
#define MMDC_MPSWDAR0_READ (1u << 1)
#define MMDC_MPSWDAR0_EQUAL (0xfu << 2)
/* forced measurement: clears itself */
#define MMDC_MPMUR0_FRC_MSR (1u << 11)
/* power saving: the requests in bits 21 and 20 are acknowledged in bits 25 and 24 */
#define MMDC_MAPSR_REQUESTS ((1u << 21) | (1u << 20))
#define MMDC_MAPSR_ACK_SHIFT 4

typedef enum MmdcCount {
    /* an offset that is no register of the block */
    MMDC_COUNT_NO_REGISTER,
    /* calibrations started and ended in the same write (not a refusal) */
    MMDC_COUNT_CALIBRATIONS,
    MMDC_COUNT_KINDS,
} MmdcCount;

extern const char *const mmdc_count_name[MMDC_COUNT_KINDS];

typedef struct Mmdc {
    uint32_t reg[MMDC_WORDS];
    uint32_t count[MMDC_COUNT_KINDS];
} Mmdc;

void mmdc_reset(Mmdc *m);
uint32_t mmdc_read(Mmdc *m, uint32_t offset);
void mmdc_write(Mmdc *m, uint32_t offset, uint32_t value);

#endif
