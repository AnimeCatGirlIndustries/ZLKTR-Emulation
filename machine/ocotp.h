/*
 * The i.MX6's fuse controller (OCOTP_CTRL): 128 fuse words, a shadow register of each
 * loaded at reset, and the control registers that read, program and reload them.
 *
 * This is the controller alone: registers in, nothing out. It knows nothing of QEMU. State
 * is one structure, nothing is allocated, and a register access is a switch over the
 * register. Every operation ends inside the access that starts it, so BUSY never reads
 * set: all three clients wait for it by counting register reads. What the model does not
 * implement, or the reference manual leaves undefined, is refused and counted: see
 * OcotpCount.
 *
 * Sources: i.MX 6Dual/6Quad Reference Manual rev. 2, chapter 46, and the three clients, as
 * digested in docs/components/emulator/reference/fuses-and-power-domains.md, sections 2
 * and 3.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_OCOTP_H
#define HW_ARM_XDJ_XZ_OCOTP_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    OCOTP_WORDS = 128,
    OCOTP_REGION = 0x4000,
};

/* Register offsets. CTRL and SCS have set, clear and toggle aliases at +4, +8, +12. */
enum {
    OCOTP_CTRL = 0x000,
    OCOTP_TIMING = 0x010,
    OCOTP_DATA = 0x020,
    OCOTP_READ_CTRL = 0x030,
    OCOTP_READ_FUSE_DATA = 0x040,
    OCOTP_SW_STICKY = 0x050,
    OCOTP_SCS = 0x060,
    OCOTP_VERSION = 0x090,
    /* the shadow of fuse word n is at OCOTP_SHADOW + OCOTP_SHADOW_STRIDE * n */
    OCOTP_SHADOW = 0x400,
    OCOTP_SHADOW_STRIDE = 0x10,
};

#define OCOTP_CTRL_ADDR 0x0000007fu
#define OCOTP_CTRL_BUSY (1u << 8)
#define OCOTP_CTRL_ERROR (1u << 9)
#define OCOTP_CTRL_RELOAD_SHADOWS (1u << 10)
#define OCOTP_CTRL_WR_UNLOCK 0xffff0000u
#define OCOTP_CTRL_WR_UNLOCK_KEY 0x3e770000u
#define OCOTP_TIMING_RESET 0x01461299u
#define OCOTP_TIMING_MASK 0x0fffffffu
#define OCOTP_READ_CTRL_READ_FUSE (1u << 0)
#define OCOTP_SW_STICKY_MASK 0x00000006u
#define OCOTP_SCS_LOCK (1u << 31)
#define OCOTP_VERSION_VALUE 0x02000000u
/* what a read of a read-locked word returns */
#define OCOTP_LOCKED_DATA 0xbadabadau

/* Fuse words the model itself gives a meaning to. */
enum {
    OCOTP_WORD_LOCK = 0x00,
};

/* What was refused, or done that a check may want to know of. */
typedef enum OcotpCount {
    /* an offset that is no register of the block */
    OCOTP_COUNT_NO_REGISTER,
    /* a write to a register that is read-only */
    OCOTP_COUNT_READ_ONLY,
    /* a write to OCOTP_DATA without the unlock key in CTRL: nothing is programmed */
    OCOTP_COUNT_WRITE_WITHOUT_UNLOCK,
    /* an access to a locked word: ERROR was set */
    OCOTP_COUNT_LOCKED,
    /* an operation started while ERROR was set: it is done all the same, as the manual
     * only tells software to check first */
    OCOTP_COUNT_WHILE_ERROR,
    /* fuse words programmed (not a refusal) */
    OCOTP_COUNT_PROGRAMMED,
    /* shadow reloads (not a refusal) */
    OCOTP_COUNT_RELOADED,
    OCOTP_COUNT_KINDS,
} OcotpCount;

extern const char *const ocotp_count_name[OCOTP_COUNT_KINDS];

typedef struct Ocotp {
    uint32_t ctrl;
    uint32_t timing;
    uint32_t read_ctrl_data;
    uint32_t sw_sticky;
    uint32_t scs;
    /* the fuses, which only programming changes, and their shadows */
    uint32_t fuse[OCOTP_WORDS];
    uint32_t shadow[OCOTP_WORDS];
    uint32_t count[OCOTP_COUNT_KINDS];
} Ocotp;

/* Power-on reset with these fuses: the shadows are loaded and the registers reset. */
void ocotp_power_on(Ocotp *o, const uint32_t fuse[OCOTP_WORDS]);
/* Any other reset: the fuses stay, the shadows are loaded again, the sticky bits stay. */
void ocotp_reset(Ocotp *o);
uint32_t ocotp_read(Ocotp *o, uint32_t offset);
void ocotp_write(Ocotp *o, uint32_t offset, uint32_t value);

#endif
