/*
 * A panel microcontroller as the SoC's SPI bus sees it: the frames it sends and the frames
 * it is sent. Five of them are on the board: the power controller and the panel, which the
 * SoC selects and asks on its own clock, and the mixer and the two jogs, which have no
 * select and tell the SoC with a ready line when they will take a transfer.
 *
 * This is the far end alone, with no QEMU in it and no time. It knows a frame's length and
 * nothing of what is in one: a test owns the content.
 *
 * What it does, from the unit (xz-linux's mculink spec, What the microcontrollers require;
 * the stock trace of 2026-11-17, in xzii):
 *   - a ready-gated microcontroller counts its own frame however the SoC clocks it: its
 *     present reply, then the rest of the frame's length on the wire, across as many
 *     transfers as that takes; then it takes its line away for a short time (the mixer: 13
 *     to 81 us, measured; the jogs' is not measured), and begins a frame again at the first
 *     byte clocked once the line is back. Bytes clocked past a frame's end while the line
 *     is away are no frame's, and it sends zeros for them. How long the line is away is the
 *     caller's to say: this file says when the gap begins and is told when it is over.
 *     This rule gives what the unit showed when the SoC clocked the reply's length and not
 *     the frame's: of the mixer's replies (56 of 96 bytes) one in two failed its check, the
 *     second transfer being the frame's last 40 bytes and 16 past its end; of a jog's (24 of
 *     148) six in seven. A stream that began again at once after a frame's last byte would
 *     give eleven in twelve and thirty-six in thirty-seven. The host test holds both.
 *
 * Not known, and so assumed:
 *   - the line stays asserted while a frame is part sent, until its last byte;
 *   - what follows the reply up to the frame's length is zeros;
 *   - a reply given while a frame is under way is sent from the next frame on, never half
 *     of one and half of the other;
 *   - a selected (polled) microcontroller begins its frame again at every select.
 *
 * The model answers nothing it was not given: until a test gives it a reply it sends zeros
 * and, ready-gated, never asserts its line, as a microcontroller that is not there. A test
 * can also hold an answering one away and let it go again.
 *
 * What the SoC sent is kept only when asked for: a capture of the next N frames, each
 * exactly the frame's length, in order, every one, held here until the caller takes them.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_MCU_FRAMES_H
#define HW_ARM_XDJ_XZ_MCU_FRAMES_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    MCU_FRAME_MAX = 256,
    /* the most frames one capture holds */
    MCU_CAPTURE_MAX = 4096,
};

typedef struct McuFrames {
    /* the reply's length and the frame's on the wire: reply_len <= frame_len <= MCU_FRAME_MAX */
    uint32_t reply_len;
    uint32_t frame_len;
    /* ready-gated: no select, a ready line. Otherwise selected: mcu_frames_select */
    bool gated;

    bool has_reply;
    /* a test holding it away: false */
    bool answering;
    uint8_t reply[MCU_FRAME_MAX];
    uint8_t next_reply[MCU_FRAME_MAX];
    bool next_waits;

    /* where the frame under way stands, and what the SoC has sent in it */
    uint32_t pos;
    uint8_t in[MCU_FRAME_MAX];
    /* ready-gated: the line is away after a frame until mcu_frames_gap_over */
    bool in_gap;

    /* frames ended since the machine started, and bytes clocked in a gap: no frame's */
    uint32_t frames;
    uint32_t gap_bytes;

    /* the capture: `store` holds MCU_CAPTURE_MAX frames of frame_len bytes, the caller's */
    uint8_t *store;
    uint32_t capture_left;      /* frames still to keep */
    uint32_t kept;              /* frames kept by this capture */
    uint32_t taken;             /* of those, taken by the caller */
} McuFrames;

/* `store` is MCU_CAPTURE_MAX * frame_len bytes, or NULL for a far end that captures nothing. */
void mcu_frames_init(McuFrames *s, uint32_t reply_len, uint32_t frame_len, bool gated, uint8_t *store);
/* A reset of the SoC: the frame under way is dropped. The reply, whether it answers and a
 * capture are the microcontroller's and the test's, and stay. */
void mcu_frames_reset(McuFrames *s);
/* The test gives the present reply: reply_len bytes. */
void mcu_frames_set_reply(McuFrames *s, const uint8_t *reply);
/* The test holds it away (false) or lets it go (true). Let go, it begins a frame afresh. */
void mcu_frames_set_answering(McuFrames *s, bool answering);
/* Whether the ready line is asserted. Always false for a selected one. */
bool mcu_frames_ready(const McuFrames *s);
/* One byte clocked: what the SoC sent, what the microcontroller sends. True in *ended when
 * this byte was a ready-gated one's frame's last: the gap begins, and s->in holds the frame
 * the SoC sent. A byte clocked in the gap is answered with zero and is no frame's. */
uint8_t mcu_frames_byte(McuFrames *s, uint8_t mosi, bool *ended);
/* The gap after a frame is over: the line may come back. */
void mcu_frames_gap_over(McuFrames *s);
/* A selected one: the select went (true) or came back (false). Deselected, the bytes clocked
 * since the select are the frame; returns true when there was one, with it in s->in, zeros
 * after what was clocked. */
bool mcu_frames_select(McuFrames *s, bool selected);
/* Keep the next n frames (at most MCU_CAPTURE_MAX; 0 ends a capture). What an earlier
 * capture kept and the caller had not taken is dropped. Returns false with no store. */
bool mcu_frames_capture(McuFrames *s, uint32_t n);
/* The oldest kept frame not yet taken (frame_len bytes), or NULL; and that it was taken. */
const uint8_t *mcu_frames_kept(const McuFrames *s);
void mcu_frames_take(McuFrames *s);

#endif
