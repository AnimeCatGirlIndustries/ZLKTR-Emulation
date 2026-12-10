/*
 * Host tests of the panel microcontroller on its link (machine/pnl.c): the reply after a
 * reset, the echo of an accepted frame, a refused or short transfer changing nothing, the
 * write line taken with a frame.
 *
 * Copyright (c) 2026 Colin Jones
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

/* A refused frame (zeros) changes nothing */
static void refused_and_short(void)
{
    uint8_t zeros[PNL_FRAME] = { 0 };
    uint8_t before[PNL_FRAME];

    pnl_reset(&p);
    memcpy(before, p.reply, PNL_FRAME);
    pnl_frame(&p, zeros, sizeof(zeros));
    pnl_frame(&p, zeros, 7);
    CHECK(p.refused == 1 && p.accepted == 0 && !memcmp(p.reply, before, PNL_FRAME));
}

#define US 1000LL
static PnlPort q;

/* One select period from `at`, low for `low_ns`: a good frame of byte 0 `tag`, 20 bytes at
 * 1.5 MHz (5.33 us each) from 2 us in; what came back in `back`. */
static void poll(int64_t at, int64_t low_ns, uint8_t tag, uint8_t back[PNL_FRAME])
{
    uint8_t f[PNL_FRAME] = { 0 };

    f[0] = tag;
    stamp(f);
    pnl_port_select(&q, at);
    for (int i = 0; i < PNL_FRAME; i++) {
        back[i] = pnl_port_byte(&q, &p, at + 2 * US + i * 5333, f[i]);
    }
    pnl_port_release(&q, at + low_ns);
}

static bool all_zero(const uint8_t *b)
{
    for (int i = 0; i < PNL_FRAME; i++) {
        if (b[i]) {
            return false;
        }
    }
    return true;
}

/* From the supply: samples at 120, 240, 360, 480 us, the third arms and the fourth enables;
 * a poll before the fourth is answered with zeros, one after is taken */
static void the_port_arms_on_the_fourth_high_sample(void)
{
    uint8_t b[PNL_FRAME];

    pnl_reset(&p);
    pnl_port_reset(&q, 0);
    poll(300 * US, 150 * US, 1, b);
    CHECK(all_zero(b) && q.missed == 1 && q.unseen == 0 && p.accepted == 0);
    /* its low (150 us from 300) was seen at 360 us: three highs from 480, enabled at 840 */
    poll(800 * US, 150 * US, 2, b);
    CHECK(all_zero(b) && q.missed == 2 && p.accepted == 0);
    poll(2000 * US, 150 * US, 3, b);
    CHECK(!all_zero(b) && p.accepted == 1 && p.reply[0] == 3 && q.missed == 2);
}

/* Polls 2 ms apart with the select low over a sample: every frame taken, each echoed a
 * transfer late */
static void steady_polls_are_all_taken(void)
{
    uint8_t b[PNL_FRAME];

    pnl_reset(&p);
    pnl_port_reset(&q, 0);
    for (int i = 0; i < 50; i++) {
        poll((1 + 2 * i) * 1000 * US, 130 * US, (uint8_t)(i + 1), b);
        if (i > 0) {
            CHECK(b[0] == i && mcu_check_frame(b, PNL_FRAME));
        }
    }
    CHECK(p.accepted == 50 && q.missed == 0 && q.unseen == 0);
}

/* A select low for 100 us that falls between two samples (each 125.5 us or more apart):
 * the port is never re-armed, so the next period is answered with zeros ("unseen"); its own
 * low is seen, and the one after is taken */
static void a_short_select_between_samples_loses_the_next(void)
{
    uint8_t b[PNL_FRAME];
    int64_t after;

    pnl_reset(&p);
    pnl_port_reset(&q, 0);
    poll(1000 * US, 130 * US, 1, b);
    CHECK(p.accepted == 1);
    pnl_port_advance(&q, 3000 * US, false);
    after = q.next_sample + 1 * US;             /* just after a sample */
    poll(after, 100 * US, 2, b);
    CHECK(p.accepted == 2 && q.unseen == 0);
    poll(after + 2000 * US, 150 * US, 3, b);
    CHECK(all_zero(b) && q.unseen == 1 && p.accepted == 2);
    poll(after + 4000 * US, 150 * US, 4, b);
    CHECK(!all_zero(b) && p.accepted == 3 && q.unseen == 1 && q.missed == 0);
}

/* 10,000 polls 2 ms apart with the select low for `low_ns`: how many were unseen */
static uint32_t unseen_of(int64_t low_ns)
{
    uint8_t b[PNL_FRAME];

    pnl_reset(&p);
    pnl_port_reset(&q, 0);
    for (int i = 0; i < 10000; i++) {
        poll((2 + 2 * (int64_t)i) * 1000 * US + (i * 37 % 11) * US, low_ns, (uint8_t)i, b);
    }
    return q.unseen;
}

/* Against the harness's curve (2 ms polls, 10k each): 117 us low 4.9 to 9.3 % unseen; 137 us
 * none; a select longer than the longest interval, 144 us, always seen */
static void unseen_against_the_harness(void)
{
    uint32_t short_select = unseen_of(117 * US);

    CHECK(short_select >= 300 && short_select <= 1200);
    CHECK(unseen_of(127 * US) > 100 && unseen_of(127 * US) < 320);   /* 2.1 %: the draws are independent */
    CHECK(unseen_of(145 * US) == 0);
    CHECK(q.missed == 0);
}

/* 2,000 pairs: a poll, then one `gap_ns` after its select went high: how many were missed */
static uint32_t missed_of(int64_t gap_ns)
{
    uint8_t b[PNL_FRAME];
    int64_t at = 1000 * US;

    pnl_reset(&p);
    pnl_port_reset(&q, 0);
    for (int i = 0; i < 2000; i++) {
        poll(at, 150 * US, 1, b);
        poll(at + 150 * US + gap_ns, 150 * US, 2, b);
        at += 3000 * US + (i * 53 % 17) * US;
    }
    return q.missed;
}

/* Against the harness's re-arm curve: 350 us after the select went high all are missed; four
 * samples of at most 144 us after the last low one, so none past 576 us; between, some */
static void missed_against_the_harness(void)
{
    uint32_t mid = missed_of(500 * US);

    CHECK(missed_of(350 * US) == 2000);
    CHECK(mid > 20 && mid < 1500);
    CHECK(missed_of(580 * US) == 0);
}

/* A period begun under four samples after the last one ended: answered with zeros
 * ("missed") */
static void a_poll_too_soon_is_missed(void)
{
    uint8_t b[PNL_FRAME];

    pnl_reset(&p);
    pnl_port_reset(&q, 0);
    poll(1000 * US, 130 * US, 1, b);
    poll(1400 * US, 130 * US, 2, b);            /* 270 us after the last ended */
    CHECK(all_zero(b) && q.missed == 1 && q.unseen == 0 && p.accepted == 1);
    poll(3000 * US, 130 * US, 3, b);
    CHECK(!all_zero(b) && p.accepted == 2);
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
    RUN(the_port_arms_on_the_fourth_high_sample);
    RUN(steady_polls_are_all_taken);
    RUN(a_short_select_between_samples_loses_the_next);
    RUN(a_poll_too_soon_is_missed);
    RUN(unseen_against_the_harness);
    RUN(missed_against_the_harness);
    RUN(the_write_line);
    return check_report("pnl");
}
