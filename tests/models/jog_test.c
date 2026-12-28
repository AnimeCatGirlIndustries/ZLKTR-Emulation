/*
 * Host tests of a jog microcontroller on its link (machine/jog.c): the 6 s before it arms,
 * the check and the 2 ms, the reply's two-transfer lag and its echoes, the version's order,
 * standby and test, the inputs, the lights.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include "jog.h"
#include "mcu_check.h"
#include "check.h"

#define MS JOG_MS
static Jog j;
static uint8_t f[JOG_FRAME];
static uint8_t r[JOG_FRAME];

static void frame(uint8_t h0, uint8_t h5, uint8_t h6, uint8_t h7, bool good)
{
    uint16_t crc;

    memset(f, 0, sizeof(f));
    f[0] = h0, f[1] = 0x03, f[5] = h5, f[6] = h6, f[7] = h7;
    crc = mcu_check_crc(f, JOG_CHECKED);
    f[144] = crc >> 8, f[145] = (crc & 0xff) ^ (good ? 0 : 1);
}

/* 6 s from its start with the line high; then ready, high only for the processing */
static void the_6_s_and_the_line(void)
{
    jog_reset(&j, 0, JOG_START_NS);
    CHECK(!jog_ready(&j, 0) && jog_next(&j, 0) == JOG_START_NS && jog_ready(&j, JOG_START_NS));
    frame(0, 0, 0, 0, true);
    jog_frame(&j, f, JOG_START_NS + 1);
    CHECK(!jog_ready(&j, JOG_START_NS + 1) && jog_ready(&j, JOG_START_NS + 1 + JOG_BUSY_NS));
    frame(0, 0, 0, 0, false);
    jog_frame(&j, f, 7000 * MS);
    CHECK(j.refused == 1 && !jog_ready(&j, 7001 * MS) && jog_ready(&j, 7002 * MS));
}

/* The first reply: the version reversed; then frame N's reply in transfer N+2 */
static void the_lag_and_the_version(void)
{
    jog_reset(&j, 0, 0);
    jog_reply(&j, r);
    CHECK(r[16] == 0x08 && r[17] == 0x04 && r[2] == 0x44 && r[10] == 0xff && r[11] == 0xff && mcu_check_frame(r, JOG_REPLY));
    frame(0x80, 0, 0, 0, true);         /* frame 1: standby */
    jog_frame(&j, f, 1 * MS);
    jog_reply(&j, r);                   /* transfer 2: still the start's */
    CHECK(!(r[0] & 0x80) && r[16] == 0x08);
    frame(0x00, 0, 0, 0, true);         /* frame 2 */
    jog_frame(&j, f, 2 * MS);
    jog_reply(&j, r);                   /* transfer 3: frame 1's */
    CHECK((r[0] & 0x80) && r[16] == 0x04 && r[17] == 0x08 && r[10] == 0xff && r[11] == 0xff && mcu_check_frame(r, JOG_REPLY));
    frame(0x00, 0, 0, 0, true);
    jog_frame(&j, f, 3 * MS);
    jog_reply(&j, r);                   /* transfer 4: frame 2's, without standby */
    CHECK(!(r[0] & 0x80));
    /* a refused frame builds nothing: the old reply again */
    frame(0x80, 0, 0, 0, false);
    jog_frame(&j, f, 4 * MS);
    jog_reply(&j, r);
    CHECK(!(r[0] & 0x80));
}

/* The inputs: a far end's replies, one a frame, the last standing */
static void the_inputs(void)
{
    uint8_t a[JOG_REPLY_CHECKED] = { 0 }, b[JOG_REPLY_CHECKED] = { 0 };

    jog_reset(&j, 0, 0);
    a[4] = 0x81, a[8] = 0x12, a[9] = 0x34, a[13] = 0x77;    /* bit 0 only at 4; 13 is never written */
    b[8] = 0x12, b[9] = 0x35;
    jog_set_inputs(&j, a);
    jog_set_inputs(&j, b);
    frame(0, 0, 0, 0, true);
    jog_frame(&j, f, 1 * MS);
    frame(0, 0, 0, 0, true);
    jog_frame(&j, f, 2 * MS);
    jog_reply(&j, r);
    CHECK(r[4] == 1 && r[8] == 0x12 && r[9] == 0x34 && r[13] == 0 && r[2] == 0x44 && r[16] == 4 && r[17] == 8);
    frame(0, 0, 0, 0, true);
    jog_frame(&j, f, 3 * MS);
    jog_reply(&j, r);
    CHECK(r[4] == 0 && r[9] == 0x35);
    frame(0, 0, 0, 0, true);
    jog_frame(&j, f, 4 * MS);
    jog_reply(&j, r);
    CHECK(r[9] == 0x35);
}

/* Test mode: reply 0 bit 4, 1 the number */
static void test_mode(void)
{
    jog_reset(&j, 0, 0);
    frame(0x10, 0, 0, 0, true);
    jog_frame(&j, f, 1 * MS);
    jog_frame(&j, f, 2 * MS);
    jog_reply(&j, r);
    CHECK((r[0] & 0x10) && (r[1] & 7) == 3);
    /* not with the standby request; gone with the request */
    frame(0x90, 0, 0, 0, true);
    jog_frame(&j, f, 3 * MS);
    CHECK(!j.test);
    frame(0x00, 0, 0, 0, true);
    jog_frame(&j, f, 4 * MS);
    CHECK(!j.test);
}

/* The header's lights, ring and backlight; standby turns them off, the display stays dark */
static void the_lights(void)
{
    jog_reset(&j, 0, 0);
    CHECK(jog_backlight(&j) == 5 && !j.standby);
    frame(0x00, 0x35, 0x05, 0x81, true);
    jog_frame(&j, f, 1 * MS);
    CHECK(jog_lights(&j) == 0x05 && jog_ring(&j) && jog_backlight(&j) == 4);
    frame(0x00, 0x30, 0x05, 0x01, true);
    jog_frame(&j, f, 2 * MS);
    CHECK(!jog_ring(&j) && jog_backlight(&j) == 0);
    frame(0x80, 0x35, 0x0f, 0x81, true);
    jog_frame(&j, f, 3 * MS);
    CHECK(jog_lights(&j) == 0 && !jog_ring(&j) && jog_backlight(&j) == 0 && j.standby);
    frame(0x00, 0x35, 0x0f, 0x81, true);
    jog_frame(&j, f, 4 * MS);
    CHECK(jog_lights(&j) == 0x0f && jog_ring(&j) && jog_backlight(&j) == 0 && j.standby);
    /* only its reset brings the display back */
    jog_reset(&j, 5 * MS, 0);
    CHECK(!j.standby);
}

/* Each reply handed over is counted, and counted again once a whole transfer had it: built
 * after one accepted frame, sent two transfers later. */
static void handed_and_carried(void)
{
    uint8_t in[JOG_REPLY_CHECKED] = { 0 };
    uint32_t base = j.handed;           /* the tests before this one's */

    jog_reset(&j, 0, 0);
    CHECK(j.handed == base && j.carried == base);
    in[4] = 1;
    jog_set_inputs(&j, in);
    in[4] = 0;
    jog_set_inputs(&j, in);
    CHECK(j.handed == base + 2 && j.carried == base);
    for (int i = 1; i <= 5; i++) {
        /* the third's frame fails its check: its reply went all the same, and goes again */
        static const uint8_t key[] = { 0, 0, 1, 1, 0 };
        static const uint32_t carried[] = { 0, 0, 1, 1, 2 };

        jog_reply(&j, r);
        CHECK((r[4] & 1) == key[i - 1]);
        CHECK(j.carried == base + (i == 1 ? 0 : carried[i - 2]));      /* the transfer has only begun */
        frame(0, 0, 0, 0, i != 3);
        jog_frame(&j, f, i * 10 * MS);
        CHECK(j.carried == base + carried[i - 1]);
    }
    /* the supply's return drops what waited; the counts never go back, and it counts as past */
    jog_set_inputs(&j, in);
    CHECK(j.handed == base + 3 && j.carried == base + 2);
    jog_reset(&j, 100 * MS, 0);
    CHECK(j.handed == base + 3 && j.carried == base + 3);
    for (int i = 0; i < 4; i++) {       /* and nothing more is past while nothing is handed over */
        jog_reply(&j, r);
        frame(0, 0, 0, 0, true);
        jog_frame(&j, f, (110 + i * 10) * MS);
        CHECK(j.carried == base + 3);
    }
}

int main(void)
{
    RUN(the_6_s_and_the_line);
    RUN(the_lag_and_the_version);
    RUN(the_inputs);
    RUN(test_mode);
    RUN(the_lights);
    RUN(handed_and_carried);
    return check_report("jog");
}
