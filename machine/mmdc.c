/*
 * The i.MX6's DDR memory controller: see mmdc.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "mmdc.h"

const char *const mmdc_count_name[MMDC_COUNT_KINDS] = {
    [MMDC_COUNT_NO_REGISTER] = "no-register",
    [MMDC_COUNT_CALIBRATIONS] = "calibrations",
};

/* The block's registers are at 0x000 to 0x040, 0x400 to 0x410 and 0x800 to 0x8c0. */
static bool is_register(uint32_t offset)
{
    if (offset & 3) {
        return false;
    }
    return offset <= 0x040 || (offset >= 0x400 && offset <= 0x410) ||
           (offset >= 0x800 && offset <= 0x8c0);
}

void mmdc_reset(Mmdc *m)
{
    memset(m->reg, 0, sizeof(m->reg));
}

uint32_t mmdc_read(Mmdc *m, uint32_t offset)
{
    if (!is_register(offset)) {
        m->count[MMDC_COUNT_NO_REGISTER]++;
        return 0;
    }
    return m->reg[offset / 4];
}

/* Bits of `value` that start something which is over at once: they read back clear. */
static uint32_t started(Mmdc *m, uint32_t value, uint32_t start_bits)
{
    if (value & start_bits) {
        m->count[MMDC_COUNT_CALIBRATIONS]++;
    }
    return value & ~start_bits;
}

void mmdc_write(Mmdc *m, uint32_t offset, uint32_t value)
{
    if (!is_register(offset)) {
        m->count[MMDC_COUNT_NO_REGISTER]++;
        return;
    }
    switch (offset) {
    case MMDC_MDSCR:
        /* a configuration request is acknowledged for as long as it stands */
        value &= ~MMDC_MDSCR_CON_ACK;
        if (value & MMDC_MDSCR_CON_REQ) {
            value |= MMDC_MDSCR_CON_ACK;
        }
        break;
    case MMDC_MDMISC:
        value &= ~MMDC_MDMISC_RST;
        break;
    case MMDC_MAPSR:
        value &= ~(MMDC_MAPSR_REQUESTS << MMDC_MAPSR_ACK_SHIFT);
        value |= (value & MMDC_MAPSR_REQUESTS) << MMDC_MAPSR_ACK_SHIFT;
        break;
    case MMDC_MPZQHWCTRL:
        value = started(m, value, MMDC_MPZQHWCTRL_ZQ_HW_FOR);
        break;
    case MMDC_MPWLGCR:
        value = started(m, value, MMDC_MPWLGCR_START) & ~MMDC_MPWLGCR_ERRORS;
        break;
    case MMDC_MPDGCTRL0:
        value = started(m, value, MMDC_MPDGCTRL0_START) & ~MMDC_MPDGCTRL0_ERROR;
        break;
    case MMDC_MPRDDLHWCTL:
    case MMDC_MPWRDLHWCTL:
        value = started(m, value, MMDC_MPDLHWCTL_START) & ~MMDC_MPDLHWCTL_ERRORS;
        break;
    case MMDC_MPSWDAR0:
        /* a dummy read compares what it reads with what the dummy write put there: equal */
        if (value & MMDC_MPSWDAR0_READ) {
            value |= MMDC_MPSWDAR0_EQUAL;
        } else {
            value = (value & ~MMDC_MPSWDAR0_EQUAL) | (m->reg[offset / 4] & MMDC_MPSWDAR0_EQUAL);
        }
        value = started(m, value, MMDC_MPSWDAR0_START);
        break;
    case MMDC_MPMUR0:
        value &= ~MMDC_MPMUR0_FRC_MSR;
        break;
    default:
        break;
    }
    m->reg[offset / 4] = value;
}
