/*
 * The panel microcontroller (PNL, an M16C/64A) as its firmware behaves on its link to the
 * SoC, with no QEMU in it. Source: xz-linux's xz/docs/mculink/spec/panel.md (branch
 * xdj-xz/7.3, 06a087102d2a), from a static read of its firmware, the service manual and two
 * traced stock starts:
 *   - a 20-byte transfer framed by the chip select; the check, CRC-16/X-25 over bytes 0 to
 *     15 at 16 and 17, high byte first; 18 and 19 zero and not looked at;
 *   - a frame whose check fails (zeros among them) changes nothing; a shorter transfer's
 *     bytes stay in the port's count until it is armed again (below), which a select
 *     period's gap normally gives;
 *   - the reply echoes the last accepted frame's bytes 0 to 11 (zero until the first one),
 *     then 01 00 (a constant), byte 14 bit 0 the level of the power controller's line into
 *     this controller (ERP_PNL_WRITE) taken when the frame arrived, 15 zero, the check, two
 *     zeros. It is built after an accepted frame and goes out with the next transfer, so the
 *     transfer that brought the frame is answered with the reply as it stood before;
 *   - no control reaches the SoC through this link; nothing times out.
 * Its state is reset only by the main supply going and coming, not by the SoC's reset.
 *
 * Its port (PnlPort), from the firmware's listing (vault runs/xz-linux/
 * 20261205-panel-firmware-read/listing.txt, read by the mculink errors remediation session,
 * 2026-12-06): the select, CS1, is read only in the third phase of its scan tick, a timer
 * interrupt of three phases of 10, 100 and 10 us (counts 30, 300 and 30 at 3 MHz), each
 * loaded at its handler's entry, so the samples are 120 us apart plus the handlers' latency:
 * 125.5 to 144 us, drawn from the interval measured by executing the firmware (pnl.c). A sample that reads the select
 * low clears the port's software flags and its count, nothing in the hardware; one that reads
 * it high counts: the third arms the port (the UART's transmit and receive off, the DMA set
 * for the 20 bytes in and the reply out, the reply's first byte loaded), the fourth enables
 * it (transmit and receive on). A frame is the DMA's 20 bytes: when they are in, the check is
 * made (pnl_frame) and nothing re-arms the port, which takes a sample of the select low and
 * three high again. Bytes clocked while the port is not enabled and armed are answered with
 * zeros and not taken. So a select period is answered with zeros when it begins before the
 * fourth high sample after the last low one ("missed"), or when no sample saw the select of
 * the period before low, as a select shorter than the interval can fall between two
 * ("unseen").
 * Not modelled: its loader (a controller with empty data flash), an update; the stretch of
 * the interval by the key grid, the encoder and the XPAD, which stock's trace shows (the
 * re-arm's edge 0.1 to 0.2 ms later there than in the harness).
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_PNL_H
#define HW_ARM_XDJ_XZ_PNL_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

#define PNL_FRAME 20
#define PNL_CHECKED 16
#define PNL_ECHO 12

typedef struct {
    uint8_t echo[PNL_ECHO];
    bool write;                 /* ERP_PNL_WRITE, as a test sets it */
    bool write_taken;           /* its level when the last accepted frame arrived */
    uint8_t reply[PNL_FRAME];   /* what the next transfer gets */
    uint32_t accepted;
    uint32_t refused;
} Pnl;

#define PNL_TICK_NS 120000          /* the scan tick's counts: 10 + 100 + 10 us */
#define PNL_TICK_MEAN_NS 129600     /* the measured interval's mean, the handlers' latency in */
#define PNL_SEED 0x2545f491u

typedef struct {
    int64_t next_sample;        /* the next phase-2 read of the select */
    uint32_t seed;              /* the draws of the intervals */
    uint8_t highs;              /* high samples since the last low one, up to 4 */
    bool hw_on;                 /* the UART's transmit and receive on (enabled) */
    bool dma_live;              /* armed and its 20 bytes not yet in */
    uint8_t count;              /* bytes in since the port was armed */
    bool period_ok;             /* the select period under way is answered */
    bool period_unseen;         /* and if not, because the last period's low went unseen */
    bool period_open;           /* a select period has begun and had its first byte */
    uint8_t in[PNL_FRAME];
    uint32_t unseen, missed;    /* select periods answered with zeros, by cause */
} PnlPort;

/* The supply coming at `now`: the port off, its first sample a tick on. */
void pnl_port_reset(PnlPort *q, int64_t now);
/* The samples up to `now`, the select having been `low` since the last call. */
void pnl_port_advance(PnlPort *q, int64_t now, bool low);
/* The select goes low at `now` (it was high): a period begins. */
void pnl_port_select(PnlPort *q, int64_t now);
/* The select goes high at `now`. */
void pnl_port_release(PnlPort *q, int64_t now);
/* A byte clocked at `now` with the select low: what goes out; a frame's 20th byte makes the
 * check (pnl_frame on `p`). */
uint8_t pnl_port_byte(PnlPort *q, Pnl *p, int64_t now, uint8_t in);

/* The main supply coming: echo zero, the reply as after a reset. */
void pnl_reset(Pnl *p);
/* A transfer of `n` bytes ended; the reply for the next one is built from it. */
void pnl_frame(Pnl *p, const uint8_t *frame, size_t n);

#endif
