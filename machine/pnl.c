/*
 * The panel microcontroller on its link: pnl.h says what it does and from where.
 *
 * Copyright (c) 2026 Colin Jones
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

/*
 * The interval between two reads of the select, measured by executing the firmware with its
 * mixer link carrying random lights every 4 ms, 250 ns an instruction in its handlers
 * (the mculink errors remediation session, 2026-12-06, vault runs/xz-linux/
 * 20261206-panel-cs-sampling, poll_mix.isr250.h25.b1.log: 154,329 intervals in 1 us
 * buckets, min 125.5, mean 129.6, max 144.0 us). Drawn by weight, uniform within a bucket, from a fixed seed so runs repeat.
 */
static const struct {
    int32_t from, to;           /* ns */
    uint32_t weight;
} pnl_intervals[] = {
    { 125500, 126000, 1546 },
    { 126000, 127000, 6831 },
    { 127000, 128000, 16960 },
    { 128000, 129000, 42245 },
    { 129000, 130000, 31213 },
    { 130000, 131000, 26376 },
    { 131000, 132000, 12963 },
    { 132000, 133000, 1540 },
    { 133000, 134000, 5049 },
    { 134000, 135000, 4368 },
    { 135000, 136000, 3382 },
    { 136000, 137000, 1308 },
    { 137000, 138000, 186 },
    { 138000, 139000, 70 },
    { 139000, 140000, 38 },
    { 142000, 143000, 198 },
    { 143000, 144000, 55 },
    { 144000, 144001, 1 },
};

static uint32_t pnl_draw(PnlPort *q)
{
    /* xorshift32 */
    q->seed ^= q->seed << 13;
    q->seed ^= q->seed >> 17;
    q->seed ^= q->seed << 5;
    return q->seed;
}

static int64_t pnl_interval(PnlPort *q)
{
    uint32_t total = 0, r;
    size_t i;

    for (i = 0; i < sizeof(pnl_intervals) / sizeof(pnl_intervals[0]); i++) {
        total += pnl_intervals[i].weight;
    }
    r = pnl_draw(q) % total;
    for (i = 0; r >= pnl_intervals[i].weight; i++) {
        r -= pnl_intervals[i].weight;
    }
    return pnl_intervals[i].from + pnl_draw(q) % (uint32_t)(pnl_intervals[i].to - pnl_intervals[i].from);
}

void pnl_port_reset(PnlPort *q, int64_t now)
{
    memset(q, 0, sizeof(*q));
    q->seed = PNL_SEED;
    q->next_sample = now + pnl_interval(q);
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
    if (!low && q->highs >= 4 && now - q->next_sample > 64 * PNL_TICK_MEAN_NS) {
        /* high and enabled for long: no sample changes anything; skipped by the mean, the
         * draws resumed after */
        q->next_sample += (now - q->next_sample) / PNL_TICK_MEAN_NS * PNL_TICK_MEAN_NS;
    }
    while (q->next_sample <= now) {
        pnl_port_sample(q, low);
        q->next_sample += pnl_interval(q);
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
