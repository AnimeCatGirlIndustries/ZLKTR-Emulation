/*
 * Host tests of the fuse controller core (emulator/machine/ocotp.c): what each client does
 * with it, register by register, and what it refuses.
 * docs/components/emulator/reference/fuses-and-power-domains.md, sections 2 and 3.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ocotp.h"
#include "check.h"

#define SHADOW(n) (OCOTP_SHADOW + OCOTP_SHADOW_STRIDE * (n))

static uint32_t fuses[OCOTP_WORDS];

/* A part with the tester words locked both ways, as the unit has them, and a few values. */
static void power_on(Ocotp *o)
{
    memset(fuses, 0, sizeof(fuses));
    fuses[0x00] = 0x00000003;
    fuses[0x03] = 0x2002001f;
    fuses[0x0e] = 0x5dc5287d;
    fuses[0x22] = 0x11223344;
    ocotp_power_on(o, fuses);
}

static uint32_t refusals(const Ocotp *o)
{
    return o->count[OCOTP_COUNT_NO_REGISTER] + o->count[OCOTP_COUNT_READ_ONLY] +
           o->count[OCOTP_COUNT_WRITE_WITHOUT_UNLOCK] + o->count[OCOTP_COUNT_LOCKED] +
           o->count[OCOTP_COUNT_WHILE_ERROR];
}

static void reset_values_and_shadows(void)
{
    Ocotp o;

    power_on(&o);
    CHECK(ocotp_read(&o, OCOTP_CTRL) == 0);
    CHECK(ocotp_read(&o, OCOTP_TIMING) == 0x01461299);
    CHECK(ocotp_read(&o, OCOTP_VERSION) == 0x02000000);
    CHECK(ocotp_read(&o, SHADOW(0x00)) == 0x00000003);
    CHECK(ocotp_read(&o, SHADOW(0x03)) == 0x2002001f);
    CHECK(ocotp_read(&o, SHADOW(0x0e)) == 0x5dc5287d);
    CHECK(ocotp_read(&o, SHADOW(0x7f)) == 0);
    CHECK(refusals(&o) == 0);
}

/* The stock U-Boot's read of a word: timing, the address, READ_FUSE, the data. */
static void fuse_read_as_u_boot_does(void)
{
    Ocotp o;

    power_on(&o);
    ocotp_write(&o, OCOTP_TIMING, 0x002b02bd);
    CHECK(ocotp_read(&o, OCOTP_TIMING) == 0x002b02bd);
    CHECK((ocotp_read(&o, OCOTP_CTRL) & (OCOTP_CTRL_BUSY | OCOTP_CTRL_ERROR)) == 0);
    ocotp_write(&o, OCOTP_CTRL, 0x0e);
    ocotp_write(&o, OCOTP_READ_CTRL, 1);
    CHECK((ocotp_read(&o, OCOTP_CTRL) & (OCOTP_CTRL_BUSY | OCOTP_CTRL_ERROR)) == 0);
    CHECK(ocotp_read(&o, OCOTP_READ_FUSE_DATA) == 0x5dc5287d);
    CHECK(ocotp_read(&o, OCOTP_READ_CTRL) == 0);
    CHECK(refusals(&o) == 0);
}

/* A program needs the key, programs ones only, and shows in the shadow after a reload. */
static void program_and_reload(void)
{
    Ocotp o;

    power_on(&o);
    ocotp_write(&o, OCOTP_CTRL, 0x26);
    ocotp_write(&o, OCOTP_DATA, 0x000000f0);
    CHECK(o.count[OCOTP_COUNT_WRITE_WITHOUT_UNLOCK] == 1 && o.fuse[0x26] == 0);
    ocotp_write(&o, OCOTP_CTRL, 0x26 | OCOTP_CTRL_WR_UNLOCK_KEY);
    ocotp_write(&o, OCOTP_DATA, 0x000000f0);
    CHECK(o.fuse[0x26] == 0xf0 && o.count[OCOTP_COUNT_PROGRAMMED] == 1);
    /* the key was for one write */
    CHECK((ocotp_read(&o, OCOTP_CTRL) & OCOTP_CTRL_WR_UNLOCK) == 0);
    CHECK(ocotp_read(&o, OCOTP_DATA) == 0);
    /* the shadow has the old value until a reload */
    CHECK(ocotp_read(&o, SHADOW(0x26)) == 0);
    ocotp_write(&o, OCOTP_CTRL + 4, OCOTP_CTRL_RELOAD_SHADOWS);
    CHECK((ocotp_read(&o, OCOTP_CTRL) & (OCOTP_CTRL_BUSY | OCOTP_CTRL_RELOAD_SHADOWS)) == 0);
    CHECK(ocotp_read(&o, SHADOW(0x26)) == 0xf0);
    /* a second program can only add ones */
    ocotp_write(&o, OCOTP_CTRL, 0x26 | OCOTP_CTRL_WR_UNLOCK_KEY);
    ocotp_write(&o, OCOTP_DATA, 0x0000000f);
    CHECK(o.fuse[0x26] == 0xff);
}

/* A shadow can be overridden, and a reload undoes it. */
static void shadow_override(void)
{
    Ocotp o;

    power_on(&o);
    ocotp_write(&o, SHADOW(0x22), 0xaabbccdd);
    CHECK(ocotp_read(&o, SHADOW(0x22)) == 0xaabbccdd && o.fuse[0x22] == 0x11223344);
    ocotp_write(&o, OCOTP_CTRL + 4, OCOTP_CTRL_RELOAD_SHADOWS);
    CHECK(ocotp_read(&o, SHADOW(0x22)) == 0x11223344);
    CHECK(refusals(&o) == 0);
}

/* Locked words: ERROR is set, nothing changes, and only the clear alias clears ERROR. */
static void locks_and_error(void)
{
    Ocotp o;

    power_on(&o);
    /* the tester words are locked against override and against programming */
    ocotp_write(&o, SHADOW(0x03), 0);
    CHECK(ocotp_read(&o, SHADOW(0x03)) == 0x2002001f);
    CHECK(ocotp_read(&o, OCOTP_CTRL) & OCOTP_CTRL_ERROR);
    ocotp_write(&o, OCOTP_CTRL, 0);
    CHECK(ocotp_read(&o, OCOTP_CTRL) & OCOTP_CTRL_ERROR);
    ocotp_write(&o, OCOTP_CTRL + 4, OCOTP_CTRL_ERROR);
    ocotp_write(&o, OCOTP_CTRL + 8, OCOTP_CTRL_ERROR);
    CHECK((ocotp_read(&o, OCOTP_CTRL) & OCOTP_CTRL_ERROR) == 0);
    ocotp_write(&o, OCOTP_CTRL, 0x03 | OCOTP_CTRL_WR_UNLOCK_KEY);
    ocotp_write(&o, OCOTP_DATA, 0xffffffff);
    CHECK(o.fuse[0x03] == 0x2002001f && (ocotp_read(&o, OCOTP_CTRL) & OCOTP_CTRL_ERROR));
    ocotp_write(&o, OCOTP_CTRL + 8, OCOTP_CTRL_ERROR);
    /* the LOCK shadow is read-only; an unlocked word still works after an error */
    ocotp_write(&o, SHADOW(0x00), 0);
    CHECK(ocotp_read(&o, SHADOW(0x00)) == 0x00000003);
    ocotp_write(&o, OCOTP_CTRL + 8, OCOTP_CTRL_ERROR);
    CHECK(ocotp_read(&o, SHADOW(0x22)) == 0x11223344);
    CHECK(o.count[OCOTP_COUNT_LOCKED] == 3);
}

/* The SJC response, once locked, cannot be read: neither its shadow nor its fuses. */
static void read_lock(void)
{
    Ocotp o;

    power_on(&o);
    ocotp_write(&o, OCOTP_CTRL, 0x00 | OCOTP_CTRL_WR_UNLOCK_KEY);
    ocotp_write(&o, OCOTP_DATA, 1u << 6);
    ocotp_write(&o, OCOTP_CTRL + 4, OCOTP_CTRL_RELOAD_SHADOWS);
    CHECK(ocotp_read(&o, SHADOW(0x20)) == OCOTP_LOCKED_DATA);
    CHECK(ocotp_read(&o, OCOTP_CTRL) & OCOTP_CTRL_ERROR);
    ocotp_write(&o, OCOTP_CTRL + 8, OCOTP_CTRL_ERROR);
    ocotp_write(&o, OCOTP_CTRL, 0x21);
    ocotp_write(&o, OCOTP_READ_CTRL, 1);
    CHECK(ocotp_read(&o, OCOTP_READ_FUSE_DATA) == OCOTP_LOCKED_DATA);
    CHECK(ocotp_read(&o, OCOTP_CTRL) & OCOTP_CTRL_ERROR);
    /* other words still read */
    CHECK(ocotp_read(&o, SHADOW(0x0e)) == 0x5dc5287d);
}

static void sticky_and_scs(void)
{
    Ocotp o;

    power_on(&o);
    ocotp_write(&o, OCOTP_SW_STICKY, 0xffffffff);
    ocotp_write(&o, OCOTP_SW_STICKY, 0);
    CHECK(ocotp_read(&o, OCOTP_SW_STICKY) == 0x6);
    ocotp_write(&o, OCOTP_SCS + 4, 0x10);
    CHECK(ocotp_read(&o, OCOTP_SCS) == 0x10);
    ocotp_write(&o, OCOTP_SCS + 4, OCOTP_SCS_LOCK);
    ocotp_write(&o, OCOTP_SCS, 0);
    CHECK(ocotp_read(&o, OCOTP_SCS) == (OCOTP_SCS_LOCK | 0x10));
    CHECK(o.count[OCOTP_COUNT_READ_ONLY] == 1);
    /* a reset that is not power-on keeps the sticky bits and the programmed fuses */
    ocotp_write(&o, SHADOW(0x22), 5);
    ocotp_reset(&o);
    CHECK(ocotp_read(&o, OCOTP_SW_STICKY) == 0x6 && ocotp_read(&o, SHADOW(0x22)) == 0x11223344);
    CHECK(ocotp_read(&o, OCOTP_SCS) == OCOTP_SCS_LOCK);
}

static void what_is_no_register(void)
{
    Ocotp o;

    power_on(&o);
    CHECK(ocotp_read(&o, 0x070) == 0);
    CHECK(ocotp_read(&o, SHADOW(0x03) + 4) == 0);
    ocotp_write(&o, OCOTP_TIMING + 4, 1);
    ocotp_write(&o, OCOTP_CTRL + 2, 1);
    ocotp_write(&o, SHADOW(0x7f) + OCOTP_SHADOW_STRIDE, 1);
    ocotp_write(&o, OCOTP_VERSION, 1);
    CHECK(o.count[OCOTP_COUNT_NO_REGISTER] == 5 && o.count[OCOTP_COUNT_READ_ONLY] == 1);
    CHECK(ocotp_read(&o, OCOTP_TIMING) == OCOTP_TIMING_RESET);
}

int main(void)
{
    RUN(reset_values_and_shadows);
    RUN(fuse_read_as_u_boot_does);
    RUN(program_and_reload);
    RUN(shadow_override);
    RUN(locks_and_error);
    RUN(read_lock);
    RUN(sticky_and_scs);
    RUN(what_is_no_register);
    return check_report("ocotp");
}
