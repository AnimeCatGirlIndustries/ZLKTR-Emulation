/*
 * A jog microcontroller on its link: jog.h says what it does and from where.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "jog.h"
#include "mcu_check.h"

static void jog_stamp(uint8_t reply[JOG_REPLY])
{
    uint16_t crc = mcu_check_crc(reply, JOG_REPLY_CHECKED);

    reply[20] = crc >> 8;
    reply[21] = crc & 0xff;
    reply[22] = reply[23] = 0;
}

void jog_reset(Jog *j, int64_t now, int64_t start_ns)
{
    uint32_t handed = j->handed;

    memset(j, 0, sizeof(*j));
    /* what waited is gone with the supply: past, and the counts run on */
    j->handed = j->carried = j->built_n = j->armed_n = j->sending_n = handed;
    j->running_at = now + (start_ns > 0 ? start_ns : 0);
    j->busy_ns = JOG_BUSY_NS;
    /* the firmware's own defaults until a far end stands its inputs: the calibration pair 4
     * and 4 (what it reports for a pair out of range), the version 04 08 */
    j->inputs[10] = 0xff;
    j->inputs[11] = 0xff;
    /* the buffer filled at its start: the version low byte first */
    j->calibration = 0x44;
    j->armed[2] = j->calibration;
    j->armed[10] = j->armed[11] = 0xff;
    j->armed[16] = JOG_VERSION & 0xff;
    j->armed[17] = JOG_VERSION >> 8;
    jog_stamp(j->armed);
}

void jog_set_calibration(Jog *j, uint8_t pair)
{
    j->calibration = pair;
    j->armed[2] = pair;
    jog_stamp(j->armed);
}

bool jog_ready(const Jog *j, int64_t now)
{
    return now >= j->running_at && now >= j->busy_until;
}

int64_t jog_next(const Jog *j, int64_t now)
{
    if (now < j->running_at) {
        return j->running_at;
    }
    if (now < j->busy_until) {
        return j->busy_until;
    }
    return INT64_MAX;
}

static void jog_build(Jog *j, const uint8_t frame[JOG_FRAME])
{
    uint8_t *r = j->built;

    if (j->queued) {
        memcpy(j->inputs, j->queue[j->queue_head], JOG_REPLY_CHECKED);
        j->queue_head = (j->queue_head + 1) % JOG_QUEUE;
        j->queued--;
    }
    memset(r, 0, JOG_REPLY);
    memcpy(r, j->inputs, JOG_REPLY_CHECKED);
    /* the keys, the direction and the touch are bit 0 only; the port state 12 bit 0 only */
    for (int i = 4; i <= 7; i++) {
        r[i] &= 1;
    }
    r[12] &= 1;
    r[13] = r[14] = r[15] = 0;
    /* the jog's own: the calibration pair from its flash, its version */
    r[2] = j->calibration;
    r[16] = JOG_VERSION >> 8;
    r[17] = JOG_VERSION & 0xff;
    r[3] = r[18] = r[19] = 0;
    r[0] = (frame[0] & (0x80 | 0x40 | 0x04 | 0x01)) | (j->test ? 0x10 : 0);
    r[1] = (r[1] & ~7) | (j->test ? j->test_number : 0);
    jog_stamp(r);
    j->have_built = true;
    j->built_n = j->handed - j->queued;
}

void jog_frame(Jog *j, const uint8_t frame[JOG_FRAME], int64_t now)
{
    bool rose6;

    /* the transfer is whole, whatever it brought */
    j->carried = j->sending_n;
    if (mcu_check_crc(frame, JOG_CHECKED) != (uint16_t)(frame[JOG_CHECKED] << 8 | frame[JOG_CHECKED + 1])) {
        j->refused++;
        j->busy_until = now + (j->busy_ns > JOG_REARM_NS ? j->busy_ns : JOG_REARM_NS);
        return;
    }
    j->accepted++;
    rose6 = (frame[0] & 0x40) && !(j->have_last && (j->header[0] & 0x40));
    /* a test runs while asked without the standby request; its number the frame's */
    j->test = (frame[0] & 0x10) && !(frame[0] & 0x80);
    j->test_number = frame[1] & 7;
    if (frame[0] & 0x80) {
        j->standby = true;
    }
    memcpy(j->header, frame, sizeof(j->header));
    j->have_last = true;
    /* armed again with the reply it had before this frame: the one built from the last */
    if (j->have_built) {
        memcpy(j->armed, j->built, JOG_REPLY);
        j->armed_n = j->built_n;
    }
    jog_build(j, frame);
    j->busy_until = now + (rose6 && JOG_REARM_NS > j->busy_ns ? JOG_REARM_NS : j->busy_ns);
}

void jog_reply(Jog *j, uint8_t reply[JOG_FRAME])
{
    memset(reply, 0, JOG_FRAME);
    memcpy(reply, j->armed, JOG_REPLY);
    j->sending_n = j->armed_n;
    j->replies++;
}

void jog_set_inputs(Jog *j, const uint8_t inputs[JOG_REPLY_CHECKED])
{
    j->handed++;
    if (j->queued == JOG_QUEUE) {
        memcpy(j->queue[(j->queue_head + JOG_QUEUE - 1) % JOG_QUEUE], inputs, JOG_REPLY_CHECKED);
        return;
    }
    memcpy(j->queue[(j->queue_head + j->queued) % JOG_QUEUE], inputs, JOG_REPLY_CHECKED);
    j->queued++;
}

uint8_t jog_lights(const Jog *j)
{
    if (!j->have_last || (j->header[0] & 0x80)) {
        return 0;
    }
    return j->header[6] & 0x0f;
}

bool jog_ring(const Jog *j)
{
    return j->have_last && !(j->header[0] & 0x80) && (j->header[5] & 0x0f) && (j->header[7] & 0x01);
}

uint8_t jog_backlight(const Jog *j)
{
    if (!j->have_last) {
        /* before any frame the start-up helper holds the fifth level */
        return 5;
    }
    if ((j->header[0] & 0x80) || j->standby || !(j->header[7] & 0x80)) {
        return 0;
    }
    if (j->header[0] & 0x04) {
        return 0x80;
    }
    return (j->header[5] >> 4) + 1;
}
