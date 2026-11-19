/*
 * Host tests of the power controller core (emulator/machine/gpc.c): each client's way of
 * switching the graphics and video supply, the interrupt masks, and what is refused.
 * docs/components/emulator/reference/fuses-and-power-domains.md, section 5.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "gpc.h"
#include "check.h"

static uint32_t rd(Gpc *g, uint32_t offset)
{
    uint32_t value;

    CHECK(gpc_read(g, offset, false, &value));
    return value;
}

static void wr(Gpc *g, uint32_t offset, uint32_t value)
{
    CHECK(gpc_write(g, offset, false, value));
}

static void power_on(Gpc *g)
{
    memset(g, 0, sizeof(*g));
    gpc_reset(g);
}

static void reset_values(void)
{
    Gpc g;

    power_on(&g);
    CHECK(rd(&g, GPC_CNTR) == 0x00100000);
    CHECK(rd(&g, GPC_IMR1) == 0 && rd(&g, GPC_IMR1 + 12) == 0);
    CHECK(rd(&g, GPC_PGC_GPU + GPC_PGC_PUPSCR) == 0x0f01 && rd(&g, GPC_PGC_GPU + GPC_PGC_PDNSCR) == 0x0101);
    CHECK(rd(&g, GPC_PGC_CPU + GPC_PGC_PUPSCR) == 0x0f01 && rd(&g, GPC_PGC_CPU + GPC_PGC_CTRL) == 0);
    CHECK(rd(&g, GPC_DVFSC) == 0x0faf003e && rd(&g, GPC_DVFSC + 4 * 9) == 0x0900000e);
    CHECK(g.pu_on);
}

/* U-Boot at its start: PCR, the request, and a poll with no limit. */
static void the_boot_loader_switches_the_supply_off(void)
{
    Gpc g;

    power_on(&g);
    wr(&g, GPC_PGC_GPU + GPC_PGC_CTRL, rd(&g, GPC_PGC_GPU + GPC_PGC_CTRL) | 1);
    wr(&g, GPC_CNTR, rd(&g, GPC_CNTR) | GPC_CNTR_PDN_REQ);
    CHECK((rd(&g, GPC_CNTR) & GPC_CNTR_PDN_REQ) == 0);
    CHECK(!g.pu_on && g.count[GPC_COUNT_PU_OFF] == 1);
    CHECK(rd(&g, GPC_PGC_GPU + GPC_PGC_SR) == 1);
    wr(&g, GPC_PGC_GPU + GPC_PGC_SR, 1);
    CHECK(rd(&g, GPC_PGC_GPU + GPC_PGC_SR) == 0);
    /* asked again while off: nothing more happens */
    wr(&g, GPC_CNTR, rd(&g, GPC_CNTR) | GPC_CNTR_PDN_REQ);
    CHECK(g.count[GPC_COUNT_PU_OFF] == 1);
}

/* A kernel switches it on for use and off when idle; the request bit reads clear. */
static void on_for_use_and_off_when_idle(void)
{
    Gpc g;

    power_on(&g);
    wr(&g, GPC_PGC_GPU + GPC_PGC_CTRL, 1);
    wr(&g, GPC_CNTR, rd(&g, GPC_CNTR) | GPC_CNTR_PDN_REQ);
    for (int i = 0; i < 3; i++) {
        wr(&g, GPC_PGC_GPU + GPC_PGC_CTRL, 1);
        wr(&g, GPC_CNTR, rd(&g, GPC_CNTR) | GPC_CNTR_PUP_REQ);
        CHECK((rd(&g, GPC_CNTR) & GPC_CNTR_PUP_REQ) == 0 && g.pu_on);
        wr(&g, GPC_CNTR, rd(&g, GPC_CNTR) | GPC_CNTR_PDN_REQ);
        CHECK(!g.pu_on);
    }
    CHECK(g.count[GPC_COUNT_PU_ON] == 3 && g.count[GPC_COUNT_PU_OFF] == 4);
    CHECK(rd(&g, GPC_CNTR) == 0x00100000);
}

static void a_power_down_needs_pcr(void)
{
    Gpc g;

    power_on(&g);
    wr(&g, GPC_CNTR, GPC_CNTR_PDN_REQ);
    CHECK(g.pu_on && g.count[GPC_COUNT_PDN_WITHOUT_PCR] == 1);
    CHECK((rd(&g, GPC_CNTR) & GPC_CNTR_PDN_REQ) == 0);
}

/* The interrupt masks read back what was written; the kernel changes one bit at a time. */
static void masks_read_back(void)
{
    Gpc g;

    power_on(&g);
    for (unsigned i = 0; i < 4; i++) {
        wr(&g, GPC_IMR1 + 4 * i, 0xffffffff);
    }
    wr(&g, GPC_IMR1 + 8, rd(&g, GPC_IMR1 + 8) & ~(1u << 29));
    CHECK(rd(&g, GPC_IMR1 + 8) == 0xdfffffff && rd(&g, GPC_IMR1 + 12) == 0xffffffff);
    wr(&g, GPC_CNTR, GPC_CNTR_GPCIRQM);
    CHECK(rd(&g, GPC_CNTR) == (0x00100000 | GPC_CNTR_GPCIRQM));
    CHECK(rd(&g, GPC_ISR1) == 0);
    wr(&g, GPC_ISR1, 1);
    CHECK(g.count[GPC_COUNT_READ_ONLY] == 1);
}

/* The power-gating registers from user mode are a bus error, as a read on the unit was. */
static void user_mode_and_what_is_no_register(void)
{
    Gpc g;
    uint32_t value;

    power_on(&g);
    CHECK(!gpc_read(&g, GPC_PGC_GPU, true, &value));
    CHECK(!gpc_write(&g, GPC_PGC_CPU + GPC_PGC_CTRL, true, 1));
    CHECK(rd(&g, GPC_PGC_CPU + GPC_PGC_CTRL) == 0);
    CHECK(gpc_read(&g, GPC_CNTR, true, &value) && value == 0x00100000);
    CHECK(g.count[GPC_COUNT_USER_ACCESS] == 2);
    CHECK(rd(&g, 0x200) == 0 && rd(&g, 0x028) == 0 && rd(&g, 0x2) == 0);
    wr(&g, 0x240, 1);
    CHECK(g.count[GPC_COUNT_NO_REGISTER] == 4);
    wr(&g, GPC_DVFSC + 4, 5);
    CHECK(rd(&g, GPC_DVFSC + 4) == 5 && g.count[GPC_COUNT_DVFSC_WRITE] == 1);
}

int main(void)
{
    RUN(reset_values);
    RUN(the_boot_loader_switches_the_supply_off);
    RUN(on_for_use_and_off_when_idle);
    RUN(a_power_down_needs_pcr);
    RUN(masks_read_back);
    RUN(user_mode_and_what_is_no_register);
    return check_report("gpc");
}
