/*
 * The panel microcontroller on its link: pnl.h says what it does and from where.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: MIT
 */

#include "pnl.h"
#include "mcu_check.h"

static void pnl_build(Pnl *p)
{
    uint16_t crc;

    memset(p->reply, 0, sizeof(p->reply));
    memcpy(p->reply, p->echo, PNL_ECHO);
    p->reply[12] = 0x01;
    p->reply[13] = 0x00;
    p->reply[14] = p->write_taken;
    crc = mcu_check_crc(p->reply, PNL_CHECKED);
    p->reply[16] = crc >> 8;
    p->reply[17] = crc & 0xff;
}

void pnl_reset(Pnl *p)
{
    bool write = p->write;

    memset(p, 0, sizeof(*p));
    p->write = write;
    pnl_build(p);
}

void pnl_frame(Pnl *p, const uint8_t *frame, size_t n)
{
    if (n < PNL_FRAME) {
        p->short_transfers++;
        return;
    }
    if (mcu_check_crc(frame, PNL_CHECKED) != (uint16_t)(frame[PNL_CHECKED] << 8 | frame[PNL_CHECKED + 1])) {
        p->refused++;
        return;
    }
    p->accepted++;
    memcpy(p->echo, frame, PNL_ECHO);
    p->write_taken = p->write;
    pnl_build(p);
}
