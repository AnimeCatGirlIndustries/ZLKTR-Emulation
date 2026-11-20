/*
 * The i.MX6's image processing unit, its registers: ipu.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ipu.h"

const char *const ipu_count_name[IPU_COUNT_KINDS] = {
    [IPU_COUNT_READS] = "reads",
    [IPU_COUNT_WRITES] = "writes",
    [IPU_COUNT_NO_REGISTER] = "no-register",
    [IPU_COUNT_MEM_RESETS] = "mem-resets",
    [IPU_COUNT_RESETS] = "resets",
    [IPU_COUNT_FRAMES] = "frames",
    [IPU_COUNT_FLIPS] = "flips",
};

/* The unit's blocks: where each begins and how long it is. */
static const struct {
    uint32_t base, size;
} ipu_blocks[] = {
    { IPU_CM, 0x8000 }, { IPU_IDMAC, 0x8000 }, { IPU_DP, 0x8000 }, { IPU_IC, 0x8000 },
    { IPU_IRT, 0x8000 }, { IPU_CSI0, 0x8000 }, { IPU_CSI1, 0x8000 }, { IPU_DI0, 0x8000 },
    { IPU_DI1, 0x8000 }, { IPU_SMFC, 0x8000 }, { IPU_DC, 0x8000 }, { IPU_DMFC, 0x8000 },
    { IPU_VDI, 0x8000 }, { IPU_CPMEM, 0x10000 }, { IPU_LUT, 0x20000 }, { IPU_SRM, 0x20000 },
    { IPU_TPM, 0x20000 }, { IPU_DC_TEMPLATE, 0x20000 },
};

static bool ipu_is_register(uint32_t offset)
{
    if (offset >= IPU_REGION) {
        return false;
    }
    for (size_t i = 0; i < sizeof(ipu_blocks) / sizeof(ipu_blocks[0]); i++) {
        if (offset >= ipu_blocks[i].base && offset - ipu_blocks[i].base < ipu_blocks[i].size) {
            return true;
        }
    }
    return false;
}

static bool ipu_is_int_stat(uint32_t offset)
{
    return offset >= IPU_INT_STAT && offset < IPU_INT_STAT + 4 * IPU_INT_REGISTERS;
}

/* For a buffer-ready register, the bit of IPU_GPR that turns a written one to clearing. */
static uint32_t ipu_ready_select(uint32_t offset)
{
    switch (offset) {
    case IPU_CHA_BUF0_RDY:
        return 1u << 28;
    case IPU_CHA_BUF0_RDY + 4:
        return 1u << 29;
    case IPU_CHA_BUF1_RDY:
        return 1u << 30;
    case IPU_CHA_BUF1_RDY + 4:
        return 1u << 31;
    case IPU_CHA_BUF2_RDY:
        return 1u << 20;
    case IPU_CHA_BUF2_RDY + 4:
        return 1u << 21;
    default:
        return 0;
    }
}

/* A frame's end on a display plane's channel: the buffer it is not scanning out is taken
 * if it is ready. */
static void ipu_take_buffer(Ipu *s, unsigned channel)
{
    uint32_t bit = 1u << channel;
    uint32_t *current = &s->words[IPU_CHA_CUR_BUF / 4];
    uint32_t *ready;

    if (!(s->words[IPU_IDMAC_CHA_EN / 4] & bit)) {
        return;
    }
    if (!(s->words[IPU_CHA_DB_MODE_SEL / 4] & bit)) {
        /* one buffer: taken again when marked ready */
        if (s->words[IPU_CHA_BUF0_RDY / 4] & bit) {
            s->words[IPU_CHA_BUF0_RDY / 4] &= ~bit;
            s->count[IPU_COUNT_FLIPS]++;
        }
        return;
    }
    ready = &s->words[(*current & bit ? IPU_CHA_BUF0_RDY : IPU_CHA_BUF1_RDY) / 4];
    if (*ready & bit) {
        *ready &= ~bit;
        *current ^= bit;
        s->count[IPU_COUNT_FLIPS]++;
    }
}

void ipu_init(Ipu *s, uint32_t *words)
{
    memset(s, 0, sizeof(*s));
    s->words = words;
    memset(words, 0, IPU_REGION);
}

void ipu_reset(Ipu *s)
{
    memset(s->words, 0, IPU_REGION);
    s->count[IPU_COUNT_RESETS]++;
}

uint32_t ipu_read(Ipu *s, uint32_t offset)
{
    offset &= ~3u;
    if (!ipu_is_register(offset)) {
        s->count[IPU_COUNT_NO_REGISTER]++;
        return 0;
    }
    s->count[IPU_COUNT_READS]++;
    return s->words[offset / 4];
}

void ipu_write(Ipu *s, uint32_t offset, uint32_t value)
{
    offset &= ~3u;
    if (!ipu_is_register(offset)) {
        s->count[IPU_COUNT_NO_REGISTER]++;
        return;
    }
    s->count[IPU_COUNT_WRITES]++;
    if (ipu_is_int_stat(offset)) {
        s->words[offset / 4] &= ~value;
        return;
    }
    if (offset >= IPU_CHA_CUR_BUF && offset < IPU_CHA_CUR_BUF + 8) {
        /* a one puts the channel back on buffer 0 */
        s->words[offset / 4] &= ~value;
        return;
    }
    if (ipu_ready_select(offset)) {
        if (s->words[IPU_GPR / 4] & ipu_ready_select(offset)) {
            s->words[offset / 4] &= ~value;
        } else {
            s->words[offset / 4] |= value;
        }
        return;
    }
    if (offset == IPU_MEM_RST && (value & IPU_MEM_RST_START)) {
        /* done at once: the bit reads clear, the memories it names are as after a reset,
         * which for a model that keeps none of them is nothing more */
        s->count[IPU_COUNT_MEM_RESETS]++;
        value &= ~IPU_MEM_RST_START;
    }
    s->words[offset / 4] = value;
}

bool ipu_scanning(const Ipu *s)
{
    return (s->words[IPU_CONF / 4] & (IPU_CONF_DI0_EN | IPU_CONF_DI1_EN)) &&
           (s->words[IPU_IDMAC_CHA_EN / 4] & IPU_DISPLAY_CHANNELS);
}

void ipu_frame(Ipu *s)
{
    ipu_frames(s, 1);
}

void ipu_frames(Ipu *s, uint32_t n)
{
    if (!n || !(s->words[IPU_CONF / 4] & (IPU_CONF_DI0_EN | IPU_CONF_DI1_EN)) ||
        !(s->words[IPU_IDMAC_CHA_EN / 4] & (1u << IPU_CHANNEL_BG))) {
        return;
    }
    s->count[IPU_COUNT_FRAMES] += n;
    ipu_take_buffer(s, IPU_CHANNEL_BG);
    ipu_take_buffer(s, IPU_CHANNEL_FG);
    /* end of frame of channel 23: bit 23 of the first status register */
    s->words[IPU_INT_STAT / 4] |= 1u << IPU_CHANNEL_BG;
}

static bool ipu_line(const Ipu *s, unsigned first, unsigned last)
{
    for (unsigned n = first; n <= last; n++) {
        if (s->words[IPU_INT_STAT / 4 + n] & s->words[IPU_INT_CTRL / 4 + n]) {
            return true;
        }
    }
    return false;
}

/* registers 1 to 4 and 11 to 15 are indices 0 to 3 and 10 to 14 */
bool ipu_sync_line(const Ipu *s)
{
    return ipu_line(s, 0, 3) || ipu_line(s, 10, 14);
}

bool ipu_error_line(const Ipu *s)
{
    return ipu_line(s, 4, 9);
}
