/*
 * The i.MX6's general power controller (GPC) with its two power-gating blocks (PGC): the
 * requests that switch the graphics and video supply, the interrupt masks for waking, and
 * the sequence registers.
 *
 * This is the controller alone: registers in, one level out (whether the graphics and
 * video domain has power). It knows nothing of QEMU and has no time: a power request ends
 * inside the write that makes it, so the request bits read clear at the first poll; two of
 * the three clients poll them without limit. What the model does not implement is refused
 * and counted: see GpcCount.
 *
 * Sources: i.MX 6Dual/6Quad Reference Manual rev. 2, chapter 27, and the three clients, as
 * digested in docs/components/emulator/reference/fuses-and-power-domains.md, section 5.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_GPC_H
#define HW_ARM_XDJ_XZ_GPC_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    GPC_REGION = 0x4000,
    GPC_CNTR = 0x000,
    GPC_PGR = 0x004,
    GPC_IMR1 = 0x008,
    GPC_ISR1 = 0x018,
    GPC_MASK_WORDS = 4,
    /* the load-tracking block: 17 words, kept as stored words and no more */
    GPC_DVFSC = 0x180,
    GPC_DVFSC_WORDS = 17,
    /* a power-gating block: CTRL, PUPSCR, PDNSCR, SR */
    GPC_PGC_GPU = 0x260,
    GPC_PGC_CPU = 0x2a0,
    GPC_PGC_CTRL = 0x0,
    GPC_PGC_PUPSCR = 0x4,
    GPC_PGC_PDNSCR = 0x8,
    GPC_PGC_SR = 0xc,
};

#define GPC_CNTR_PDN_REQ (1u << 0)
#define GPC_CNTR_PUP_REQ (1u << 1)
#define GPC_CNTR_ALWAYS_ONE (1u << 20)
#define GPC_CNTR_GPCIRQM (1u << 21)
/* bit 22 is reserved in the manual and a field in newer parts' drivers: kept as written */
#define GPC_CNTR_STORED (GPC_CNTR_GPCIRQM | (1u << 22))
#define GPC_CNTR_RESET GPC_CNTR_ALWAYS_ONE
#define GPC_PGR_MASK (3u << 29)
#define GPC_PGC_CTRL_PCR (1u << 0)
#define GPC_PGC_SCR_MASK 0x00003f3fu
#define GPC_PGC_PUPSCR_RESET 0x00000f01u
#define GPC_PGC_PDNSCR_RESET 0x00000101u
#define GPC_PGC_SR_PSR (1u << 0)

typedef enum GpcCount {
    /* an offset that is no register of the block */
    GPC_COUNT_NO_REGISTER,
    /* a write to a status register */
    GPC_COUNT_READ_ONLY,
    /* a power-gating register reached from user mode: a bus error, as on the unit */
    GPC_COUNT_USER_ACCESS,
    /* a power-down request with the domain's PCR clear: the supply stays on */
    GPC_COUNT_PDN_WITHOUT_PCR,
    /* a write to the load-tracking block, which the model stores and does not run */
    GPC_COUNT_DVFSC_WRITE,
    /* the graphics and video supply switched off, and on (not refusals) */
    GPC_COUNT_PU_OFF,
    GPC_COUNT_PU_ON,
    GPC_COUNT_KINDS,
} GpcCount;

extern const char *const gpc_count_name[GPC_COUNT_KINDS];

typedef struct GpcPgc {
    uint32_t ctrl, pupscr, pdnscr, sr;
} GpcPgc;

typedef struct Gpc {
    uint32_t cntr;
    uint32_t pgr;
    uint32_t imr[GPC_MASK_WORDS];
    uint32_t dvfsc[GPC_DVFSC_WORDS];
    GpcPgc gpu, cpu;
    /* whether the graphics and video domain has power */
    bool pu_on;
    uint32_t count[GPC_COUNT_KINDS];
} Gpc;

void gpc_reset(Gpc *g);
/* `user` is whether the access comes from user mode. False from either function: the
 * access is a bus error (and a read's value is not to be used). */
bool gpc_read(Gpc *g, uint32_t offset, bool user, uint32_t *value);
bool gpc_write(Gpc *g, uint32_t offset, bool user, uint32_t value);

#endif
