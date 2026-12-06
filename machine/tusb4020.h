/*
 * The deck's USB-A hub, a TI TUSB4020BI, its SMBus side, with no QEMU in it: the
 * configuration registers the host writes while the hub waits, and whether the hub has been
 * released onto its upstream port. docs/reference/usb-hub.md says what each value is from.
 *
 * Strapped as on the deck (SMBus target at 0x44: GANGED/SMBA2 and FULLPWRMGMTz/SMBA1 low),
 * the hub sets cfgActive (0xF8 bit 0) when it leaves reset and does not connect upstream
 * while it is set; the host clears it by writing 1. smbusRst (bit 1), written 1, loads the
 * registers back to their reset values, cfgActive set again.
 *
 * The bus: a write is a register offset and then data bytes, each to the next register; a
 * read gives the registers from the offset last written. The data sheet lists only SMBus
 * block read and write; the kernel's driver releases the hub with a byte write (offset,
 * value), and on the unit that releases it (xz-linux's kernel spec). Taking the first byte
 * after the offset as data follows the unit, and a block write's count byte would land in
 * the register itself: that case is not seen.
 *
 * Registers whose page of the data sheet was not read are held as written, from zero, and
 * counted on access: a guess, marked so.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_TUSB4020_H
#define HW_ARM_XDJ_XZ_TUSB4020_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    TUSB4020_VID_LSB = 0x01,
    TUSB4020_VID_MSB = 0x02,
    TUSB4020_PID_LSB = 0x03,
    TUSB4020_PID_MSB = 0x04,
    TUSB4020_DEVICE_CONFIG = 0x05,
    TUSB4020_DEVICE_CONFIG2 = 0x0a,
    TUSB4020_STATUS = 0xf8,
};

#define TUSB4020_CFG_ACTIVE (1u << 0)
#define TUSB4020_SMBUS_RST (1u << 1)

typedef enum {
    TUSB4020_COUNT_WRITES,      /* data bytes written */
    TUSB4020_COUNT_READS,       /* bytes read */
    TUSB4020_COUNT_UNREAD,      /* accesses to a register whose data sheet page was not read */
    TUSB4020_COUNT_RELEASES,    /* cfgActive cleared */
    TUSB4020_COUNT_PIN_RESETS,  /* its reset pin driven low (tusb4020_dev.c) */
    TUSB4020_COUNT_KINDS,
} Tusb4020Count;

extern const char *const tusb4020_count_name[TUSB4020_COUNT_KINDS];

typedef struct Tusb4020 {
    uint8_t reg[256];
    uint8_t offset;
    bool have_offset;
    uint32_t count[TUSB4020_COUNT_KINDS];
} Tusb4020;

/* Leaving reset, strapped for SMBus: the reset values, cfgActive set. */
void tusb4020_reset(Tusb4020 *t);
/* A write transfer begins; its bytes; a read transfer begins; its bytes. */
void tusb4020_write_begins(Tusb4020 *t);
void tusb4020_write(Tusb4020 *t, uint8_t byte);
uint8_t tusb4020_read(Tusb4020 *t);
/* Whether the hub has been released onto its upstream port: cfgActive clear. */
bool tusb4020_released(const Tusb4020 *t);
/* The USB IDs the hub reports, from its registers. */
uint16_t tusb4020_vendor(const Tusb4020 *t);
uint16_t tusb4020_product(const Tusb4020 *t);

#endif
