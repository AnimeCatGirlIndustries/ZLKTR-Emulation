/*
 * The panel microcontroller (PNL, an M16C/64A) as its firmware behaves on its link to the
 * SoC, with no QEMU in it. Source: xz-linux's xz/docs/mculink/spec/panel.md (branch
 * xdj-xz/7.3, 06a087102d2a), from a static read of its firmware, the service manual and two
 * traced stock starts:
 *   - a 20-byte transfer framed by the chip select; the check, CRC-16/X-25 over bytes 0 to
 *     15 at 16 and 17, high byte first; 18 and 19 zero and not looked at;
 *   - a frame whose check fails (zeros among them) changes nothing; a shorter transfer
 *     changes nothing and the next starts a frame afresh;
 *   - the reply echoes the last accepted frame's bytes 0 to 11 (zero until the first one),
 *     then 01 00 (a constant), byte 14 bit 0 the level of the power controller's line into
 *     this controller (ERP_PNL_WRITE) taken when the frame arrived, 15 zero, the check, two
 *     zeros. It is built after an accepted frame and goes out with the next transfer, so the
 *     transfer that brought the frame is answered with the reply as it stood before;
 *   - no control reaches the SoC through this link; nothing times out.
 * Its state is reset only by the main supply going and coming, not by the SoC's reset.
 * Not modelled: its loader (a controller with empty data flash), the select's sampling in
 * its scan cycle, an update.
 *
 * Copyright (c) the xzii authors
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
    uint32_t short_transfers;
} Pnl;

/* The main supply coming: echo zero, the reply as after a reset. */
void pnl_reset(Pnl *p);
/* A transfer of `n` bytes ended; the reply for the next one is built from it. */
void pnl_frame(Pnl *p, const uint8_t *frame, size_t n);

#endif
