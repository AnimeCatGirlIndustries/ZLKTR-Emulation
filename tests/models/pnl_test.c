/*
 * Host tests of the panel microcontroller on its link (machine/pnl.c): the reply after a
 * reset, the echo of an accepted frame, a refused or short transfer changing nothing, the
 * write line taken with a frame.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include "pnl.h"
#include "mcu_check.h"
#include "check.h"

static Pnl p;

static void stamp(uint8_t f[PNL_FRAME])
{
    uint16_t crc = mcu_check_crc(f, PNL_CHECKED);

    f[16] = crc >> 8, f[17] = crc & 0xff;
}

/* After a reset: twelve zeros, 01 00 00 00, b3 12, 00 00 (the traced cold start's first) */
static void the_reply_after_a_reset(void)
{
    static const uint8_t first[PNL_FRAME] = { [12] = 0x01, [16] = 0xb3, [17] = 0x12 };

    pnl_reset(&p);
    CHECK(!memcmp(p.reply, first, PNL_FRAME));
}

/* The program's frame, a5 twelve times with its check b0 4a, comes back from the next reply */
static void the_echo(void)
{
    uint8_t f[PNL_FRAME] = { 0 };

    pnl_reset(&p);
    memset(f, 0xa5, PNL_ECHO);
    stamp(f);
    CHECK(f[16] == 0xb0 && f[17] == 0x4a);
    pnl_frame(&p, f, sizeof(f));
    CHECK(p.accepted == 1 && !memcmp(p.reply, f, PNL_ECHO) && p.reply[12] == 1 && p.reply[13] == 0);
    CHECK(mcu_check_frame(p.reply, PNL_FRAME));
}

/* A refused frame (zeros) and a short transfer change nothing */
static void refused_and_short(void)
{
    uint8_t zeros[PNL_FRAME] = { 0 };
    uint8_t before[PNL_FRAME];

    pnl_reset(&p);
    memcpy(before, p.reply, PNL_FRAME);
    pnl_frame(&p, zeros, sizeof(zeros));
    pnl_frame(&p, zeros, 7);
    CHECK(p.refused == 1 && p.short_transfers == 1 && !memcmp(p.reply, before, PNL_FRAME));
}

/* The write line's level is taken when an accepted frame arrives */
static void the_write_line(void)
{
    uint8_t f[PNL_FRAME] = { 0 };

    pnl_reset(&p);
    p.write = true;
    CHECK(p.reply[14] == 0);
    memset(f, 0xa5, PNL_ECHO);
    stamp(f);
    pnl_frame(&p, f, sizeof(f));
    CHECK(p.reply[14] == 1 && mcu_check_frame(p.reply, PNL_FRAME));
    pnl_reset(&p);
    CHECK(p.write && p.reply[14] == 0);
}

int main(void)
{
    RUN(the_reply_after_a_reset);
    RUN(the_echo);
    RUN(refused_and_short);
    RUN(the_write_line);
    return check_report("pnl");
}
