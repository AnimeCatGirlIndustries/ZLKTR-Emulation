/*
 * A panel microcontroller as the SoC's SPI bus sees it: mcu_frames.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "mcu_frames.h"

void mcu_frames_init(McuFrames *s, uint32_t reply_len, uint32_t frame_len, bool gated, uint8_t *store)
{
    memset(s, 0, sizeof(*s));
    s->reply_len = reply_len;
    s->frame_len = frame_len;
    s->gated = gated;
    s->answering = true;
    s->store = store;
}

void mcu_frames_reset(McuFrames *s)
{
    s->pos = 0;
    s->in_gap = false;
    memset(s->in, 0, sizeof(s->in));
}

/* A frame begins: a reply that waited for the boundary is the present one. */
static void mcu_frames_begin(McuFrames *s)
{
    if (s->next_waits) {
        memcpy(s->reply, s->next_reply, s->reply_len);
        s->next_waits = false;
    }
    s->pos = 0;
    memset(s->in, 0, sizeof(s->in));
}

void mcu_frames_set_reply(McuFrames *s, const uint8_t *reply)
{
    s->has_reply = true;
    if (s->pos) {
        memcpy(s->next_reply, reply, s->reply_len);
        s->next_waits = true;
    } else {
        memcpy(s->reply, reply, s->reply_len);
        s->next_waits = false;
    }
}

void mcu_frames_set_answering(McuFrames *s, bool answering)
{
    if (answering && !s->answering) {
        s->in_gap = false;
        mcu_frames_begin(s);
    }
    s->answering = answering;
}

static bool mcu_frames_answers(const McuFrames *s)
{
    return s->has_reply && s->answering;
}

bool mcu_frames_ready(const McuFrames *s)
{
    return s->gated && mcu_frames_answers(s) && !s->in_gap;
}

/* A frame ended: counted, and kept if a capture wants it. */
static void mcu_frames_end(McuFrames *s)
{
    s->frames++;
    if (s->capture_left && s->store) {
        memcpy(s->store + (size_t)s->kept * s->frame_len, s->in, s->frame_len);
        s->kept++;
        s->capture_left--;
    }
}

uint8_t mcu_frames_byte(McuFrames *s, uint8_t mosi, bool *ended)
{
    uint8_t miso = 0;

    *ended = false;
    if (s->in_gap) {
        s->gap_bytes++;
        return 0;
    }
    if (s->pos == 0) {
        mcu_frames_begin(s);
    }
    if (mcu_frames_answers(s) && s->pos < s->reply_len) {
        miso = s->reply[s->pos];
    }
    if (s->pos < MCU_FRAME_MAX) {
        s->in[s->pos] = mosi;
    }
    s->pos++;
    /* a ready-gated one counts its own frame; a selected one's ends with its select */
    if (s->gated && s->pos == s->frame_len) {
        mcu_frames_end(s);
        s->pos = 0;
        s->in_gap = true;
        *ended = true;
    }
    return miso;
}

void mcu_frames_gap_over(McuFrames *s)
{
    s->in_gap = false;
}

bool mcu_frames_select(McuFrames *s, bool selected)
{
    bool was = s->pos > 0;

    if (s->gated) {
        return false;
    }
    if (selected) {
        mcu_frames_begin(s);
        return false;
    }
    if (was) {
        mcu_frames_end(s);
        s->pos = 0;
    }
    return was;
}

bool mcu_frames_capture(McuFrames *s, uint32_t n)
{
    if (!s->store) {
        return false;
    }
    s->capture_left = n < MCU_CAPTURE_MAX ? n : MCU_CAPTURE_MAX;
    s->kept = 0;
    s->taken = 0;
    return true;
}

const uint8_t *mcu_frames_kept(const McuFrames *s)
{
    return s->taken < s->kept ? s->store + (size_t)s->taken * s->frame_len : NULL;
}

void mcu_frames_take(McuFrames *s)
{
    if (s->taken < s->kept) {
        s->taken++;
    }
}
