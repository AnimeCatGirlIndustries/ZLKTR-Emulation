/*
 * The deck's USB-A hub, its SMBus side: tusb4020.h says what it is.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "tusb4020.h"

const char *const tusb4020_count_name[TUSB4020_COUNT_KINDS] = {
    [TUSB4020_COUNT_WRITES] = "writes",
    [TUSB4020_COUNT_READS] = "reads",
    [TUSB4020_COUNT_UNREAD] = "unread",
    [TUSB4020_COUNT_RELEASES] = "releases",
    [TUSB4020_COUNT_PIN_RESETS] = "pin-resets",
};

/* The registers whose data sheet page was read (docs/reference/usb-hub.md). */
static bool known(uint8_t offset)
{
    switch (offset) {
    case TUSB4020_VID_LSB:
    case TUSB4020_VID_MSB:
    case TUSB4020_PID_LSB:
    case TUSB4020_PID_MSB:
    case TUSB4020_DEVICE_CONFIG:
    case TUSB4020_DEVICE_CONFIG2:
    case TUSB4020_STATUS:
        return true;
    default:
        return false;
    }
}

static void defaults(Tusb4020 *t)
{
    memset(t->reg, 0, sizeof(t->reg));
    /* TI's Vendor ID 0451h (Tables 6-5, 6-6); the Product ID 8027h, read off the unit under our
     * kernel, which writes no ID register (xz-linux, 2026-11-22); the data sheet's contents
     * heading reads 8025h, its page not read */
    t->reg[TUSB4020_VID_LSB] = 0x51;
    t->reg[TUSB4020_VID_MSB] = 0x04;
    t->reg[TUSB4020_PID_LSB] = 0x27;
    t->reg[TUSB4020_PID_MSB] = 0x80;
    /* 1Xh: bit 4 reads 1; ganged and fullPwrMgmtz from their terminals, low on the deck
     * (they are the address straps, and the address is 0x44) */
    t->reg[TUSB4020_DEVICE_CONFIG] = 0x10;
    /* set by hardware on entering SMBus mode */
    t->reg[TUSB4020_STATUS] = TUSB4020_CFG_ACTIVE;
}

void tusb4020_reset(Tusb4020 *t)
{
    defaults(t);
    t->offset = 0;
    t->have_offset = false;
}

void tusb4020_write_begins(Tusb4020 *t)
{
    t->have_offset = false;
}

static void store(Tusb4020 *t, uint8_t offset, uint8_t value)
{
    switch (offset) {
    case TUSB4020_DEVICE_CONFIG:
        /* bit 4 reads 1 and bit 0 reads 0 (Table 6-9) */
        t->reg[offset] = (value | 0x10) & ~0x01;
        break;
    case TUSB4020_STATUS:
        /* bits 7:2 read 0; writing 1 to smbusRst reloads the reset values, which the reset
         * completes at once here; writing 1 to cfgActive clears it; 0 does nothing */
        if (value & TUSB4020_SMBUS_RST) {
            defaults(t);
        } else if ((value & TUSB4020_CFG_ACTIVE) && (t->reg[offset] & TUSB4020_CFG_ACTIVE)) {
            t->reg[offset] &= ~TUSB4020_CFG_ACTIVE;
            t->count[TUSB4020_COUNT_RELEASES]++;
        }
        break;
    default:
        t->reg[offset] = value;
        break;
    }
}

void tusb4020_write(Tusb4020 *t, uint8_t byte)
{
    if (!t->have_offset) {
        t->offset = byte;
        t->have_offset = true;
        return;
    }
    if (!known(t->offset)) {
        t->count[TUSB4020_COUNT_UNREAD]++;
    }
    store(t, t->offset, byte);
    t->count[TUSB4020_COUNT_WRITES]++;
    t->offset++;
}

uint8_t tusb4020_read(Tusb4020 *t)
{
    uint8_t value = t->reg[t->offset];

    if (!known(t->offset)) {
        t->count[TUSB4020_COUNT_UNREAD]++;
    }
    t->count[TUSB4020_COUNT_READS]++;
    t->offset++;
    return value;
}

bool tusb4020_released(const Tusb4020 *t)
{
    return !(t->reg[TUSB4020_STATUS] & TUSB4020_CFG_ACTIVE);
}

uint16_t tusb4020_vendor(const Tusb4020 *t)
{
    return (uint16_t)(t->reg[TUSB4020_VID_MSB] << 8 | t->reg[TUSB4020_VID_LSB]);
}

uint16_t tusb4020_product(const Tusb4020 *t)
{
    return (uint16_t)(t->reg[TUSB4020_PID_MSB] << 8 | t->reg[TUSB4020_PID_LSB]);
}
