/*
 * A jog microcontroller (the jog boards' RT firmware) as its firmware behaves on its link to
 * the SoC, with no QEMU in it. Source: xz-linux's xz/docs/mculink/spec/jog.md (branch
 * xdj-xz/7.3, 06a087102d2a), from static reads of its firmware and the stock host program
 * and traced stock starts:
 *   - 148 bytes both ways, one DMA each; the reply is its first 24. The check, CRC-16/X-25
 *     high byte first: sent over 0 to 143 at 144 and 145, reply over 0 to 19 at 20 and 21;
 *   - after its start it sleeps 6 s before it sets up its port: the ready line (low: ready)
 *     stays high and nothing is answered. Then the line goes high at the 148th byte and low
 *     again when it is armed: high for the processing only;
 *   - a frame whose check fails (zeros among them): nothing used, no new reply built, the
 *     line high 2 ms; a frame whose byte 0 bit 6 rose: used, then the same 2 ms. A shorter
 *     transfer leaves the frame open and the next completes it out of step;
 *   - the reply's lag: the link arms again with the reply it had before it uses a frame, so
 *     what frame N causes is answered in transfer N+2;
 *   - the reply built from a frame: 0 bit 7 the standby request seen (clear in the next built
 *     without it), bit 6 the frame's bit 6, bit 4 a test running, bits 2 and 0 echoes of the
 *     sent bits; 1 bits 2 to 0 the test's number; the rest the jog's inputs: 2 the calibration
 *     pair, 4 PLAY, 5 CUE, 6 the direction, 7 JOG TOUCH, 8 to 9 the wheel's count, 10 to 11
 *     the period, 12 to 15 the port state, 16 to 17 the version 04 08 (the first replies after
 *     its start carry it reversed, 08 04);
 *   - the header drives its lights: byte 6 bits 0 to 3 PLAY, CUE, LOOP IN, LOOP OUT; the ring
 *     lit when byte 5's low nibble is not 0 and byte 7 bit 0 is set; the backlight off with
 *     byte 7 bit 7 clear, the saver's level with byte 0 bit 2, else byte 5's high nibble plus
 *     one; byte 0 bit 7 (standby) turns lights and backlight off and the display dark, and a
 *     frame without it brings the lights back but not the display;
 *   - nothing times out on silence; it is reset by the main supply's return, not by the SoC.
 * The caller stands the inputs (jog_set_inputs: a far end's whole replies, one a frame, the
 * last standing): the keys, the direction and the touch (bit 0 of 4 to 7), the wheel's count
 * and period (ffff at rest), the port state (12 bit 0). The calibration pair (the pair saved
 * in its flash, 4 and 4 when out of range; set per jog by the caller) and the version are the
 * jog's own, whatever a far end writes there. A test runs while a frame asks for it without
 * the standby request, and shows the frame's number; before any frame the backlight is at
 * the start-up helper's fifth level.
 *
 * Not modelled: the display and its records, the key debounce and the encoder (the caller's
 * count and period stand for them), calibration saving, the test patterns themselves. The line's hold
 * after a frame is the work alone (JOG_BUSY_NS, 50 us, assumed as the mixer's): the frame's
 * time on the wire is the SPI controller's (patches/0012).
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_JOG_H
#define HW_ARM_XDJ_XZ_JOG_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

#define JOG_FRAME 148
#define JOG_CHECKED 144
#define JOG_REPLY 24
#define JOG_REPLY_CHECKED 20
#define JOG_MS 1000000LL
#define JOG_START_NS (6000 * JOG_MS)
#define JOG_REARM_NS (2 * JOG_MS)
#define JOG_BUSY_NS 50000LL         /* the work after a frame (assumed as the mixer's) */
#define JOG_QUEUE 64
#define JOG_VERSION 0x0408          /* reply 16 and 17 */

typedef struct {
    int64_t running_at;         /* the 6 s from its start */
    int64_t busy_until;
    int64_t busy_ns;            /* the hold after an accepted frame: JOG_BUSY_NS unless a run
                                 * chooses another (a departure from the unit, parity.md) */
    uint8_t inputs[JOG_REPLY_CHECKED];
    uint8_t calibration;        /* reply 2: the pair saved in its flash; 4 and 4 out of range */
    uint8_t queue[JOG_QUEUE][JOG_REPLY_CHECKED];
    uint32_t queued, queue_head;
    uint8_t armed[JOG_REPLY];   /* what the next transfer gets */
    uint8_t built[JOG_REPLY];   /* built from the last accepted frame: the one after it */
    bool have_built;
    uint32_t replies;           /* replies sent since the start (the version's order) */
    bool have_last;
    uint8_t header[8];          /* the last accepted frame's bytes 0 to 7 */
    bool standby;               /* the display dark since a standby request */
    bool test;
    uint8_t test_number;
    uint32_t accepted, refused;
    uint32_t handed;            /* the far end's replies taken since the machine's start */
    uint32_t carried;           /* and how many of them are past: a whole transfer has
                                 * had them, or the supply's return dropped them */
    uint32_t built_n, armed_n, sending_n;   /* the last of them in `built`, in `armed` and on
                                             * the link now */
} Jog;

/* The main supply coming: starting, with `start_ns` of its 6 s left (0: running already). */
void jog_reset(Jog *j, int64_t now, int64_t start_ns);
/* The calibration pair saved in its flash (reply byte 2: a nibble each). */
void jog_set_calibration(Jog *j, uint8_t pair);
/* Whether the line is low (ready) at `now`. */
bool jog_ready(const Jog *j, int64_t now);
/* When the line next changes, or INT64_MAX. */
int64_t jog_next(const Jog *j, int64_t now);
/* A whole 148-byte transfer ended at `now`. */
void jog_frame(Jog *j, const uint8_t frame[JOG_FRAME], int64_t now);
/* The reply for the transfer that starts now. */
void jog_reply(Jog *j, uint8_t reply[JOG_FRAME]);
/* The far end's inputs, a whole reply's first 20 bytes, used for the replies built from the
 * next frames; several queue, one a frame, the last standing. */
void jog_set_inputs(Jog *j, const uint8_t inputs[JOG_REPLY_CHECKED]);
/* What the header drives: the four lights (bit 0 PLAY, 1 CUE, 2 LOOP IN, 3 LOOP OUT), the
ring, the backlight's level (0 off; 1 to 16 as set; 0x80 the screen saver's level, whose value is
 * not known) */
uint8_t jog_lights(const Jog *j);
bool jog_ring(const Jog *j);
uint8_t jog_backlight(const Jog *j);

#endif
