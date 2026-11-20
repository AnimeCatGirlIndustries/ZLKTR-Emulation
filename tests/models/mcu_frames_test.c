/*
 * Host tests of a panel microcontroller's far end (machine/mcu_frames.c): the frame a
 * ready-gated one counts for itself, with what the unit showed of it; the reply a test gives
 * and when it takes effect; held away and let go; a selected one's frames; the capture.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "mcu_frames.h"
#include "check.h"

enum { MIXER_REPLY = 56, MIXER_FRAME = 96, JOG_REPLY = 24, JOG_FRAME = 148, POWER_REPLY = 36, POWER_FRAME = 116 };

static McuFrames m;
static uint8_t store[MCU_CAPTURE_MAX * JOG_FRAME];

/* a reply that is never zero, so a zero byte is not the reply's */
static void reply_of(uint8_t *reply, uint32_t len, uint8_t mark)
{
    for (uint32_t i = 0; i < len; i++) {
        reply[i] = (uint8_t)(mark + i) | 0x80;
    }
}

/* One transfer by the SoC of `len` bytes, sending `fill`: what came back. The line's gap is
 * over before the next transfer, as it is at the driver's pace. Returns frames ended. */
static int transfer(uint8_t *back, uint32_t len, uint8_t fill)
{
    int ended = 0;

    for (uint32_t i = 0; i < len; i++) {
        bool end;

        back[i] = mcu_frames_byte(&m, fill, &end);
        ended += end;
    }
    mcu_frames_gap_over(&m);
    return ended;
}

static bool is_reply(const uint8_t *back, const uint8_t *reply, uint32_t len)
{
    return memcmp(back, reply, len) == 0;
}

static void nothing_is_answered_before_a_reply_is_given(void)
{
    uint8_t back[MIXER_FRAME], reply[MIXER_REPLY], zeros[MIXER_FRAME] = { 0 };

    mcu_frames_init(&m, MIXER_REPLY, MIXER_FRAME, true, store);
    CHECK(!mcu_frames_ready(&m));
    CHECK(transfer(back, MIXER_FRAME, 0x11) == 1 && memcmp(back, zeros, MIXER_FRAME) == 0);
    CHECK(!mcu_frames_ready(&m) && m.frames == 1);
    reply_of(reply, MIXER_REPLY, 1);
    mcu_frames_set_reply(&m, reply);
    CHECK(mcu_frames_ready(&m));
    CHECK(transfer(back, MIXER_FRAME, 0x11) == 1);
    CHECK(is_reply(back, reply, MIXER_REPLY) && memcmp(back + MIXER_REPLY, zeros, MIXER_FRAME - MIXER_REPLY) == 0);
}

/* The whole length clocked, as the driver does: every transfer a good reply, the line away
 * after each and back when the gap is over. */
static void whole_frames_are_all_good(void)
{
    uint8_t back[JOG_FRAME], reply[JOG_REPLY];

    mcu_frames_init(&m, JOG_REPLY, JOG_FRAME, true, store);
    reply_of(reply, JOG_REPLY, 3);
    mcu_frames_set_reply(&m, reply);
    for (int i = 0; i < 50; i++) {
        bool end = false;

        CHECK(mcu_frames_ready(&m));
        for (uint32_t b = 0; b < JOG_FRAME; b++) {
            back[b] = mcu_frames_byte(&m, 0, &end);
            /* asserted while the frame is part sent, away after its last byte */
            CHECK(mcu_frames_ready(&m) == (b + 1 < JOG_FRAME));
        }
        CHECK(end && is_reply(back, reply, JOG_REPLY));
        mcu_frames_gap_over(&m);
    }
    CHECK(m.frames == 50 && m.gap_bytes == 0);
}

/* What the unit showed with the reply's length clocked: the mixer's replies one good in two,
 * the second transfer zeros; a jog's one good in seven. */
static void the_units_ratios_at_the_replys_length(void)
{
    uint8_t back[MIXER_REPLY], reply[MIXER_REPLY], zeros[MIXER_REPLY] = { 0 };
    int good = 0;

    mcu_frames_init(&m, MIXER_REPLY, MIXER_FRAME, true, store);
    reply_of(reply, MIXER_REPLY, 5);
    mcu_frames_set_reply(&m, reply);
    for (int i = 0; i < 200; i++) {
        transfer(back, MIXER_REPLY, 0);
        if (is_reply(back, reply, MIXER_REPLY)) {
            good++;
            CHECK(i % 2 == 0);
        } else {
            /* the frame's last 40 bytes and 16 past its end: all zeros */
            CHECK(memcmp(back, zeros, MIXER_REPLY) == 0);
        }
    }
    CHECK(good == 100);
    CHECK(m.frames == 100 && m.gap_bytes == 100 * (2 * MIXER_REPLY - MIXER_FRAME));

    mcu_frames_init(&m, JOG_REPLY, JOG_FRAME, true, store);
    reply_of(reply, JOG_REPLY, 7);
    mcu_frames_set_reply(&m, reply);
    good = 0;
    for (int i = 0; i < 700; i++) {
        transfer(back, JOG_REPLY, 0);
        if (is_reply(back, reply, JOG_REPLY)) {
            good++;
            CHECK(i % 7 == 0);
        }
    }
    CHECK(good == 100 && m.frames == 100);
}

/* A reply given while a frame is under way is the next frame's: never half of each. */
static void a_new_reply_waits_for_the_frames_end(void)
{
    uint8_t back[MIXER_FRAME], old[MIXER_REPLY], new[MIXER_REPLY];

    mcu_frames_init(&m, MIXER_REPLY, MIXER_FRAME, true, store);
    reply_of(old, MIXER_REPLY, 1);
    reply_of(new, MIXER_REPLY, 100);
    mcu_frames_set_reply(&m, old);
    for (uint32_t b = 0; b < 20; b++) {
        bool end;

        back[b] = mcu_frames_byte(&m, 0, &end);
    }
    mcu_frames_set_reply(&m, new);
    for (uint32_t b = 20; b < MIXER_FRAME; b++) {
        bool end;

        back[b] = mcu_frames_byte(&m, 0, &end);
    }
    CHECK(is_reply(back, old, MIXER_REPLY));
    mcu_frames_gap_over(&m);
    CHECK(transfer(back, MIXER_FRAME, 0) == 1 && is_reply(back, new, MIXER_REPLY));
    /* given between frames, it is the next one's at once; the last given is the one */
    mcu_frames_set_reply(&m, old);
    mcu_frames_set_reply(&m, new);
    mcu_frames_set_reply(&m, old);
    CHECK(transfer(back, MIXER_FRAME, 0) == 1 && is_reply(back, old, MIXER_REPLY));
}

static void held_away_and_let_go(void)
{
    uint8_t back[MIXER_FRAME], reply[MIXER_REPLY], zeros[MIXER_FRAME] = { 0 };

    mcu_frames_init(&m, MIXER_REPLY, MIXER_FRAME, true, store);
    reply_of(reply, MIXER_REPLY, 9);
    mcu_frames_set_reply(&m, reply);
    /* held away part way through a frame */
    transfer(back, 30, 0);
    mcu_frames_set_answering(&m, false);
    CHECK(!mcu_frames_ready(&m));
    transfer(back, 10, 0);
    CHECK(memcmp(back, zeros, 10) == 0);
    /* let go, it begins a frame afresh: the reply from its first byte */
    mcu_frames_set_answering(&m, true);
    CHECK(mcu_frames_ready(&m));
    CHECK(transfer(back, MIXER_FRAME, 0) == 1 && is_reply(back, reply, MIXER_REPLY));
    /* held away before any reply, a reply given does not bring the line */
    mcu_frames_init(&m, MIXER_REPLY, MIXER_FRAME, true, store);
    mcu_frames_set_answering(&m, false);
    mcu_frames_set_reply(&m, reply);
    CHECK(!mcu_frames_ready(&m));
    mcu_frames_set_answering(&m, true);
    CHECK(mcu_frames_ready(&m));
}

/* A reset of the SoC drops the frame under way and keeps the microcontroller's reply. */
static void a_reset_keeps_the_reply(void)
{
    uint8_t back[MIXER_FRAME], reply[MIXER_REPLY];

    mcu_frames_init(&m, MIXER_REPLY, MIXER_FRAME, true, store);
    reply_of(reply, MIXER_REPLY, 2);
    mcu_frames_set_reply(&m, reply);
    transfer(back, 17, 0);
    mcu_frames_reset(&m);
    CHECK(mcu_frames_ready(&m));
    CHECK(transfer(back, MIXER_FRAME, 0) == 1 && is_reply(back, reply, MIXER_REPLY));
    /* reset in the gap: the line is back */
    for (uint32_t b = 0; b < MIXER_FRAME; b++) {
        bool end;

        mcu_frames_byte(&m, 0, &end);
    }
    CHECK(!mcu_frames_ready(&m));
    mcu_frames_reset(&m);
    CHECK(mcu_frames_ready(&m));
}

/* A selected one (power, panel): its frame is its select, whatever is clocked; it has no line. */
static void a_selected_one_begins_at_every_select(void)
{
    uint8_t reply[POWER_REPLY], zeros[POWER_FRAME] = { 0 };
    bool end;

    mcu_frames_init(&m, POWER_REPLY, POWER_FRAME, false, store);
    reply_of(reply, POWER_REPLY, 4);
    mcu_frames_set_reply(&m, reply);
    CHECK(!mcu_frames_ready(&m));
    for (int period = 0; period < 3; period++) {
        uint32_t len = period == 1 ? 40 : POWER_FRAME;      /* a short period in the middle */

        CHECK(!mcu_frames_select(&m, true));
        for (uint32_t b = 0; b < len; b++) {
            uint8_t miso = mcu_frames_byte(&m, (uint8_t)(b + period), &end);

            CHECK(!end && miso == (b < POWER_REPLY ? reply[b] : 0));
        }
        CHECK(mcu_frames_select(&m, false));
        CHECK(m.in[0] == period && m.in[len - 1] == (uint8_t)(len - 1 + period));
        CHECK(memcmp(m.in + len, zeros, POWER_FRAME - len) == 0);
    }
    CHECK(m.frames == 3);
    /* a select with nothing clocked is no frame */
    mcu_frames_select(&m, true);
    CHECK(!mcu_frames_select(&m, false) && m.frames == 3);
    /* a reply given during a select is the next select's */
    mcu_frames_select(&m, true);
    mcu_frames_byte(&m, 0, &end);
    reply[0] ^= 0x40;
    mcu_frames_set_reply(&m, reply);
    CHECK(mcu_frames_byte(&m, 0, &end) == reply[1]);
    mcu_frames_select(&m, false);
    mcu_frames_select(&m, true);
    CHECK(mcu_frames_byte(&m, 0, &end) == reply[0]);
    mcu_frames_select(&m, false);
}

/* The capture: the next n frames the SoC sent, each whole, in order, repeats and all; none
 * before it is armed, none after its n; kept until taken. */
static void a_capture_keeps_the_frames_asked_for(void)
{
    uint8_t back[JOG_FRAME], reply[JOG_REPLY];
    const uint8_t *kept;

    mcu_frames_init(&m, JOG_REPLY, JOG_FRAME, true, store);
    reply_of(reply, JOG_REPLY, 6);
    mcu_frames_set_reply(&m, reply);
    transfer(back, JOG_FRAME, 0xaa);
    CHECK(mcu_frames_kept(&m) == NULL);
    CHECK(mcu_frames_capture(&m, 2000));
    /* 2,000 frames of a counter, with every tenth sent twice, then more than was asked for */
    for (int i = 0; i < 2100; i++) {
        int n = i - i / 10;

        for (uint32_t b = 0; b < JOG_FRAME; b++) {
            bool end;

            mcu_frames_byte(&m, b == 0 ? (uint8_t)n : b == 1 ? (uint8_t)(n >> 8) : (uint8_t)b, &end);
        }
        mcu_frames_gap_over(&m);
    }
    CHECK(m.kept == 2000 && m.capture_left == 0 && m.frames == 2101);
    for (int i = 0; i < 2000; i++) {
        int n = i - i / 10;

        kept = mcu_frames_kept(&m);
        CHECK(kept && kept[0] == (uint8_t)n && kept[1] == (uint8_t)(n >> 8) && kept[JOG_FRAME - 1] == JOG_FRAME - 1);
        mcu_frames_take(&m);
    }
    CHECK(mcu_frames_kept(&m) == NULL);
    mcu_frames_take(&m);
    CHECK(m.taken == 2000);
    /* a new capture drops what the last one kept and was not taken; more than the most is the most */
    mcu_frames_capture(&m, 3);
    transfer(back, JOG_FRAME, 1);
    mcu_frames_capture(&m, MCU_CAPTURE_MAX + 5);
    CHECK(mcu_frames_kept(&m) == NULL && m.capture_left == MCU_CAPTURE_MAX);
    /* a frame the SoC clocks short is kept when the microcontroller's frame ends, as it counts it */
    mcu_frames_capture(&m, 1);
    transfer(back, 100, 0x31);
    CHECK(mcu_frames_kept(&m) == NULL);
    transfer(back, 100, 0x32);
    kept = mcu_frames_kept(&m);
    CHECK(kept && kept[0] == 0x31 && kept[99] == 0x31 && kept[100] == 0x32 && kept[JOG_FRAME - 1] == 0x32);
    /* no store, no capture */
    mcu_frames_init(&m, JOG_REPLY, JOG_FRAME, true, NULL);
    CHECK(!mcu_frames_capture(&m, 1) && mcu_frames_kept(&m) == NULL);
    transfer(back, JOG_FRAME, 0);
    CHECK(m.frames == 1);
}

int main(void)
{
    RUN(nothing_is_answered_before_a_reply_is_given);
    RUN(whole_frames_are_all_good);
    RUN(the_units_ratios_at_the_replys_length);
    RUN(a_new_reply_waits_for_the_frames_end);
    RUN(held_away_and_let_go);
    RUN(a_reset_keeps_the_reply);
    RUN(a_selected_one_begins_at_every_select);
    RUN(a_capture_keeps_the_frames_asked_for);
    return check_report("mcu_frames");
}
