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

void pnl_port_reset(PnlPort *q, int64_t now)
{
    memset(q, 0, sizeof(*q));
    q->next_sample = now + PNL_TICK_NS;
}

static void pnl_port_sample(PnlPort *q, bool low)
{
    if (low) {
        q->highs = 0;
        return;
    }
    if (q->highs >= 4) {
        return;
    }
    q->highs++;
    if (q->highs == 3) {
        /* armed: transmit and receive off, the DMA set, the reply's first byte loaded */
        q->hw_on = false;
        q->dma_live = true;
        q->count = 0;
    } else if (q->highs == 4) {
        q->hw_on = true;
    }
}

void pnl_port_advance(PnlPort *q, int64_t now, bool low)
{
    if (now < q->next_sample) {
        return;
    }
    if (!low && q->highs >= 4) {
        /* high and enabled: no sample changes anything; the phase kept */
        q->next_sample += (now - q->next_sample) / PNL_TICK_NS * PNL_TICK_NS;
    }
    while (q->next_sample <= now) {
        pnl_port_sample(q, low);
        q->next_sample += PNL_TICK_NS;
    }
}

void pnl_port_select(PnlPort *q, int64_t now)
{
    pnl_port_advance(q, now, false);
    /* what the period gets is the port's state as it begins: a low sample during it
     * changes no hardware */
    q->period_open = false;
    q->period_ok = q->hw_on && q->dma_live;
    /* enabled with its DMA spent and its count still at four: no sample has seen the
     * select low since the port was enabled, so nothing will re-arm it */
    q->period_unseen = !q->period_ok && q->hw_on && q->highs >= 4;
}

void pnl_port_release(PnlPort *q, int64_t now)
{
    pnl_port_advance(q, now, true);
    q->period_open = false;
}

uint8_t pnl_port_byte(PnlPort *q, Pnl *p, int64_t now, uint8_t in)
{
    uint8_t out;

    pnl_port_advance(q, now, true);
    if (!q->period_open) {
        /* counted at its first byte: a select with nothing clocked is no transfer */
        q->period_open = true;
        if (!q->period_ok) {
            if (q->period_unseen) {
                q->unseen++;
            } else {
                q->missed++;
            }
        }
    }
    if (!q->hw_on || !q->dma_live) {
        return 0;
    }
    out = p->reply[q->count];
    q->in[q->count++] = in;
    if (q->count == PNL_FRAME) {
        q->dma_live = false;
        pnl_frame(p, q->in, PNL_FRAME);
    }
    return out;
}
