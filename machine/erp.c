/*
 * The power controller's firmware on its link: erp.h says what it does and from where.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "erp.h"
#include "mcu_check.h"

const char *const erp_state_name[] = {
    [ERP_RUNNING_MUTED] = "running-muted",
    [ERP_UNMUTING] = "unmuting",
    [ERP_RUNNING] = "running",
    [ERP_POWERING_OFF] = "powering-off",
    [ERP_STANDBY] = "standby",
    [ERP_UPDATING] = "update",
};

const char *const erp_count_name[ERP_COUNT_KINDS] = {
    [ERP_COUNT_ACCEPTED] = "accepted",
    [ERP_COUNT_REFUSED] = "refused",
    [ERP_COUNT_RELEASES] = "releases",
    [ERP_COUNT_CLOSINGS] = "closings",
    [ERP_COUNT_UPDATES] = "updates",
    [ERP_COUNT_BLOCKED] = "blocked",
};

static void erp_line(Erp *e, bool high, int64_t now)
{
    if (e->line_high == high) {
        return;
    }
    e->line_high = high;
    e->count[high ? ERP_COUNT_RELEASES : ERP_COUNT_CLOSINGS]++;
    if (e->log_len == ERP_LOG) {
        memmove(e->log, e->log + 1, sizeof(e->log[0]) * (ERP_LOG - 1));
        e->log_len--;
    }
    e->log[e->log_len].ns = now;
    e->log[e->log_len].high = high;
    e->log_len++;
}

void erp_hold(Erp *e, int64_t now, int64_t hold_ns)
{
    e->hold_until = now + (hold_ns > 0 ? hold_ns : 0);
}

void erp_init(Erp *e, int64_t now, int64_t hold_ns)
{
    memset(e, 0, sizeof(*e));
    e->state = ERP_RUNNING_MUTED;
    e->supply = true;
    e->power_switch = true;
    e->inputs[ERP_REPLY_SWITCH_AT] = 1;
    e->switch_off_at = ERP_NEVER;
    erp_hold(e, now, hold_ns);
}

/* The supply off: the line low, standby; the latch cleared. */
static void erp_supply_off(Erp *e, int64_t now)
{
    erp_line(e, false, now);
    e->supply = false;
    e->state = ERP_STANDBY;
    e->switch_off_at = ERP_NEVER;
    e->latch = 0;
    e->seen = false;
}

/* The run ends: the line low `mute_ns` on, the supply off T_down after that. */
static void erp_end(Erp *e, int64_t now, int64_t mute_ns)
{
    e->state = ERP_POWERING_OFF;
    e->mute_at = now + mute_ns;
    e->off_at = e->mute_at + ERP_OFF_NS;
    e->switch_off_at = ERP_NEVER;
    if (!mute_ns) {
        erp_line(e, false, now);
    }
}

/* Whether the unmute can start: asked, and the 10 s timer out. */
static void erp_try_unmute(Erp *e, int64_t now)
{
    if (e->state == ERP_RUNNING_MUTED && e->asked && now >= e->hold_until) {
        e->asked = false;
        e->state = ERP_UNMUTING;
        /* a request made after the timer's end: 2000 ms from it; one held from before: from
         * the main loop's next step after the end (the firmware harness: +0.24 s) */
        e->unmute_at = (now > e->hold_until ? now : e->hold_until + ERP_STEP_NS) + ERP_UNMUTE_NS;
    }
}

int64_t erp_next(const Erp *e)
{
    int64_t next = ERP_NEVER;

    if (!e->supply) {
        return next;
    }
    if (e->state == ERP_RUNNING_MUTED && e->asked) {
        next = e->hold_until;
    }
    if (e->state == ERP_UNMUTING && e->unmute_at < next) {
        next = e->unmute_at;
    }
    if (e->state == ERP_POWERING_OFF && e->line_high && e->mute_at < next) {
        next = e->mute_at;
    }
    if (e->state == ERP_POWERING_OFF && e->off_at < next) {
        next = e->off_at;
    }
    if (e->switch_off_at < next) {
        next = e->switch_off_at;
    }
    return next;
}

void erp_advance(Erp *e, int64_t now)
{
    /* in the order they come due */
    for (int64_t due = erp_next(e); due <= now; due = erp_next(e)) {
        if (e->switch_off_at == due) {
            erp_end(e, due, 0);
        } else if (e->state == ERP_POWERING_OFF && e->line_high && e->mute_at == due) {
            erp_line(e, false, due);
        } else if (e->state == ERP_POWERING_OFF && e->off_at == due) {
            erp_supply_off(e, due);
        } else if (e->state == ERP_UNMUTING && e->unmute_at == due) {
            e->state = ERP_RUNNING;
            erp_line(e, true, due);
        } else {
            erp_try_unmute(e, due);
        }
    }
}

void erp_select(Erp *e)
{
    e->sending_n = e->handed;
}

void erp_frame(Erp *e, const uint8_t *frame, size_t n, int64_t now)
{
    uint8_t command;

    erp_advance(e, now);
    if (!e->supply || e->state == ERP_POWERING_OFF || e->state == ERP_UPDATING) {
        /* ending or in the update, the link is off: zeros went, and no reply is past */
        return;
    }
    if (n >= ERP_REPLY) {
        /* the whole reply was clocked, whatever came of the frame */
        e->carried = e->sending_n;
    }
    if (e->deaf) {
        /* its receiver is off until the first chip select after the link arms */
        e->deaf = false;
        return;
    }
    if (n >= ERP_FRAME) {
        /* a whole transfer, whatever its check: what the switch's rule counts */
        e->seen = true;
    }
    if (n < ERP_CHECKED + 2 ||
        mcu_check_crc(frame, ERP_CHECKED) != (uint16_t)(frame[ERP_CHECKED] << 8 | frame[ERP_CHECKED + 1])) {
        e->count[ERP_COUNT_REFUSED]++;
        return;
    }
    e->count[ERP_COUNT_ACCEPTED]++;
    memcpy(e->last, frame, n < ERP_FRAME ? n : ERP_FRAME);
    e->have_last = true;
    if (frame[ERP_UPDATE_AT] == ERP_UPDATE) {
        e->count[ERP_COUNT_UPDATES]++;
        e->fault = true;
        e->state = ERP_UPDATING;
        e->switch_off_at = ERP_NEVER;
        return;
    }
    if (e->state == ERP_RUNNING_MUTED) {
        e->asked = frame[ERP_UNMUTE_AT] & 1;
    }
    command = frame[ERP_COMMAND_AT];
    if (command) {
        if (e->latch) {
            e->count[ERP_COUNT_BLOCKED]++;
        } else {
            e->latch = command;
            if (command != ERP_POWER_OFF) {
                e->fault = true;
            }
        }
    }
    if (command == ERP_POWER_OFF && e->latch == ERP_POWER_OFF) {
        erp_end(e, now, ERP_MUTE_NS);
        return;
    }
    erp_try_unmute(e, now);
}

void erp_set_switch(Erp *e, bool on, int64_t now)
{
    erp_advance(e, now);
    if (e->power_switch == on) {
        return;
    }
    e->power_switch = on;
    e->inputs[ERP_REPLY_SWITCH_AT] = (e->inputs[ERP_REPLY_SWITCH_AT] & ~1) | on;
    if (!e->supply) {
        /* in standby the switch going on starts it again */
        if (on) {
            e->restart = true;
        }
        return;
    }
    if (e->state == ERP_POWERING_OFF) {
        return;
    }
    if (!on) {
        if (e->seen) {
            e->switch_off_at = now + ERP_SWITCH_OFF_NS;
        } else {
            erp_end(e, now, 0);
        }
    } else if (e->switch_off_at != ERP_NEVER) {
        /* back on during the 100 s: the controller gives itself the power-down command, and
         * starts again once the supply has gone */
        e->restart = true;
        erp_end(e, now, ERP_MUTE_NS);
    }
}

void erp_set_key(Erp *e, bool pressed)
{
    /* in standby with the switch on, the second key pressed starts it again; with the switch
     * off it is ignored */
    if (!e->supply && pressed && !e->key && e->power_switch) {
        e->restart = true;
    }
    e->key = pressed;
    e->inputs[ERP_REPLY_KEY_AT] = (e->inputs[ERP_REPLY_KEY_AT] & ~1) | pressed;
}

void erp_set_inputs(Erp *e, const uint8_t inputs[ERP_INPUTS], int64_t now)
{
    e->handed++;
    memcpy(e->inputs, inputs, ERP_INPUTS);
    /* set to themselves first, so the switch's change is seen against the old value */
    e->inputs[ERP_REPLY_SWITCH_AT] = (e->inputs[ERP_REPLY_SWITCH_AT] & ~1) | e->power_switch;
    erp_set_switch(e, inputs[ERP_REPLY_SWITCH_AT] & 1, now);
    erp_set_key(e, inputs[ERP_REPLY_KEY_AT] & 1);
}

void erp_power_up(Erp *e, int64_t now)
{
    e->supply = true;
    e->state = ERP_RUNNING_MUTED;
    e->asked = false;
    e->seen = false;
    e->restart = false;
    e->deaf = true;
    e->latch = 0;
    e->switch_off_at = ERP_NEVER;
    erp_hold(e, now, ERP_ARM_NS + ERP_HOLD_NS);
}

void erp_place(Erp *e, ErpState state, int64_t now)
{
    erp_power_up(e, now);
    erp_hold(e, now, 0);
    e->deaf = false;
    if (state == ERP_RUNNING) {
        e->state = ERP_RUNNING;
        erp_line(e, true, now);
    } else if (state == ERP_STANDBY) {
        erp_supply_off(e, now);
    }
}

bool erp_standby_light(const Erp *e)
{
    if (e->state == ERP_UPDATING) {
        return false;
    }
    if (!e->supply) {
        return e->power_switch;
    }
    return e->have_last && (e->last[ERP_STANDBY_LIGHT_AT] & 1);
}

uint8_t erp_mode(const Erp *e)
{
    return e->have_last ? e->last[ERP_MODE_AT] : 0;
}

bool erp_req(const Erp *e, bool cont)
{
    switch (e->supply ? erp_mode(e) : 0) {
    case 3:
        return cont;
    case 4:
        return true;
    default:
        return false;
    }
}

bool erp_write(const Erp *e, bool cont)
{
    return e->supply && erp_mode(e) == 5 && cont;
}

bool erp_lights_dark(const Erp *e)
{
    if (!e->have_last) {
        return false;
    }
    for (int i = 0; i < 104; i++) {
        if (e->last[i]) {
            return false;
        }
    }
    return true;
}

void erp_reply(const Erp *e, uint8_t reply[ERP_REPLY])
{
    uint16_t crc;

    memset(reply, 0, ERP_REPLY);
    if (e->state == ERP_POWERING_OFF || e->state == ERP_UPDATING) {
        /* the link off: nothing is answered */
        return;
    }
    memcpy(reply, e->inputs, ERP_INPUTS);
    reply[26] = 0;
    reply[28] = 0x01;
    reply[29] = 0x00;
    reply[30] = reply[31] = 0;
    crc = mcu_check_crc(reply, 32);
    reply[32] = crc >> 8;
    reply[33] = crc & 0xff;
}
