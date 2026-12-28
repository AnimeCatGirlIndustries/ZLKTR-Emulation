/*
 * The power controller (ERP, an M16C/64A on the deck's main board) as its firmware behaves
 * on its link to the SoC, with no QEMU in it: what each frame from the SoC does, the reply
 * it builds, its timers, the audio outputs' mute line and the SoC's supply.
 *
 * Confirmed by running the firmware image in an instruction-level harness (nineteen
 * scenarios, run by xz-linux on 2026-12-05; its timings are from there).
 *
 * Source: the controller's protocol, xz-linux's xz/docs/mculink/spec/power-controller.md
 * (branch xdj-xz/7.3, f3e330008337), written from two readings of its firmware, the service
 * manual's start chart and schematics and traces, each row with its evidence. Its states:
 * standby (the supply off), starting, running muted, release pending, running released, ending:
 *   - a transfer is framed by the chip select: 116 bytes in, a reply of 36 out, built
 *     before the frame's check is looked at;
 *   - a frame is accepted only if a CRC-16/X-25 over bytes 0 to 111 equals bytes 112 and
 *     113, high byte first; bytes 114 and 115 are not read. A refused frame (an all-zero one
 *     among them) changes nothing;
 *   - the mute line (high: mute off) is low from the start. Running muted, with a 10 s timer
 *     from when the controller released the SoC's reset (T_settle; nothing stops it), each
 *     accepted frame sets or clears a request flag from byte 109 bit 0. With the flag set and
 *     the timer out the release is pending: a 2000 ms timer (T_unmute; for a request held from
 *     before the timer's end, from 0.24 s after it, the main loop's next step), during which byte 109
 *     is no longer read, and then the line goes high, released;
 *   - released, no frame lowers the line but the power-down: an accepted byte 111 of 0x53
 *     ends the run whatever the switch says (with the switch on the controller ends in
 *     standby too, woken by the second key; with the switch off by the switch going on).
 *     Ending: the line low 8 ms after the frame, the supply off 310 ms after that (T_down);
 *   - the link is armed with the SoC's reset released and the first frame after is never
 *     taken (its receiver is off until the first chip select); the 10 s timer starts 0.44 s
 *     after the release, so the earliest release is about 12.44 s after it;
 *   - the switch going off while running starts a 100 s timer (T_host) whose end is the end
 *     of the run; with no whole 116-byte transfer completed since the start (whatever its
 *     check; the first after arming is not taken and does not count) it ends at once. The
 *     switch back on within the 100 s: the controller gives itself the power-down command
 *     (the line low 8 ms after the switch, the supply off 310 ms after that), brings the
 *     supply back about 1 s later and releases the SoC's reset about 1.35 s after the supply
 *     went (the firmware harness: +317.5, +1327 and +1668 ms from the switch); a wake in
 *     standby releases it about 0.35 s after the key or the switch. The switch back on
 *     during those 100 s ends the run too, and the controller starts again by itself;
 *   - nothing times out on silence; the SoC's reset is not seen (the controller is on the
 *     standby rail);
 *   - byte 111 is latched only while the latch is 0: a nonzero value other than 0x53 blocks
 *     a later 0x53 until standby (followed, and flagged as a fault, "fault"); byte 110 of 0x55
 *     enters the controller's firmware update: the lights blanked and the link off, which
 *     the model follows that far (the update itself is not modelled) and flags as a fault;
 *   - ending, the link is off: nothing is taken and the reply is zeros;
 *   - the reply is the controller's inputs: byte 27 bit 0 the power switch (1 on), byte 24
 *     bit 0 the second key (standby and wake), byte 25 bit 0 one more key (which, not known),
 *     bytes 2 to 5 and 14 to 17 analogue words, 6 to 11 and 18 to 23 key bits; bytes 28 and 29
 *     01 00, 26, 30 and 31 zero; the check over bytes 0 to 31 at 32 and 33, two zero bytes
 *     after; the same for a refused frame. No byte tells the mute, the supply, a fault or the
 *     state.
 *   - byte 108 of the last accepted frame sets its side lines (the spec's "The frame", the
 *     firmware read; the stock host's factory tests of the lines fit it): 0, as stock runs,
 *     the request line ERP_REQ low; 3, ERP_REQ copies its input ERP_CONT; 4, ERP_REQ high;
 *     5, ERP_WRITE and ERP_PNL_WRITE copy ERP_CONT and ERP_REQ is low; 1 and 2 set a state of
 *     its own (not read further), the lines low; any other value acts as 0. In standby the
 *     lines are low (the SoC unpowered: assumed);
 *
 * Not modelled: the starting state's half second with the resets held and its 7 s of light
 * data ignored (the model is running muted from the reset); the fault input (low over 4 ms
 * mutes and the line comes back with the supply, over 50 ms powers down); the second key's
 * 20 ms debounce; the standby light's blinking and standby's own sub-states (among them a delayed
 * release of about 12.7 s, armed in one of them, which matters only with the supply off). The
 * inputs other than the switch and the second key are stood by the caller (erp_set_inputs)
 * and passed to the reply as they are. The light blocks of the last accepted frame (bytes 0 to 103) are told as
 * "dark" when all zero: whether the unit's outputs also go quiet then, through a second mute
 * net, is being settled (heard quiet once, with the line high by the firmware).
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_ERP_H
#define HW_ARM_XDJ_XZ_ERP_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

#define ERP_FRAME 116
#define ERP_CHECKED 112             /* the check covers bytes 0 to 111, stored at 112 and 113 */
#define ERP_REPLY 36
#define ERP_STANDBY_LIGHT_AT 104    /* bit 0: the standby light */
#define ERP_MODE_AT 108             /* the mode of the request and write lines (erp_req, erp_write) */
#define ERP_UNMUTE_AT 109           /* bit 0: the SoC asks for the outputs */
#define ERP_UPDATE_AT 110
#define ERP_UPDATE 0x55
#define ERP_COMMAND_AT 111
#define ERP_POWER_OFF 0x53
#define ERP_REPLY_KEY_AT 24
#define ERP_REPLY_SWITCH_AT 27
#define ERP_INPUTS 32               /* the reply's bytes before its check */

#define ERP_MS 1000000LL
/* The controller counts in timer units, 1 ms nominal (1.024 ms in the firmware harness, 0.96
 * at its other bound: the times below hold to a few per cent). */
#define ERP_ARM_NS (440 * ERP_MS)           /* from the SoC's reset released to the 10 s timer */
#define ERP_HOLD_NS (10000 * ERP_MS)        /* the 10 s timer */
#define ERP_UNMUTE_NS (2000 * ERP_MS)       /* from the request to the line high */
#define ERP_STEP_NS (240 * ERP_MS)          /* a request held from before the 10 s: its 2000 ms
                                             * start a main-loop step after the timer's end */
#define ERP_MUTE_NS (8 * ERP_MS)            /* from an accepted power-down to the line low */
#define ERP_OFF_NS (310 * ERP_MS)           /* from the line low to the supply off */
#define ERP_DOWN_MS 1350                    /* from the supply off to the SoC's reset released,
                                             * when it starts again by itself */
#define ERP_WAKE_MS 350                     /* from a wake in standby to the reset released */
#define ERP_SWITCH_OFF_NS (100000 * ERP_MS) /* the switch off with no 0x53 */
#define ERP_LOG 64                          /* mute line changes kept */
#define ERP_NEVER INT64_MAX

typedef enum {
    ERP_RUNNING_MUTED,
    ERP_UNMUTING,
    ERP_RUNNING,
    ERP_POWERING_OFF,
    ERP_STANDBY,
    ERP_UPDATING,               /* its firmware update entered: the link off for good */
} ErpState;

typedef enum {
    ERP_COUNT_ACCEPTED,
    ERP_COUNT_REFUSED,
    ERP_COUNT_RELEASES,     /* the mute line raised: outputs on */
    ERP_COUNT_CLOSINGS,     /* the mute line lowered */
    ERP_COUNT_UPDATES,      /* frames asking for the firmware update: a fault */
    ERP_COUNT_BLOCKED,      /* byte 111 values the latch held off */
    ERP_COUNT_KINDS,
} ErpCount;

extern const char *const erp_state_name[];
extern const char *const erp_count_name[ERP_COUNT_KINDS];

typedef struct {
    int64_t ns;
    bool high;
} ErpChange;

typedef struct {
    ErpState state;
    bool line_high;         /* the mute line: high, the outputs on */
    bool supply;            /* the SoC's supply */
    bool power_switch;      /* the power switch: on (also bit 0 of inputs[27]) */
    bool key;               /* the second key: pressed (also bit 0 of inputs[24]) */
    uint8_t inputs[ERP_INPUTS];   /* the reply's first 32 bytes: the controller's inputs */
    int64_t hold_until;     /* the 10 s timer: out at or after this */
    bool asked;             /* byte 109 bit 0 of the last accepted frame, while muted */
    int64_t unmute_at;      /* while unmuting */
    int64_t off_at;         /* while powering off */
    int64_t switch_off_at;  /* the switch's 100 s, or ERP_NEVER */
    bool seen;              /* a whole transfer since the run started, whatever its check */
    bool deaf;              /* the link just armed: the next frame is not taken */
    int64_t mute_at;        /* while powering off: the line low at or after this */
    bool restart;           /* the run ends in a start again, not standby; or, in standby,
                             * the key or the switch has woken it: the supply comes back */
    bool fault;             /* a blocking byte 111 or the firmware update asked */
    uint8_t latch;          /* byte 111 */
    uint8_t last[ERP_FRAME];
    bool have_last;
    ErpChange log[ERP_LOG];
    uint32_t log_len;
    uint32_t count[ERP_COUNT_KINDS];
    uint32_t handed;        /* the far end's replies taken since the machine's start */
    uint32_t carried;       /* and the last of them that stood through a whole transfer */
    uint32_t sending_n;     /* the last of them as the transfer on the link now began */
} Erp;

/* At the machine's start, `now`: the 10 s timer has `hold_ns` left (0: already out, as on a
 * deck, where it ran out before Linux binds); the switch on. */
void erp_init(Erp *e, int64_t now, int64_t hold_ns);
/* The 10 s timer set to end `hold_ns` after `now`. */
void erp_hold(Erp *e, int64_t now, int64_t hold_ns);
/* A transfer begins: the chip select has gone low. */
void erp_select(Erp *e);
/* What a transfer of `n` bytes sent; the timers are brought to `now` first. */
void erp_frame(Erp *e, const uint8_t *frame, size_t n, int64_t now);
/* The timers brought to `now`. */
void erp_advance(Erp *e, int64_t now);
/* When a timer next does something, or ERP_NEVER. */
int64_t erp_next(const Erp *e);
void erp_set_switch(Erp *e, bool on, int64_t now);
void erp_set_key(Erp *e, bool pressed);
/* Every input at once, as the reply's first 32 bytes: the switch and the second key taken
 * from their bits, the rest passed to the reply as they are. */
void erp_set_inputs(Erp *e, const uint8_t inputs[ERP_INPUTS], int64_t now);
/* The supply back after standby: the SoC powered up, its reset released at `now`. */
void erp_power_up(Erp *e, int64_t now);
/* For a test, at the machine's start: running muted, running released (the line high), or
 * standby, with the 10 s timer out. */
void erp_place(Erp *e, ErpState state, int64_t now);
/* Whether the last accepted frame's light blocks are all zero. */
bool erp_lights_dark(const Erp *e);
/* The standby light: in standby with the switch on the controller lights it; with the
 * supply on, as the last accepted frame's byte 104 bit 0 says; blank in the update. */
bool erp_standby_light(const Erp *e);
/* The last accepted frame's byte 108, 0 before one: the mode of the controller's request
 * and write lines (low in standby whatever it is). */
uint8_t erp_mode(const Erp *e);
/* ERP_REQ, its output to the SoC, with its input ERP_CONT at `cont`: mode 3 copies ERP_CONT,
 * mode 4 holds it high, every other mode low (as the deck runs). */
bool erp_req(const Erp *e, bool cont);
/* ERP_WRITE and ERP_PNL_WRITE, its outputs to the SoC, the mixer and the jogs, and to the
 * panel's microcontroller: mode 5 has both copy ERP_CONT, every other mode low. */
bool erp_write(const Erp *e, bool cont);
/* The reply the next transfer gets. */
void erp_reply(const Erp *e, uint8_t reply[ERP_REPLY]);

#endif
