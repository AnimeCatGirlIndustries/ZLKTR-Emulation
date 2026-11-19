/*
 * A fake memory for the host tests of the models that are bus masters: 256 KiB at a base,
 * a bus error anywhere else; and a pool of DMA command structures laid out as the drivers
 * lay them out.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef XZ_TEST_RAM_H
#define XZ_TEST_RAM_H

#include "apbh.h"

enum {
    RAM_BASE = 0x10000000,
    RAM_SIZE = 256 * 1024,
    /* where the tests put command structures and buffers */
    CCW = RAM_BASE + 0x1000,
    CCW_SIZE = 76,
    BUF = RAM_BASE + 0x8000,
};

static uint8_t ram[RAM_SIZE];

static bool ram_read(void *opaque, uint32_t address, void *buffer, uint32_t length)
{
    (void)opaque;
    if (address < RAM_BASE || address - RAM_BASE > RAM_SIZE - length) {
        return false;
    }
    memcpy(buffer, ram + (address - RAM_BASE), length);
    return true;
}

static bool ram_write(void *opaque, uint32_t address, const void *buffer, uint32_t length)
{
    (void)opaque;
    if (address < RAM_BASE || address - RAM_BASE > RAM_SIZE - length) {
        return false;
    }
    memcpy(ram + (address - RAM_BASE), buffer, length);
    return true;
}

static const ApbhMemory memory = { ram_read, ram_write };

static inline void put32(uint32_t address, uint32_t value)
{
    uint8_t *to = ram + (address - RAM_BASE);

    to[0] = (uint8_t)value;
    to[1] = (uint8_t)(value >> 8);
    to[2] = (uint8_t)(value >> 16);
    to[3] = (uint8_t)(value >> 24);
}

static inline uint8_t *at(uint32_t address)
{
    return ram + (address - RAM_BASE);
}

/*
 * Command structure number `index` in the pool, as mxs-dma lays one out: next, flags and
 * PIO count (16 bits), byte count (16 bits), buffer, PIO words. Its successor is the next
 * in the pool.
 */
static inline uint32_t ccw(int index, uint16_t bits, uint16_t bytes, uint32_t buffer, int pio,
                           const uint32_t *words)
{
    uint32_t address = CCW + (uint32_t)index * CCW_SIZE;

    put32(address, address + CCW_SIZE);
    put32(address + 4, bits | ((uint32_t)bytes << 16));
    put32(address + 8, buffer);
    for (int i = 0; i < pio; i++) {
        put32(address + 12 + 4 * (uint32_t)i, words[i]);
    }
    return address;
}

#endif
