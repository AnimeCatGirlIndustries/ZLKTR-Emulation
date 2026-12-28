/*
 * The mixer microcontroller (MIXER, an SH7269) as its firmware behaves on its link to the
 * SoC, with no QEMU in it. Source: xz-linux's xz/docs/mculink/spec/mixer.md (branch
 * xdj-xz/7.3, 06a087102d2a), from static reads of its firmware and the stock host program
 * and traced stock starts:
 *   - 96 bytes both ways, one DMA each; the reply is its first 54 bytes, 54 to 95 zeros. The
 *     check, CRC-16/X-25 high byte first: sent over 0 to 91 at 92 and 93, reply over 0 to 51
 *     at 52 and 53;
 *   - the ready line (low: ready) goes high at the 96th byte and low again when the next
 *     reply is built: 13 to 81 us on the unit. A frame whose check fails (zeros among them)
 *     is dropped whole and the line stays high 2 ms; a frame whose byte 0 bit 6 rose is used,
 *     then the same 2 ms. A shorter transfer leaves the frame open: the next transfer's bytes
 *     complete it, it fails its check, and the 2 ms put the link back in step;
 *   - an accepted frame's bytes 0 to 7 are taken; bytes 10 to 91 only when its counter (8 to
 *     9) differs from the last accepted frame's;
 *   - its states: waiting for 7,000 ms from its start, armed, then running once an accepted
 *     frame has byte 0 bit 5 (the start-up flag; read from the last accepted frame when the
 *     7 s end, and from each accepted frame while armed). Byte
 *     0 bit 7 (the standby request) in any of those starts standby: "prepared" after 11 ms
 *     with the bit still set, shown for good in reply byte 0 bit 7 (and bit 0 a reply later);
 *     "done" after 71 ms more with it still set: the DSP held in reset, no sound. Taking the
 *     bit away stops the count, which starts again at the next request; nothing is undone.
 *     Byte 0 bit 4 rising (not in "done") enters test mode: reply byte 0 bit 4 set, bit 3
 *     clear, byte 1 bits 2 to 0 the frame's. Only a reset leaves "done" or test mode;
 *   - nothing times out on silence; it is reset by the main supply's return, not by the SoC.
 * The reply's other fields are the mixer's inputs (keys, switches, the selector, the on-air
 * flags, versions): the caller stands them (mxr_set_inputs, as the far end's whole replies,
 * queued one an exchange); bit 6 echoes the last accepted frame's.
 *
 * The firmware's own in the reply: byte 0 bit 3, the idle flag (set from the second reply on,
 * clear in test mode; the firmware clears it while a control moves or a meter lights, which
 * the model does not: assumed set), bytes 24 to 39 (the on-air flags and the effects' state)
 * zero unless running, byte 11 bit 7 the level of ERP_WRITE at its pin (the power
 * controller's line, mxr.erp_write), its version at 48 and 49 (01 16), and the first reply after a reset (zero but 31 = 02 and the version). At
 * rest the inputs are stock's second reply's: the selector's count at 8000, the DSP's, the
 * panel's and the XPAD's versions.
 *
 * Not modelled: the 24 start-up steps (the model is waiting from its reset), the DSP and its
 * parameters, the converters, the meters, the attenuators, the panel link. The line's hold after a frame
 * is the work alone (MXR_BUSY_NS, 50 us): the frame's time on the wire is the SPI
 * controller's (patches/0012).
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_MXR_H
#define HW_ARM_XDJ_XZ_MXR_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

#define MXR_FRAME 96
#define MXR_CHECKED 92
#define MXR_REPLY 54
#define MXR_REPLY_CHECKED 52
#define MXR_MS 1000000LL
#define MXR_ARM_NS (7000 * MXR_MS)
#define MXR_PREPARED_NS (11 * MXR_MS)
#define MXR_DONE_NS (71 * MXR_MS)
#define MXR_REARM_NS (2 * MXR_MS)
#define MXR_BUSY_NS 50000LL         /* the work after a frame: 13 to 81 us on the unit */
#define MXR_QUEUE 64
#define MXR_VERSION 0x0116          /* its own version, reply 48 and 49 (stock's traced starts) */
#define MXR_NEVER INT64_MAX

typedef enum {
    MXR_WAITING,
    MXR_ARMED,
    MXR_RUNNING,
    MXR_STANDBY_ASKED,
    MXR_STANDBY_PREPARED,
    MXR_STANDBY_DONE,
    MXR_TEST,
} MxrState;

extern const char *const mxr_state_name[];

typedef struct {
    MxrState state;
    int64_t armed_at;           /* the 7,000 ms from its start */
    int64_t standby_since;      /* the request's continuous run, or MXR_NEVER */
    bool prepared;              /* reply byte 0 bit 7, for good */
    uint32_t replies_since_prepared;
    bool have_last;
    uint8_t last[MXR_FRAME];    /* the last accepted frame */
    uint16_t counter;
    bool first_reply;           /* the first reply after a reset: idle flag clear */
    uint8_t test_number;
    bool erp_write;             /* the net ERP_WRITE at its pin: reply byte 11 bit 7 */
    uint8_t inputs[MXR_REPLY_CHECKED];
    uint8_t queue[MXR_QUEUE][MXR_REPLY_CHECKED];
    uint32_t queued, queue_head;
    int64_t busy_until;         /* the ready line high until then */
    int64_t busy_ns;            /* the hold after an accepted frame: MXR_BUSY_NS unless a run
                                 * chooses another (a departure from the unit, parity.md) */
    uint32_t accepted, refused, bodies;
    uint32_t handed;            /* the far end's replies taken since the machine's start */
    uint32_t carried;           /* and how many of them are past: a whole transfer has
                                 * had them, or the supply's return dropped them */
    uint32_t sending_n;         /* the last of them in the reply on the link now */
} Mxr;

/* The main supply coming: waiting, with `arm_ns` of its 7,000 ms left (0: armed already). */
void mxr_reset(Mxr *m, int64_t now, int64_t arm_ns);
/* A whole 96-byte transfer ended at `now`. */
void mxr_frame(Mxr *m, const uint8_t frame[MXR_FRAME], int64_t now);
/* The timers brought to `now`. */
void mxr_advance(Mxr *m, int64_t now);
/* When a timer next does something, or MXR_NEVER. */
int64_t mxr_next(const Mxr *m);
/* Whether the line is low (ready) at `now`. */
bool mxr_ready(const Mxr *m, int64_t now);
/* The far end's inputs, a whole reply's first 52 bytes, used from the next exchange on;
 * several queue, one an exchange, the last standing. */
void mxr_set_inputs(Mxr *m, const uint8_t inputs[MXR_REPLY_CHECKED]);
/* The reply for the exchange that starts now (consumes one queued input). */
void mxr_reply(Mxr *m, uint8_t reply[MXR_FRAME]);

#endif
