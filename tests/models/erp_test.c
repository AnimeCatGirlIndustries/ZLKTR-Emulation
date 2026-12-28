/*
 * Host tests of the power controller's firmware on its link (machine/erp.c), row by row of
 * erp.h: the check, the mute line from the start, the unmute after the 10 s timer and its
 * 2000 ms, the power-off command and its 310 ms, the switch's 100 s, the latch, the update
 * fault, the supply back, and the reply.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include "erp.h"
#include "mcu_check.h"
#include "check.h"

#define S (1000 * ERP_MS)

static Erp e;
static uint8_t f[ERP_FRAME];

/* A frame from the SoC with byte 109 and byte 111 as given, its check good or not. */
static void frame(uint8_t unmute, uint8_t command, bool good)
{
    uint16_t crc;

    memset(f, 0, sizeof(f));
    f[3] = 0x42;    /* something besides the two fields */
    f[ERP_UNMUTE_AT] = unmute;
    f[ERP_COMMAND_AT] = command;
    crc = mcu_check_crc(f, ERP_CHECKED);
    f[ERP_CHECKED] = crc >> 8;
    f[ERP_CHECKED + 1] = (crc & 0xff) ^ (good ? 0 : 1);
}

static void send(uint8_t unmute, uint8_t command, bool good, int64_t now)
{
    frame(unmute, command, good);
    erp_frame(&e, f, sizeof(f), now);
}

/* Muted from the start; only a good frame counts; all zeros is refused. */
static void muted_from_the_start_and_only_good_frames_count(void)
{
    uint8_t zeros[ERP_FRAME] = { 0 };

    erp_init(&e, 0, 0);
    CHECK(!e.line_high && e.supply && e.state == ERP_RUNNING_MUTED);
    erp_frame(&e, zeros, sizeof(zeros), 1);
    send(1, 0, false, 2);
    CHECK(e.count[ERP_COUNT_REFUSED] == 2 && e.count[ERP_COUNT_ACCEPTED] == 0 && !e.have_last && !e.asked);
    send(0, 0, true, 3);
    CHECK(e.count[ERP_COUNT_ACCEPTED] == 1 && e.have_last && e.last[3] == 0x42);
    /* bytes 114 and 115 are not read */
    frame(0, 0, true);
    f[114] = 0xaa;
    erp_frame(&e, f, sizeof(f), 4);
    CHECK(e.count[ERP_COUNT_ACCEPTED] == 2);
}

/* The timer out (a deck's case): byte 109 bit 0 set, 2000 ms, the line high; nothing lowers it
 * but 0x53. */
static void the_unmute_waits_2000_ms(void)
{
    erp_init(&e, 0, 0);
    send(1, 0, true, 1 * S);
    CHECK(e.state == ERP_UNMUTING && !e.line_high && erp_next(&e) == 3 * S);
    erp_advance(&e, 3 * S - 1);
    CHECK(!e.line_high);
    erp_advance(&e, 3 * S);
    CHECK(e.line_high && e.state == ERP_RUNNING && e.count[ERP_COUNT_RELEASES] == 1);
    CHECK(e.log_len == 1 && e.log[0].ns == 3 * S && e.log[0].high);
    /* bit 0 cleared, a refused frame, silence, the switch off for a while: still high */
    send(0, 0, true, 4 * S);
    send(0, ERP_POWER_OFF, false, 5 * S);
    erp_advance(&e, 60 * S);
    CHECK(e.line_high && e.supply && erp_next(&e) == ERP_NEVER);
    erp_set_switch(&e, false, 61 * S);
    erp_advance(&e, 160 * S);
    CHECK(e.line_high && e.supply);
}

/* While muted, byte 109 bit 0 of each accepted frame sets or clears the request; once the
 * release is pending it is no longer read. */
static void byte_109_is_read_while_muted(void)
{
    erp_init(&e, 0, ERP_HOLD_NS);
    send(1, 0, true, 1 * S);
    send(0, 0, true, 2 * S);
    erp_advance(&e, 12 * S);
    CHECK(e.state == ERP_RUNNING_MUTED && !e.line_high);
    send(1, 0, true, 13 * S);
    CHECK(e.state == ERP_UNMUTING);
    send(0, 0, true, 14 * S);
    erp_advance(&e, 15 * S);
    CHECK(e.line_high && e.state == ERP_RUNNING);
}

/* The 10 s timer not yet out: the request is kept and its 2000 ms start a main-loop step after the timer's end (the firmware harness, runs c6_wait and c5_on) */
static void the_10_s_timer_holds_the_unmute(void)
{
    erp_init(&e, 0, ERP_HOLD_NS);
    send(1, 0, true, 1 * S);
    CHECK(e.state == ERP_RUNNING_MUTED && e.asked && erp_next(&e) == 10 * S);
    erp_advance(&e, 11 * S);
    CHECK(e.state == ERP_UNMUTING && e.unmute_at == 10 * S + ERP_STEP_NS + ERP_UNMUTE_NS && !e.line_high);
    erp_advance(&e, 10 * S + ERP_STEP_NS + ERP_UNMUTE_NS);
    CHECK(e.line_high);
}

/* 0x53: the line low 8 ms later, the supply off 310 ms after that, whatever the switch says. */
static void power_off_with_the_switch_on_or_off(void)
{
    for (int sw = 0; sw < 2; sw++) {
        erp_init(&e, 0, 0);
        send(1, 0, true, 1 * S);
        erp_advance(&e, 3 * S);
        erp_set_switch(&e, sw, 4 * S);
        send(1, ERP_POWER_OFF, true, 5 * S);
        CHECK(e.line_high && e.supply && e.state == ERP_POWERING_OFF && erp_next(&e) == 5 * S + ERP_MUTE_NS);
        erp_advance(&e, 5 * S + ERP_MUTE_NS);
        CHECK(!e.line_high && e.count[ERP_COUNT_CLOSINGS] == 1);
        CHECK(erp_next(&e) == 5 * S + ERP_MUTE_NS + ERP_OFF_NS);
        erp_advance(&e, 5 * S + ERP_MUTE_NS + ERP_OFF_NS - 1);
        CHECK(e.supply);
        erp_advance(&e, 5 * S + ERP_MUTE_NS + ERP_OFF_NS);
        CHECK(!e.supply && e.state == ERP_STANDBY && erp_next(&e) == ERP_NEVER);
        /* in standby no frame does anything */
        send(0, 0, true, 6 * S);
        CHECK(e.count[ERP_COUNT_ACCEPTED] == 2);
    }
    /* 0x53 while still muted: the same */
    erp_init(&e, 0, 0);
    send(0, ERP_POWER_OFF, true, 1 * S);
    erp_advance(&e, 2 * S);
    CHECK(!e.supply && e.count[ERP_COUNT_CLOSINGS] == 0);
}

/* The switch off for 100 s with no 0x53: the supply off; on again in time, nothing. */
static void the_switch_off_for_100_s(void)
{
    erp_init(&e, 0, 0);
    send(1, 0, true, 1 * S);
    erp_advance(&e, 3 * S);
    erp_advance(&e, 200 * S);
    CHECK(e.supply && e.line_high);
    erp_set_switch(&e, false, 210 * S);
    CHECK(erp_next(&e) == 310 * S);
    erp_advance(&e, 310 * S);
    CHECK(e.supply && !e.line_high && e.state == ERP_POWERING_OFF);
    erp_advance(&e, 310 * S + ERP_OFF_NS);
    CHECK(!e.supply && e.state == ERP_STANDBY && !e.restart);
    /* off before any whole transfer: the run ends at once; a refused frame counts as one,
     * a short transfer does not */
    erp_init(&e, 0, 0);
    frame(0, 0, true);
    erp_frame(&e, f, 40, 1 * S);
    erp_set_switch(&e, false, 2 * S);
    CHECK(e.state == ERP_POWERING_OFF);
    erp_init(&e, 0, 0);
    send(0, 0, false, 1 * S);
    erp_set_switch(&e, false, 2 * S);
    CHECK(e.state == ERP_RUNNING_MUTED && e.switch_off_at == 2 * S + ERP_SWITCH_OFF_NS);
    /* back on during the 100 s: the run ends, to start again */
    erp_init(&e, 0, 0);
    send(0, 0, true, 1 * S);
    erp_set_switch(&e, false, 2 * S);
    erp_set_switch(&e, true, 50 * S);
    CHECK(e.state == ERP_POWERING_OFF && e.restart && erp_next(&e) == 50 * S + ERP_MUTE_NS + ERP_OFF_NS);
    erp_advance(&e, 50 * S + ERP_MUTE_NS + ERP_OFF_NS);
    CHECK(!e.supply && e.restart);
    erp_power_up(&e, 51 * S);
    CHECK(e.supply && !e.restart && e.state == ERP_RUNNING_MUTED);
}

/* Byte 111 latched while the latch is 0: another value blocks 0x53 after it. */
static void the_latch_blocks_after_another_value(void)
{
    erp_init(&e, 0, 0);
    send(0, 0x11, true, 1 * S);
    send(0, ERP_POWER_OFF, true, 2 * S);
    erp_advance(&e, 10 * S);
    CHECK(e.supply && e.latch == 0x11 && e.count[ERP_COUNT_BLOCKED] == 1 && e.fault);
    /* the firmware update asked: counted as a fault */
    frame(0, 0, true);
    f[ERP_UPDATE_AT] = ERP_UPDATE;
    {
        uint16_t crc = mcu_check_crc(f, ERP_CHECKED);

        f[ERP_CHECKED] = crc >> 8, f[ERP_CHECKED + 1] = crc & 0xff;
    }
    erp_frame(&e, f, sizeof(f), 11 * S);
    CHECK(e.count[ERP_COUNT_UPDATES] == 1);
}

/* The supply back after standby: muted, the first frame not taken, the 10 s timer from 0.44 s
 * after the reset's release, the latch clear; the earliest release about 12.44 s on. */
static void the_supply_back(void)
{
    erp_init(&e, 0, 0);
    send(1, ERP_POWER_OFF, true, 1 * S);
    erp_advance(&e, 2 * S);
    CHECK(!e.supply);
    erp_power_up(&e, 5 * S);
    CHECK(e.supply && e.state == ERP_RUNNING_MUTED && !e.line_high && e.latch == 0);
    CHECK(e.hold_until == 5 * S + ERP_ARM_NS + ERP_HOLD_NS && e.deaf);
    send(1, 0, true, 5 * S + 1);
    CHECK(!e.deaf && e.count[ERP_COUNT_ACCEPTED] == 1 && !e.asked);
    send(1, 0, true, 6 * S);
    erp_advance(&e, 5 * S + ERP_ARM_NS + ERP_HOLD_NS);
    CHECK(!e.line_high && e.state == ERP_UNMUTING);
    erp_advance(&e, 5 * S + ERP_ARM_NS + ERP_HOLD_NS + ERP_STEP_NS + ERP_UNMUTE_NS);
    CHECK(e.line_high);
    send(1, ERP_POWER_OFF, true, 18 * S);
    CHECK(e.state == ERP_POWERING_OFF);
}

/* In standby after a power-down with the switch on, the second key starts it again; with the
 * switch off the key is ignored and the switch going on starts it again. */
static void woken_from_standby(void)
{
    erp_init(&e, 0, 0);
    send(0, ERP_POWER_OFF, true, 1 * S);
    erp_advance(&e, 2 * S);
    CHECK(!e.supply && !e.restart);
    erp_set_key(&e, true);
    CHECK(e.restart);
    erp_init(&e, 0, 0);
    send(0, ERP_POWER_OFF, true, 1 * S);
    erp_advance(&e, 2 * S);
    erp_set_switch(&e, false, 3 * S);
    erp_set_key(&e, true);
    CHECK(!e.restart);
    erp_set_key(&e, false);
    erp_set_switch(&e, true, 4 * S);
    CHECK(e.restart);
}

/* Ending, and in the update, the link is off: nothing taken, the reply zeros; 26, 30, 31 zero */
static void the_link_off(void)
{
    uint8_t r[ERP_REPLY], in[ERP_INPUTS];

    erp_init(&e, 0, 0);
    memset(in, 0xee, sizeof(in));
    in[27] = 1;
    erp_set_inputs(&e, in, 0);
    erp_reply(&e, r);
    CHECK(r[26] == 0 && r[30] == 0 && r[31] == 0 && r[2] == 0xee && mcu_check_frame(r, ERP_REPLY));
    send(0, ERP_POWER_OFF, true, 1 * S);
    erp_reply(&e, r);
    CHECK(e.state == ERP_POWERING_OFF && r[27] == 0 && r[32] == 0);
    send(0, 0, true, 1 * S + 1);
    CHECK(e.count[ERP_COUNT_ACCEPTED] == 1);
    /* the update: the link off for good, flagged */
    erp_init(&e, 0, 0);
    frame(0, 0, true);
    f[ERP_UPDATE_AT] = ERP_UPDATE;
    {
        uint16_t crc = mcu_check_crc(f, ERP_CHECKED);

        f[ERP_CHECKED] = crc >> 8, f[ERP_CHECKED + 1] = crc & 0xff;
    }
    erp_frame(&e, f, sizeof(f), 1 * S);
    erp_reply(&e, r);
    CHECK(e.state == ERP_UPDATING && e.fault && r[27] == 0 && !erp_standby_light(&e));
    send(0, ERP_POWER_OFF, true, 2 * S);
    CHECK(e.state == ERP_UPDATING && e.supply);
}

/* A test's start in another state; the light blocks told dark when all zero. */
static void placed_and_lights_dark(void)
{
    erp_init(&e, 0, ERP_HOLD_NS);
    erp_place(&e, ERP_RUNNING, 0);
    CHECK(e.line_high && e.state == ERP_RUNNING && e.hold_until == 0 && !erp_lights_dark(&e));
    send(0, 0, true, 1 * S);
    CHECK(!erp_lights_dark(&e));    /* byte 3 lit */
    f[3] = 0;
    {
        uint16_t crc = mcu_check_crc(f, ERP_CHECKED);

        f[ERP_CHECKED] = crc >> 8, f[ERP_CHECKED + 1] = crc & 0xff;
    }
    erp_frame(&e, f, sizeof(f), 1 * S);
    CHECK(erp_lights_dark(&e));
    f[50] = 1;
    {
        uint16_t crc = mcu_check_crc(f, ERP_CHECKED);

        f[ERP_CHECKED] = crc >> 8, f[ERP_CHECKED + 1] = crc & 0xff;
    }
    erp_frame(&e, f, sizeof(f), 2 * S);
    CHECK(!erp_lights_dark(&e) && e.line_high);
    erp_place(&e, ERP_STANDBY, 3 * S);
    CHECK(!e.supply && !e.line_high);
    erp_place(&e, ERP_RUNNING_MUTED, 4 * S);
    CHECK(e.supply && !e.line_high && e.hold_until == 4 * S);
}

/* The standby light and the mode: from the last accepted frame while the supply is on; in
 * standby with the switch on the controller lights it. */
static void the_standby_light_and_mode(void)
{
    erp_init(&e, 0, 0);
    CHECK(!erp_standby_light(&e) && erp_mode(&e) == 0);
    frame(0, 0, true);
    f[ERP_STANDBY_LIGHT_AT] = 1;
    f[ERP_MODE_AT] = 2;
    {
        uint16_t crc = mcu_check_crc(f, ERP_CHECKED);

        f[ERP_CHECKED] = crc >> 8, f[ERP_CHECKED + 1] = crc & 0xff;
    }
    erp_frame(&e, f, sizeof(f), 1 * S);
    CHECK(erp_standby_light(&e) && erp_mode(&e) == 2);
    send(0, ERP_POWER_OFF, true, 2 * S);
    erp_advance(&e, 3 * S);
    CHECK(!e.supply && erp_standby_light(&e));
    erp_set_switch(&e, false, 4 * S);
    CHECK(!erp_standby_light(&e));
}

/* The reply: the switch at 27, the key at 24, 01 00 at 28, the check over 0 to 31. */
static void the_reply(void)
{
    uint8_t r[ERP_REPLY];

    erp_init(&e, 0, 0);
    erp_reply(&e, r);
    CHECK(r[27] == 1 && r[24] == 0 && r[28] == 1 && r[29] == 0 && mcu_check_frame(r, ERP_REPLY));
    send(0, 0, true, 0);
    erp_set_switch(&e, false, 1);
    erp_set_key(&e, true);
    erp_reply(&e, r);
    CHECK(r[27] == 0 && r[24] == 1 && mcu_check_frame(r, ERP_REPLY));
    /* every input stood at once: a slider's analogue word and key bits pass to the reply;
     * the switch and the key are taken from their bits */
    {
        uint8_t in[ERP_INPUTS] = { 0 };

        in[2] = 0x12, in[3] = 0x34, in[7] = 0x80, in[27] = 1;
        erp_init(&e, 0, 0);
        erp_set_inputs(&e, in, 2);
        erp_reply(&e, r);
        CHECK(r[2] == 0x12 && r[3] == 0x34 && r[7] == 0x80 && r[27] == 1 && r[24] == 0 && e.power_switch && !e.key);
        CHECK(r[28] == 1 && r[29] == 0 && mcu_check_frame(r, ERP_REPLY));
    }
}

/* Each reply handed over is counted, and counted again once a transfer that began after it
 * has clocked all of it: the newest stands at once, so one may never have been sent. */
static void handed_and_carried(void)
{
    uint8_t in[ERP_INPUTS] = { 0 };

    erp_init(&e, 0, 0);
    in[27] = 1;
    erp_select(&e);
    erp_set_inputs(&e, in, 1);          /* handed over inside a transfer: not that one's */
    CHECK(e.handed == 1 && e.carried == 0);
    send(0, 0, true, 2);
    CHECK(e.carried == 0);
    erp_select(&e);
    CHECK(e.carried == 0);
    erp_frame(&e, f, ERP_REPLY - 1, 3); /* cut short: not all of the reply */
    CHECK(e.carried == 0);
    erp_select(&e);
    send(0, 0, false, 4);               /* a frame that fails its check: the reply went all the same */
    CHECK(e.carried == 1);
    /* the reply's own length is a whole reply, the frame's or not */
    erp_set_inputs(&e, in, 5);
    erp_select(&e);
    erp_frame(&e, f, ERP_REPLY, 6);
    CHECK(e.handed == 2 && e.carried == 2);
    /* the inputs stand over the supply's return, and so do the counts */
    erp_set_inputs(&e, in, 7);
    erp_power_up(&e, 8);
    CHECK(e.handed == 3 && e.carried == 2);
    erp_select(&e);
    send(0, 0, true, 9);
    CHECK(e.carried == 3);
}

/* With the link off, ending or in the update, the reply is zeros: nothing handed over is past */
static void nothing_is_carried_while_the_link_is_off(void)
{
    uint8_t in[ERP_INPUTS] = { 0 }, r[ERP_REPLY];

    in[27] = 1;
    for (int update = 0; update <= 1; update++) {
        erp_init(&e, 0, 0);
        if (update) {
            e.state = ERP_UPDATING;
        } else {
            erp_select(&e);
            send(0, ERP_POWER_OFF, true, 1);
            CHECK(e.state == ERP_POWERING_OFF);
        }
        erp_set_inputs(&e, in, 2);
        erp_select(&e);
        erp_reply(&e, r);
        send(0, 0, true, 3);
        CHECK(r[27] == 0 && e.handed == 1 && e.carried == 0);
    }
    /* the supply back: they are sent, and then past */
    erp_power_up(&e, 4);
    erp_select(&e);
    erp_reply(&e, r);
    send(0, 0, true, 5);
    CHECK(r[27] == 1 && e.carried == 1);
}

/* The line's changes are kept, the latest ERP_LOG of them. */
static void the_log_keeps_the_latest(void)
{
    erp_init(&e, 0, 0);
    for (int i = 0; i < ERP_LOG + 5; i++) {
        int64_t t = (int64_t)i * 20 * S;

        send(0, 0, true, t);
        send(1, 0, true, t + 1);
        erp_advance(&e, t + 3 * S);
        send(1, ERP_POWER_OFF, true, t + 4 * S);
        erp_advance(&e, t + 5 * S);
        erp_power_up(&e, t + 6 * S);
        erp_hold(&e, t + 6 * S, 0);
    }
    CHECK(e.log_len == ERP_LOG && e.count[ERP_COUNT_RELEASES] == ERP_LOG + 5);
    CHECK(e.log[ERP_LOG - 1].high == false && e.log[ERP_LOG - 2].high == true);
}

/* A good frame with byte 108 as given. */
static void send_mode(uint8_t mode, bool good, int64_t now)
{
    uint16_t crc;

    frame(0, 0, true);
    f[ERP_MODE_AT] = mode;
    crc = mcu_check_crc(f, ERP_CHECKED);
    f[ERP_CHECKED] = crc >> 8;
    f[ERP_CHECKED + 1] = (crc & 0xff) ^ (good ? 0 : 1);
    erp_frame(&e, f, sizeof(f), now);
}

/* Byte 108 sets the side lines: 3, ERP_REQ copies ERP_CONT; 4, high; 5, the write lines copy
 * ERP_CONT; everything else low; a refused frame changes nothing; low in standby. */
static void byte_108_sets_the_side_lines(void)
{
    erp_init(&e, 0, 0);
    CHECK(!erp_req(&e, true) && !erp_write(&e, true));
    send_mode(0, true, 1);
    CHECK(!erp_req(&e, true) && !erp_write(&e, true));
    send_mode(3, true, 2);
    CHECK(erp_req(&e, true) && !erp_req(&e, false) && !erp_write(&e, true));
    send_mode(4, true, 3);
    CHECK(erp_req(&e, false) && erp_req(&e, true) && !erp_write(&e, true));
    send_mode(5, true, 4);
    CHECK(!erp_req(&e, true) && erp_write(&e, true) && !erp_write(&e, false));
    send_mode(4, false, 5);
    CHECK(!erp_req(&e, true) && erp_write(&e, true));
    send_mode(1, true, 6);
    CHECK(!erp_req(&e, true) && !erp_write(&e, true));
    send_mode(9, true, 7);
    CHECK(!erp_req(&e, true) && !erp_write(&e, true));
    /* the power-off frame itself in mode 4: the line high until the supply goes */
    frame(0, ERP_POWER_OFF, true);
    f[ERP_MODE_AT] = 4;
    {
        uint16_t crc = mcu_check_crc(f, ERP_CHECKED);

        f[ERP_CHECKED] = crc >> 8, f[ERP_CHECKED + 1] = crc & 0xff;
    }
    erp_frame(&e, f, sizeof(f), 1 * S);
    CHECK(e.supply && erp_req(&e, false));
    erp_advance(&e, 2 * S);
    CHECK(!e.supply && erp_mode(&e) == 4 && !erp_req(&e, true) && !erp_write(&e, true));
}

int main(void)
{
    RUN(muted_from_the_start_and_only_good_frames_count);
    RUN(the_unmute_waits_2000_ms);
    RUN(byte_109_is_read_while_muted);
    RUN(the_10_s_timer_holds_the_unmute);
    RUN(power_off_with_the_switch_on_or_off);
    RUN(the_switch_off_for_100_s);
    RUN(the_latch_blocks_after_another_value);
    RUN(the_supply_back);
    RUN(woken_from_standby);
    RUN(placed_and_lights_dark);
    RUN(the_standby_light_and_mode);
    RUN(byte_108_sets_the_side_lines);
    RUN(the_link_off);
    RUN(handed_and_carried);
    RUN(nothing_is_carried_while_the_link_is_off);
    RUN(the_reply);
    RUN(the_log_keeps_the_latest);
    return check_report("erp");
}
