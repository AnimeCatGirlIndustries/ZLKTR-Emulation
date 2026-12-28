/*
 * Host tests of the mixer microcontroller on its link (machine/mxr.c), row by row of mxr.h:
 * the check and the 2 ms re-arm, the counter, the 7 s and the start-up flag, the standby
 * request's "prepared" at 11 ms and "done" 71 ms later, the request taken away, test mode,
 * the inputs and the reply.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include "mxr.h"
#include "mcu_check.h"
#include "check.h"

#define MS MXR_MS
static Mxr m;
static uint8_t f[MXR_FRAME];
static uint8_t r[MXR_FRAME];

static void send(uint8_t flags, uint16_t counter, bool good, int64_t now)
{
    uint16_t crc;

    memset(f, 0, sizeof(f));
    f[0] = flags;
    f[1] = 0x05;
    f[8] = counter >> 8, f[9] = counter & 0xff;
    f[20] = 0x77;
    crc = mcu_check_crc(f, MXR_CHECKED);
    f[92] = crc >> 8, f[93] = (crc & 0xff) ^ (good ? 0 : 1);
    mxr_frame(&m, f, now);
}

/* A bad frame: dropped, the line high 2 ms; a good one: the line high for the busy time */
static void the_check_and_the_line(void)
{
    mxr_reset(&m, 0, 0);
    CHECK(m.state == MXR_ARMED && mxr_ready(&m, 0));
    send(0, 1, false, 10 * MS);
    CHECK(m.refused == 1 && !m.have_last && !mxr_ready(&m, 12 * MS - 1) && mxr_ready(&m, 12 * MS));
    send(0, 1, true, 20 * MS);
    CHECK(m.accepted == 1 && !mxr_ready(&m, 20 * MS + MXR_BUSY_NS - 1) && mxr_ready(&m, 20 * MS + MXR_BUSY_NS));
    /* bit 6 rising: used, then 2 ms */
    send(0x40, 2, true, 30 * MS);
    CHECK(!mxr_ready(&m, 31 * MS) && mxr_ready(&m, 32 * MS));
    mxr_reply(&m, r);
    CHECK((r[0] & 0x40) && mcu_check_frame(r, 56));
}

/* Bytes 10 to 91 only when the counter moves */
static void the_counter(void)
{
    mxr_reset(&m, 0, 0);
    send(0, 7, true, 1 * MS);
    CHECK(m.bodies == 1 && m.last[20] == 0x77);
    send(0, 7, true, 2 * MS);
    CHECK(m.bodies == 1);
    send(0, 8, true, 3 * MS);
    CHECK(m.bodies == 2);
}

/* 7 s from its start before it is armed; the start-up flag seen while waiting is kept */
static void the_7_s_and_the_start_flag(void)
{
    mxr_reset(&m, 0, MXR_ARM_NS);
    send(0x20, 1, true, 1000 * MS);
    CHECK(m.state == MXR_WAITING && mxr_next(&m) == MXR_ARM_NS);
    mxr_advance(&m, MXR_ARM_NS);
    CHECK(m.state == MXR_RUNNING);
    /* the flag gone from the last frame before the 7 s end: armed, not running */
    mxr_reset(&m, 0, MXR_ARM_NS);
    send(0x20, 1, true, 1000 * MS);
    send(0x00, 2, true, 2000 * MS);
    mxr_advance(&m, MXR_ARM_NS);
    CHECK(m.state == MXR_ARMED);
    /* on-air and effects bytes only while running */
    {
        uint8_t in[MXR_REPLY_CHECKED] = { 0 };

        in[24] = 0x0f, in[30] = 0x55;
        mxr_set_inputs(&m, in);
        mxr_reply(&m, r);
        CHECK(r[24] == 0 && r[30] == 0);
        send(0x20, 3, true, MXR_ARM_NS + 1);
        mxr_reply(&m, r);
        CHECK(m.state == MXR_RUNNING && r[24] == 0x0f && r[30] == 0x55);
    }
    mxr_reset(&m, 0, MXR_ARM_NS);
    mxr_advance(&m, MXR_ARM_NS);
    CHECK(m.state == MXR_ARMED);
    send(0x20, 1, true, MXR_ARM_NS + 1);
    CHECK(m.state == MXR_RUNNING);
    /* clearing it does nothing */
    send(0, 2, true, MXR_ARM_NS + 2);
    CHECK(m.state == MXR_RUNNING);
}

/* The standby request: prepared after 11 ms with it set, done 71 ms later */
static void standby(void)
{
    mxr_reset(&m, 0, 0);
    send(0x20, 1, true, 1 * MS);
    send(0xa0, 2, true, 100 * MS);
    CHECK(m.state == MXR_STANDBY_ASKED && !m.prepared && mxr_next(&m) == 111 * MS);
    send(0xa0, 3, true, 105 * MS);
    mxr_advance(&m, 111 * MS);
    CHECK(m.state == MXR_STANDBY_PREPARED && m.prepared);
    mxr_reply(&m, r);
    CHECK((r[0] & 0x80) && !(r[0] & 0x01) && mcu_check_frame(r, 56));
    mxr_reply(&m, r);
    CHECK((r[0] & 0x80) && (r[0] & 0x01));
    mxr_advance(&m, 182 * MS);
    CHECK(m.state == MXR_STANDBY_DONE);
    /* done: frames still answered, nothing changes */
    send(0x20, 4, true, 300 * MS);
    CHECK(m.state == MXR_STANDBY_DONE && m.accepted == 4);
}

/* The request taken away before prepared: the count stops and starts again at the next */
static void standby_taken_away(void)
{
    mxr_reset(&m, 0, 0);
    send(0x80, 1, true, 10 * MS);
    send(0x00, 2, true, 15 * MS);
    mxr_advance(&m, 50 * MS);
    CHECK(m.state == MXR_STANDBY_ASKED && !m.prepared);
    send(0x80, 3, true, 60 * MS);
    mxr_advance(&m, 70 * MS);
    CHECK(!m.prepared);
    mxr_advance(&m, 71 * MS);
    CHECK(m.prepared);
}

/* Bit 4 rising: test mode, left only by a reset */
static void test_mode(void)
{
    mxr_reset(&m, 0, 0);
    send(0x10, 1, true, 1 * MS);
    CHECK(m.state == MXR_TEST && m.test_number == 5);
    mxr_reply(&m, r);
    mxr_reply(&m, r);
    CHECK((r[0] & 0x10) && !(r[0] & 0x08) && (r[1] & 7) == 5);
    send(0x80, 2, true, 2 * MS);
    CHECK(m.state == MXR_TEST);
}

/* The inputs: queued one an exchange, the last standing; the first reply's idle flag clear */
static void inputs_and_reply(void)
{
    uint8_t a[MXR_REPLY_CHECKED] = { 0 }, b[MXR_REPLY_CHECKED] = { 0 };

    mxr_reset(&m, 0, 0);
    a[0] = 0x08, a[17] = 0x10, a[48] = 0x01, a[49] = 0x16;
    b[0] = 0x08, b[17] = 0x00, b[48] = 0x01, b[49] = 0x16;
    mxr_set_inputs(&m, a);
    mxr_set_inputs(&m, b);
    mxr_reply(&m, r);           /* the first after a reset: zero but 31 and the version */
    CHECK(r[17] == 0 && r[0] == 0 && r[31] == 2 && r[48] == 1 && r[49] == 0x16 && mcu_check_frame(r, 56));
    mxr_reply(&m, r);           /* then the inputs (a's queued first was consumed by the first) */
    CHECK(r[17] == 0x00 && r[0] == 0x08 && r[48] == 1 && r[49] == 0x16);
    mxr_reply(&m, r);
    CHECK(r[17] == 0x00 && r[54] == 0 && r[95] == 0);
    /* with nothing stood, the firmware's at rest */
    mxr_reset(&m, 0, 0);
    mxr_reply(&m, r);
    mxr_reply(&m, r);
    CHECK(r[0] == 0x08 && r[20] == 0x80 && r[40] == 1 && r[41] == 0x10 && r[46] == 7 && r[48] == 1 && r[49] == 0x16);
    CHECK(!(r[11] & 0x80));
    /* byte 11 bit 7 is ERP_WRITE at its pin, whatever the inputs stand */
    m.erp_write = true;
    mxr_reply(&m, r);
    CHECK((r[11] & 0x80) && mcu_check_frame(r, 56));
    a[11] = 0x80;
    mxr_set_inputs(&m, a);
    m.erp_write = false;
    mxr_reply(&m, r);
    CHECK(!(r[11] & 0x80));
}

/* Each reply handed over is counted, and counted again once a whole exchange had it */
static void handed_and_carried(void)
{
    uint8_t in[MXR_REPLY_CHECKED] = { 0 };
    uint32_t base = m.handed;   /* the tests before this one's */

    mxr_reset(&m, 0, 0);
    mxr_reply(&m, r);           /* the first after a reset is the firmware's own */
    send(0, 1, true, 10 * MS);
    in[17] = 0x10;
    mxr_set_inputs(&m, in);
    in[17] = 0;
    mxr_set_inputs(&m, in);
    CHECK(m.handed == base + 2 && m.carried == base);
    mxr_reply(&m, r);
    CHECK(r[17] == 0x10 && m.carried == base);     /* the exchange has only begun */
    send(0, 2, false, 20 * MS);                 /* a frame that fails its check: the reply went all the same */
    CHECK(m.carried == base + 1);
    mxr_reply(&m, r);
    send(0, 3, true, 30 * MS);
    CHECK(r[17] == 0 && m.carried == base + 2);
    mxr_reply(&m, r);
    send(0, 4, true, 40 * MS);
    CHECK(m.carried == base + 2);
    /* the supply's return drops what waited; the counts never go back, and it counts as past */
    mxr_set_inputs(&m, in);
    mxr_reset(&m, 50 * MS, 0);
    CHECK(m.handed == base + 3 && m.carried == base + 3);
    mxr_reply(&m, r);
    send(0, 1, true, 60 * MS);
    CHECK(m.carried == base + 3);
}

/* The first reply after the supply comes is the firmware's own: one handed over before it is
 * taken up by it, stands, and is past with the second exchange */
static void one_handed_over_before_the_first_exchange(void)
{
    uint8_t in[MXR_REPLY_CHECKED] = { 0 };
    uint32_t base = m.handed;

    mxr_reset(&m, 0, 0);
    in[17] = 0x10;
    mxr_set_inputs(&m, in);
    mxr_reply(&m, r);
    send(0, 1, true, 10 * MS);
    CHECK(r[17] == 0 && m.carried == base);
    mxr_reply(&m, r);
    send(0, 2, true, 20 * MS);
    CHECK(r[17] == 0x10 && m.carried == base + 1);
}

/* More than the queue holds: the newest takes the last one's place. The count runs ahead by
 * what was replaced, and only the total handed over says anything: not before the newest has gone */
static void more_than_the_queue_holds(void)
{
    uint8_t in[MXR_REPLY_CHECKED] = { 0 };
    uint32_t base = m.handed;

    mxr_reset(&m, 0, 0);
    mxr_reply(&m, r);
    send(0, 1, true, 10 * MS);
    for (int i = 1; i <= MXR_QUEUE + 2; i++) {
        in[17] = i;
        mxr_set_inputs(&m, in);
    }
    for (int i = 1; i <= MXR_QUEUE; i++) {
        CHECK(m.carried < base + MXR_QUEUE + 2);
        mxr_reply(&m, r);
        send(0, i + 1, true, (i + 1) * 10 * MS);
        CHECK(r[17] == (i < MXR_QUEUE ? i : MXR_QUEUE + 2));
    }
    CHECK(m.handed == base + MXR_QUEUE + 2 && m.carried == m.handed);
}

int main(void)
{
    RUN(the_check_and_the_line);
    RUN(the_counter);
    RUN(the_7_s_and_the_start_flag);
    RUN(standby);
    RUN(standby_taken_away);
    RUN(test_mode);
    RUN(inputs_and_reply);
    RUN(handed_and_carried);
    RUN(one_handed_over_before_the_first_exchange);
    RUN(more_than_the_queue_holds);
    return check_report("mxr");
}
