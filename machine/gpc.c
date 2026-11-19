/*
 * The i.MX6's general power controller: see gpc.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "gpc.h"

const char *const gpc_count_name[GPC_COUNT_KINDS] = {
    [GPC_COUNT_NO_REGISTER] = "no-register",
    [GPC_COUNT_READ_ONLY] = "read-only",
    [GPC_COUNT_USER_ACCESS] = "user-access",
    [GPC_COUNT_PDN_WITHOUT_PCR] = "pdn-without-pcr",
    [GPC_COUNT_DVFSC_WRITE] = "dvfsc-write",
    [GPC_COUNT_PU_OFF] = "pu-off",
    [GPC_COUNT_PU_ON] = "pu-on",
};

/* The load-tracking block's reset values (reference manual 27.10), by word. */
static const uint32_t dvfsc_reset[GPC_DVFSC_WORDS] = {
    [0] = 0x0faf003e, /* THRS */
    [1] = 0x00070020, /* COUN */
    [8] = 0x00000004, /* EMAC */
    [9] = 0x0900000e, /* CNTR */
    [13] = 0x10, [14] = 0x10, [15] = 0x10, [16] = 0x10, /* PT0 to PT3 */
};

static void pgc_reset(GpcPgc *p)
{
    p->ctrl = 0;
    p->pupscr = GPC_PGC_PUPSCR_RESET;
    p->pdnscr = GPC_PGC_PDNSCR_RESET;
    p->sr = 0;
}

void gpc_reset(Gpc *g)
{
    g->cntr = GPC_CNTR_RESET;
    g->pgr = 0;
    memset(g->imr, 0, sizeof(g->imr));
    memcpy(g->dvfsc, dvfsc_reset, sizeof(g->dvfsc));
    pgc_reset(&g->gpu);
    pgc_reset(&g->cpu);
    /* out of reset the domain has power: the boot loader is the first to switch it off */
    g->pu_on = true;
}

static GpcPgc *pgc_at(Gpc *g, uint32_t offset, uint32_t *reg)
{
    if (offset >= GPC_PGC_GPU && offset < GPC_PGC_GPU + 0x10) {
        *reg = offset - GPC_PGC_GPU;
        return &g->gpu;
    }
    if (offset >= GPC_PGC_CPU && offset < GPC_PGC_CPU + 0x10) {
        *reg = offset - GPC_PGC_CPU;
        return &g->cpu;
    }
    return NULL;
}

static bool word_at(uint32_t offset, uint32_t first, unsigned words, unsigned *index)
{
    if (offset < first || offset >= first + 4 * words) {
        return false;
    }
    *index = (offset - first) / 4;
    return true;
}

bool gpc_read(Gpc *g, uint32_t offset, bool user, uint32_t *value)
{
    GpcPgc *p;
    uint32_t reg;
    unsigned index;

    *value = 0;
    if (offset & 3) {
        g->count[GPC_COUNT_NO_REGISTER]++;
        return true;
    }
    p = pgc_at(g, offset, &reg);
    if (p) {
        if (user) {
            g->count[GPC_COUNT_USER_ACCESS]++;
            return false;
        }
        *value = reg == GPC_PGC_CTRL ? p->ctrl : reg == GPC_PGC_PUPSCR ? p->pupscr :
                 reg == GPC_PGC_PDNSCR ? p->pdnscr : p->sr;
        return true;
    }
    if (word_at(offset, GPC_IMR1, GPC_MASK_WORDS, &index)) {
        *value = g->imr[index];
    } else if (word_at(offset, GPC_ISR1, GPC_MASK_WORDS, &index)) {
        /* no interrupt is routed through the model: none is ever pending here */
        *value = 0;
    } else if (word_at(offset, GPC_DVFSC, GPC_DVFSC_WORDS, &index)) {
        *value = g->dvfsc[index];
    } else if (offset == GPC_CNTR) {
        *value = g->cntr;
    } else if (offset == GPC_PGR) {
        *value = g->pgr;
    } else {
        g->count[GPC_COUNT_NO_REGISTER]++;
    }
    return true;
}

/* A request in GPC_CNTR for the graphics and video domain. Both bits clear themselves. */
static void request(Gpc *g, uint32_t value)
{
    if (value & GPC_CNTR_PDN_REQ) {
        if (!(g->gpu.ctrl & GPC_PGC_CTRL_PCR)) {
            g->count[GPC_COUNT_PDN_WITHOUT_PCR]++;
        } else if (g->pu_on) {
            g->pu_on = false;
            g->gpu.sr |= GPC_PGC_SR_PSR;
            g->count[GPC_COUNT_PU_OFF]++;
        }
    }
    if ((value & GPC_CNTR_PUP_REQ) && !g->pu_on) {
        g->pu_on = true;
        g->count[GPC_COUNT_PU_ON]++;
    }
}

bool gpc_write(Gpc *g, uint32_t offset, bool user, uint32_t value)
{
    GpcPgc *p;
    uint32_t reg;
    unsigned index;

    if (offset & 3) {
        g->count[GPC_COUNT_NO_REGISTER]++;
        return true;
    }
    p = pgc_at(g, offset, &reg);
    if (p) {
        if (user) {
            g->count[GPC_COUNT_USER_ACCESS]++;
            return false;
        }
        switch (reg) {
        case GPC_PGC_CTRL:
            p->ctrl = value & GPC_PGC_CTRL_PCR;
            break;
        case GPC_PGC_PUPSCR:
            p->pupscr = value & GPC_PGC_SCR_MASK;
            break;
        case GPC_PGC_PDNSCR:
            p->pdnscr = value & GPC_PGC_SCR_MASK;
            break;
        default:
            /* write one to clear */
            p->sr &= ~(value & GPC_PGC_SR_PSR);
            break;
        }
        return true;
    }
    if (word_at(offset, GPC_IMR1, GPC_MASK_WORDS, &index)) {
        g->imr[index] = value;
    } else if (word_at(offset, GPC_ISR1, GPC_MASK_WORDS, &index)) {
        g->count[GPC_COUNT_READ_ONLY]++;
    } else if (word_at(offset, GPC_DVFSC, GPC_DVFSC_WORDS, &index)) {
        g->dvfsc[index] = value;
        g->count[GPC_COUNT_DVFSC_WRITE]++;
    } else if (offset == GPC_CNTR) {
        g->cntr = GPC_CNTR_ALWAYS_ONE | (value & GPC_CNTR_STORED);
        request(g, value);
    } else if (offset == GPC_PGR) {
        g->pgr = value & GPC_PGR_MASK;
    } else {
        g->count[GPC_COUNT_NO_REGISTER]++;
    }
    return true;
}
