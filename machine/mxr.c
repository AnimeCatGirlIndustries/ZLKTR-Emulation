/*
 * The mixer microcontroller on its link: mxr.h says what it does and from where.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "mxr.h"
#include "mcu_check.h"

const char *const mxr_state_name[] = {
    [MXR_WAITING] = "waiting",
    [MXR_ARMED] = "armed",
    [MXR_RUNNING] = "running",
    [MXR_STANDBY_ASKED] = "standby-asked",
    [MXR_STANDBY_PREPARED] = "standby-prepared",
    [MXR_STANDBY_DONE] = "standby-done",
    [MXR_TEST] = "test",
};

void mxr_reset(Mxr *m, int64_t now, int64_t arm_ns)
{
    uint32_t handed = m->handed;

    memset(m, 0, sizeof(*m));
    /* what waited is gone with the supply: past, and the counts run on */
    m->handed = m->carried = m->sending_n = handed;
    m->state = MXR_WAITING;
    m->armed_at = now + (arm_ns > 0 ? arm_ns : 0);
    m->standby_since = MXR_NEVER;
    m->first_reply = true;
    m->busy_ns = MXR_BUSY_NS;
    /* at rest, as stock's second reply has it: the selector's count at 8000 and the DSP's,
     * the panel's and the XPAD's versions (the outside's to change) */
    m->inputs[20] = 0x80;
    m->inputs[40] = 0x01, m->inputs[41] = 0x10;
    m->inputs[44] = 0x01, m->inputs[45] = 0x00;
    m->inputs[46] = 0x07, m->inputs[47] = 0x10;
    mxr_advance(m, now);
}

static bool mxr_standing(const Mxr *m)
{
    return m->state == MXR_STANDBY_ASKED || m->state == MXR_STANDBY_PREPARED;
}

int64_t mxr_next(const Mxr *m)
{
    if (m->state == MXR_WAITING) {
        return m->armed_at;
    }
    if (m->state == MXR_STANDBY_ASKED && m->standby_since != MXR_NEVER) {
        return m->standby_since + MXR_PREPARED_NS;
    }
    if (m->state == MXR_STANDBY_PREPARED && m->standby_since != MXR_NEVER) {
        return m->standby_since + MXR_PREPARED_NS + MXR_DONE_NS;
    }
    return MXR_NEVER;
}

void mxr_advance(Mxr *m, int64_t now)
{
    for (int64_t due = mxr_next(m); due <= now; due = mxr_next(m)) {
        if (m->state == MXR_WAITING) {
            /* armed: running at once if the last accepted frame has the start-up flag */
            m->state = MXR_ARMED;
            if (m->have_last && (m->last[0] & 0x20)) {
                m->state = MXR_RUNNING;
            }
        } else if (m->state == MXR_STANDBY_ASKED) {
            m->state = MXR_STANDBY_PREPARED;
            m->prepared = true;
            m->replies_since_prepared = 0;
        } else {
            m->state = MXR_STANDBY_DONE;
        }
    }
}

void mxr_frame(Mxr *m, const uint8_t frame[MXR_FRAME], int64_t now)
{
    uint8_t flags;
    bool rose6;
    uint16_t counter;

    mxr_advance(m, now);
    /* the exchange is whole, whatever it brought */
    m->carried = m->sending_n;
    if (mcu_check_crc(frame, MXR_CHECKED) != (uint16_t)(frame[MXR_CHECKED] << 8 | frame[MXR_CHECKED + 1])) {
        m->refused++;
        m->busy_until = now + (m->busy_ns > MXR_REARM_NS ? m->busy_ns : MXR_REARM_NS);
        return;
    }
    m->accepted++;
    flags = frame[0];
    rose6 = (flags & 0x40) && !(m->have_last && (m->last[0] & 0x40));
    counter = (uint16_t)(frame[8] << 8 | frame[9]);
    if (!m->have_last || counter != m->counter) {
        memcpy(m->last + 10, frame + 10, MXR_CHECKED - 10);
        m->counter = counter;
        m->bodies++;
    }
    if (m->state != MXR_TEST && m->state != MXR_STANDBY_DONE && (flags & 0x10) &&
        !(m->have_last && (m->last[0] & 0x10))) {
        m->state = MXR_TEST;
        m->test_number = frame[1] & 7;
    }
    memcpy(m->last, frame, 10);
    m->have_last = true;
    m->busy_until = now + (rose6 && MXR_REARM_NS > m->busy_ns ? MXR_REARM_NS : m->busy_ns);

    if (m->state == MXR_TEST || m->state == MXR_STANDBY_DONE) {
        return;
    }
    if (flags & 0x80) {
        if (!mxr_standing(m)) {
            m->state = m->prepared ? MXR_STANDBY_PREPARED : MXR_STANDBY_ASKED;
        }
        if (m->standby_since == MXR_NEVER) {
            m->standby_since = now;
        }
        mxr_advance(m, now);
        return;
    }
    if (mxr_standing(m)) {
        /* the request taken away: the count stops, nothing is undone */
        m->standby_since = MXR_NEVER;
        return;
    }
    if ((flags & 0x20) && m->state == MXR_ARMED) {
        m->state = MXR_RUNNING;
    }
}

bool mxr_ready(const Mxr *m, int64_t now)
{
    return now >= m->busy_until;
}

void mxr_set_inputs(Mxr *m, const uint8_t inputs[MXR_REPLY_CHECKED])
{
    m->handed++;
    if (m->queued == MXR_QUEUE) {
        /* full: the newest stands in for the last queued */
        memcpy(m->queue[(m->queue_head + MXR_QUEUE - 1) % MXR_QUEUE], inputs, MXR_REPLY_CHECKED);
        return;
    }
    memcpy(m->queue[(m->queue_head + m->queued) % MXR_QUEUE], inputs, MXR_REPLY_CHECKED);
    m->queued++;
}

void mxr_reply(Mxr *m, uint8_t reply[MXR_FRAME])
{
    uint16_t crc;

    if (m->queued) {
        memcpy(m->inputs, m->queue[m->queue_head], MXR_REPLY_CHECKED);
        m->queue_head = (m->queue_head + 1) % MXR_QUEUE;
        m->queued--;
    }
    memset(reply, 0, MXR_FRAME);
    memcpy(reply, m->inputs, MXR_REPLY_CHECKED);
    reply[0] &= ~(0x80 | 0x40 | 0x10 | 0x08 | 0x01);
    /* the idle bit, the firmware's: no meter lit and no control moved in the model */
    reply[0] |= 0x08;
    /* the port state: the level of ERP_WRITE at its pin (the spec's reply, byte 11 bit 7) */
    reply[11] = (reply[11] & 0x7f) | (m->erp_write ? 0x80 : 0);
    /* its own version, a constant of the firmware */
    reply[48] = MXR_VERSION >> 8;
    reply[49] = MXR_VERSION & 0xff;
    if (m->prepared) {
        reply[0] |= 0x80;
        if (m->replies_since_prepared > 0) {
            reply[0] |= 0x01;
        }
        m->replies_since_prepared++;
    }
    if (m->have_last && (m->last[0] & 0x40)) {
        reply[0] |= 0x40;
    }
    if (m->state != MXR_RUNNING) {
        /* the on-air flags and the effects' state are made only while its tasks run */
        memset(reply + 24, 0, 16);
    }
    if (m->state == MXR_TEST) {
        reply[0] = (reply[0] | 0x10) & ~0x08;
        reply[1] = (reply[1] & ~7) | m->test_number;
    }
    if (m->first_reply && !m->have_last) {
        /* the first reply after its reset, before any frame: only its own version (and byte
         * 31's 02) */
        memset(reply, 0, MXR_REPLY_CHECKED);
        reply[31] = 0x02;
        reply[48] = MXR_VERSION >> 8;
        reply[49] = MXR_VERSION & 0xff;
    } else {
        /* the inputs as they stand go out with this one: the firmware's own had none of them */
        m->sending_n = m->handed - m->queued;
    }
    m->first_reply = false;
    crc = mcu_check_crc(reply, MXR_REPLY_CHECKED);
    reply[52] = crc >> 8;
    reply[53] = crc & 0xff;
}
