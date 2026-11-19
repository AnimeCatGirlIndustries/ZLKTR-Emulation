/*
 * The i.MX6's APBH bridge DMA engine: see apbh.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "apbh.h"

const char *const apbh_count_name[APBH_COUNT_KINDS] = {
    [APBH_COUNT_NO_REGISTER] = "no-register",
    [APBH_COUNT_READ_ONLY] = "read-only",
    [APBH_COUNT_NO_DEVICE] = "no-device",
    [APBH_COUNT_SENSE] = "sense",
    [APBH_COUNT_CHAIN_TOO_LONG] = "chain-too-long",
    [APBH_COUNT_BUS_ERROR] = "bus-error",
    [APBH_COUNT_TERMINATED] = "terminated",
};

/* CHn_DEBUG1's state machine field for each state, from the manual's table. */
static const uint8_t state_code[] = {
    [APBH_IDLE] = 0x00,
    [APBH_ENDED] = 0x1e,      /* CHECK_WAIT */
    [APBH_WAIT_READY] = 0x1f, /* WAIT_READY */
    [APBH_WAIT_END] = 0x15,   /* WAIT_END */
    [APBH_HALTED] = 0x1d,     /* HALT_AFTER_TERM */
};

static void count(Apbh *a, ApbhCount what)
{
    a->count[what]++;
}

static uint32_t le32(const uint8_t *bytes)
{
    return bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
           ((uint32_t)bytes[3] << 24);
}

/* Registers and channels as they come out of reset; what is attached stays. */
static void reset_block(Apbh *a)
{
    a->ctrl0 = APBH_CTRL0_RESET;
    a->ctrl1 = 0;
    a->ctrl2 = 0;
    a->channel_ctrl = 0;
    a->devsel = 0;
    a->burst_size = APBH_BURST_SIZE_RESET;
    a->debug = 0;
    for (int n = 0; n < APBH_CHANNELS; n++) {
        ApbhChannel *c = &a->channel[n];

        c->state = APBH_IDLE;
        c->curcmdar = 0;
        c->nxtcmdar = 0;
        c->cmd = 0;
        c->bar = 0;
        c->semaphore = 0;
        c->terminated = false;
        c->run_length = 0;
    }
}

void apbh_init(Apbh *a, const ApbhMemory *memory, void *memory_opaque)
{
    memset(a, 0, sizeof(*a));
    a->memory = memory;
    a->memory_opaque = memory_opaque;
    reset_block(a);
}

void apbh_reset(Apbh *a)
{
    reset_block(a);
}

void apbh_attach(Apbh *a, unsigned channel, const ApbhDevice *device, void *opaque)
{
    a->channel[channel].device = device;
    a->channel[channel].device_opaque = opaque;
}

bool apbh_irq(const Apbh *a)
{
    uint32_t complete = a->ctrl1 & (a->ctrl1 >> 16) & 0xffff;
    /* the manual gives the error interrupt no enable of its own */
    uint32_t error = a->ctrl2 & 0xffff;

    return (complete | error) != 0;
}

/* The block or the channel is held: in reset, clock-gated or frozen. */
static bool held(const Apbh *a, unsigned n)
{
    return (a->ctrl0 & (APBH_CTRL0_SFTRST | APBH_CTRL0_CLKGATE)) || (a->ctrl0 & (1u << n)) ||
           (a->channel_ctrl & (1u << n));
}

/* Stop the channel with its error interrupt; only a channel reset restarts it. */
static void halt(Apbh *a, unsigned n, bool bus_error)
{
    a->ctrl2 |= 1u << n;
    if (bus_error) {
        a->ctrl2 |= 1u << (16 + n);
    } else {
        a->ctrl2 &= ~(1u << (16 + n));
    }
    a->channel[n].state = APBH_HALTED;
    a->channel[n].run_length = 0;
}

/*
 * The peripheral ended the command early. True if that halts the channel; otherwise the
 * structure completes as if its count had run out.
 */
static bool terminated(Apbh *a, unsigned n)
{
    ApbhChannel *c = &a->channel[n];

    count(a, APBH_COUNT_TERMINATED);
    c->terminated = true;
    if (c->cmd & APBH_CMD_HALT_ON_TERMINATE) {
        halt(a, n, false);
        return true;
    }
    a->ctrl2 |= 1u << n;
    a->ctrl2 &= ~(1u << (16 + n));
    return false;
}

/* Fetch the command structure the channel points at. False is a bus error. */
static bool load(Apbh *a, unsigned n)
{
    ApbhChannel *c = &a->channel[n];
    uint8_t words[12];

    if (!a->memory->read(a->memory_opaque, c->nxtcmdar, words, sizeof(words))) {
        return false;
    }
    c->curcmdar = c->nxtcmdar;
    c->nxtcmdar = le32(words);
    c->cmd = le32(words + 4);
    c->bar = le32(words + 8);
    c->terminated = false;
    return true;
}

/* Run the loaded structure: its PIO words, then its transfer. False if the channel halted. */
static bool execute(Apbh *a, unsigned n)
{
    ApbhChannel *c = &a->channel[n];
    unsigned pio = (c->cmd & APBH_CMD_PIO_MASK) >> APBH_CMD_PIO_SHIFT;
    uint32_t length = c->cmd >> APBH_CMD_COUNT_SHIFT;
    uint32_t done = 0;

    if (pio) {
        uint8_t words[4 * APBH_PIO_WORDS_MAX];

        if (!a->memory->read(a->memory_opaque, c->curcmdar + 12, words, 4 * pio)) {
            count(a, APBH_COUNT_BUS_ERROR);
            halt(a, n, true);
            return false;
        }
        for (unsigned i = 0; i < pio; i++) {
            c->device->pio(c->device_opaque, i, le32(words + 4 * i));
        }
        c->device->kick(c->device_opaque);
    }

    switch (c->cmd & APBH_CMD_COMMAND) {
    case APBH_CMD_NO_XFER:
        return true;

    case APBH_CMD_SENSE:
        /* A conditional branch: on with the next structure if the peripheral's sense line
         * is false, to the one the buffer address points at if it is true. The reference
         * manual states the direction both ways; this is the one its examples and the
         * controller's own description of the line agree on
         * (docs/components/emulator/reference/nand/soc-registers.md, DMA_SENSE). */
        if (c->device->sense(c->device_opaque)) {
            count(a, APBH_COUNT_SENSE);
            c->nxtcmdar = c->bar;
        }
        return true;

    case APBH_CMD_WRITE:
    case APBH_CMD_READ: {
        bool to_memory = (c->cmd & APBH_CMD_COMMAND) == APBH_CMD_WRITE;

        if (length == 0) {
            length = 0x10000;
        }
        while (done < length) {
            uint32_t step = length - done < APBH_CHUNK ? length - done : APBH_CHUNK;
            uint32_t moved;

            if (to_memory) {
                moved = c->device->to_memory(c->device_opaque, a->bounce, step);
                if (moved && !a->memory->write(a->memory_opaque, c->bar + done, a->bounce, moved)) {
                    count(a, APBH_COUNT_BUS_ERROR);
                    halt(a, n, true);
                    return false;
                }
            } else {
                if (!a->memory->read(a->memory_opaque, c->bar + done, a->bounce, step)) {
                    count(a, APBH_COUNT_BUS_ERROR);
                    halt(a, n, true);
                    return false;
                }
                moved = c->device->from_memory(c->device_opaque, a->bounce, step);
            }
            done += moved;
            if (moved < step) {
                return !terminated(a, n);
            }
        }
        return true;
    }
    default:
        return true;
    }
}

/* Let a channel run until it ends, waits or is held. */
static void run(Apbh *a, unsigned n)
{
    ApbhChannel *c = &a->channel[n];

    for (;;) {
        if (held(a, n)) {
            return;
        }
        switch (c->state) {
        case APBH_ENDED:
        case APBH_HALTED:
            return;

        case APBH_IDLE:
            if (c->semaphore == 0) {
                return;
            }
            if (!c->device) {
                count(a, APBH_COUNT_NO_DEVICE);
                halt(a, n, false);
                return;
            }
            if (++c->run_length > APBH_CHAIN_MAX) {
                count(a, APBH_COUNT_CHAIN_TOO_LONG);
                halt(a, n, true);
                return;
            }
            if (!load(a, n)) {
                count(a, APBH_COUNT_BUS_ERROR);
                halt(a, n, true);
                return;
            }
            c->state = APBH_WAIT_READY;
            break;

        case APBH_WAIT_READY:
            if ((c->cmd & APBH_CMD_WAIT4READY) && !c->device->ready(c->device_opaque)) {
                return;
            }
            if (!execute(a, n)) {
                return;
            }
            c->state = APBH_WAIT_END;
            break;

        case APBH_WAIT_END: {
            ApbhDeviceState device = c->device->state(c->device_opaque);

            if (device == APBH_DEVICE_TERMINATED && !c->terminated) {
                if (terminated(a, n)) {
                    return;
                }
            } else if (device == APBH_DEVICE_BUSY && (c->cmd & APBH_CMD_WAIT4END)) {
                return;
            }
            if ((c->cmd & APBH_CMD_DEC_SEM) && c->semaphore) {
                c->semaphore--;
            }
            if (c->cmd & APBH_CMD_IRQ) {
                a->ctrl1 |= 1u << n;
            }
            /* a sense command goes on whatever its CHAIN bit says: both its pointers are
             * chain pointers */
            if (!(c->cmd & APBH_CMD_CHAIN) && (c->cmd & APBH_CMD_COMMAND) != APBH_CMD_SENSE) {
                c->state = APBH_ENDED;
                c->run_length = 0;
                return;
            }
            /* with a successor: on, unless the semaphore has just run out */
            c->state = APBH_IDLE;
            if (c->semaphore == 0) {
                c->run_length = 0;
            }
            break;
        }
        default:
            return;
        }
    }
}

static void run_all(Apbh *a)
{
    for (unsigned n = 0; n < APBH_CHANNELS; n++) {
        run(a, n);
    }
}

void apbh_poke(Apbh *a, unsigned channel)
{
    run(a, channel);
}

static void reset_channel(Apbh *a, unsigned n)
{
    ApbhChannel *c = &a->channel[n];

    c->state = APBH_IDLE;
    c->curcmdar = 0;
    c->nxtcmdar = 0;
    c->cmd = 0;
    c->bar = 0;
    c->semaphore = 0;
    c->terminated = false;
    c->run_length = 0;
}

/* The value a write through a register's set, clear or toggle alias leaves. */
static uint32_t sct(uint32_t old, unsigned alias, uint32_t value)
{
    switch (alias) {
    case 0x4:
        return old | value;
    case 0x8:
        return old & ~value;
    case 0xc:
        return old ^ value;
    default:
        return value;
    }
}

uint32_t apbh_read(Apbh *a, uint32_t offset)
{
    switch (offset) {
    case APBH_CTRL0:
        return a->ctrl0;
    case APBH_CTRL1:
        return a->ctrl1;
    case APBH_CTRL2:
        return a->ctrl2;
    case APBH_CHANNEL_CTRL:
        return a->channel_ctrl;
    case APBH_DEVSEL:
        return a->devsel;
    case APBH_DMA_BURST_SIZE:
        return a->burst_size;
    case APBH_DEBUG:
        return a->debug;
    case APBH_VERSION:
        return APBH_VERSION_VALUE;
    default:
        break;
    }
    if (offset >= APBH_CH0 && offset < APBH_CH0 + APBH_CHANNELS * APBH_CH_STRIDE) {
        const ApbhChannel *c = &a->channel[(offset - APBH_CH0) / APBH_CH_STRIDE];

        switch ((offset - APBH_CH0) % APBH_CH_STRIDE) {
        case APBH_CH_CURCMDAR:
            return c->curcmdar;
        case APBH_CH_NXTCMDAR:
            return c->nxtcmdar;
        case APBH_CH_CMD:
            return c->cmd;
        case APBH_CH_BAR:
            return c->bar;
        case APBH_CH_SEMA:
            return (uint32_t)c->semaphore << 16;
        case APBH_CH_DEBUG1:
            return APBH_DEBUG1_RESET | state_code[c->state];
        case APBH_CH_DEBUG2:
            return 0;
        default:
            break;
        }
    }
    count(a, APBH_COUNT_NO_REGISTER);
    return 0;
}

void apbh_write(Apbh *a, uint32_t offset, uint32_t value)
{
    /* the four control registers and their set, clear and toggle aliases */
    if (offset < APBH_DEVSEL) {
        unsigned alias = offset & 0xc;

        switch (offset & ~0xcu) {
        case APBH_CTRL0: {
            uint32_t next = sct(a->ctrl0, alias, value) & APBH_CTRL0_MASK;

            if (next & APBH_CTRL0_SFTRST) {
                /* held in reset: everything back to its default, and the clock gated */
                reset_block(a);
            } else {
                a->ctrl0 = next;
            }
            run_all(a);
            return;
        }
        case APBH_CTRL1:
            a->ctrl1 = sct(a->ctrl1, alias, value);
            return;
        case APBH_CTRL2: {
            /* software clears the error interrupts; each takes its status bit with it */
            uint32_t irq = sct(a->ctrl2, alias, value) & 0xffff;

            a->ctrl2 = irq | (a->ctrl2 & (irq << 16));
            return;
        }
        case APBH_CHANNEL_CTRL: {
            uint32_t next = sct(a->channel_ctrl, alias, value);

            /* a reset bit clears itself once the channel is cleared */
            for (unsigned n = 0; n < APBH_CHANNELS; n++) {
                if (next & (1u << (16 + n))) {
                    reset_channel(a, n);
                }
            }
            a->channel_ctrl = next & 0xffff;
            run_all(a);
            return;
        }
        default:
            return;
        }
    }

    switch (offset) {
    case APBH_DEVSEL:
        a->devsel = value;
        return;
    case APBH_DMA_BURST_SIZE:
        a->burst_size = value;
        return;
    case APBH_DEBUG:
        a->debug = value & 1;
        return;
    case APBH_VERSION:
        count(a, APBH_COUNT_READ_ONLY);
        return;
    default:
        break;
    }
    if (offset >= APBH_CH0 && offset < APBH_CH0 + APBH_CHANNELS * APBH_CH_STRIDE) {
        unsigned n = (offset - APBH_CH0) / APBH_CH_STRIDE;
        ApbhChannel *c = &a->channel[n];

        switch ((offset - APBH_CH0) % APBH_CH_STRIDE) {
        case APBH_CH_NXTCMDAR:
            c->nxtcmdar = value;
            return;
        case APBH_CH_CMD:
            c->cmd = value;
            return;
        case APBH_CH_BAR:
            c->bar = value;
            return;
        case APBH_CH_SEMA: {
            unsigned sum = c->semaphore + (value & 0xff);

            c->semaphore = sum > 0xff ? 0xff : (uint8_t)sum;
            /* an ended chain starts again from the next-command register */
            if ((value & 0xff) && c->state == APBH_ENDED) {
                c->state = APBH_IDLE;
            }
            run(a, n);
            return;
        }
        case APBH_CH_CURCMDAR:
        case APBH_CH_DEBUG1:
        case APBH_CH_DEBUG2:
            count(a, APBH_COUNT_READ_ONLY);
            return;
        default:
            break;
        }
    }
    count(a, APBH_COUNT_NO_REGISTER);
}
