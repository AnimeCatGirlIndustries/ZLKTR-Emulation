/*
 * An acknowledgement between a program in the guest and whoever drives the machine from
 * outside, so that neither waits a fixed time for the other: two counts, ASKED and DONE.
 * No part of the SoC or the deck: only checks use it, and nothing in a device tree names it.
 *
 * The guest makes itself ready, says what it wants in its own way, and writes ASKED its
 * value plus 1. The outside does everything asked up to that number, in order, and then sets
 * DONE to it. The guest waits for DONE to reach it. DONE says that the outside has acted,
 * not that the guest has received what came of it.
 *
 * Both are 0 at every reset of the machine and only rise between two. A write of ASKED that is not the
 * next number is dropped (one asker at a time: two would spoil each other's), and DONE is
 * never above ASKED, so an answer to a request from before a reset acknowledges nothing.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_ACK_H
#define HW_ARM_XDJ_XZ_ACK_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stdint.h>
#else
#include "qemu/osdep.h"
#endif

/* the guest's two words; the rest of the page reads 0 and drops writes */
enum {
    ACK_ASKED = 0x00,   /* read and write */
    ACK_DONE = 0x04,    /* read */
    ACK_REGION = 0x1000,
};

typedef struct Ack {
    uint32_t asked, done;
} Ack;

void ack_reset(Ack *a);
uint32_t ack_read(const Ack *a, uint32_t offset);
void ack_write(Ack *a, uint32_t offset, uint32_t value);
/* From outside: everything asked up to `number` has been done. False, and nothing changed,
 * for one not asked yet or below what is already done. */
bool ack_done(Ack *a, uint32_t number);

#endif
