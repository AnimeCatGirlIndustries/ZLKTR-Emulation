/*
 * The acknowledgement between a guest and what drives the machine: see ack.h.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "ack.h"

void ack_reset(Ack *a)
{
    a->asked = 0;
    a->done = 0;
}

uint32_t ack_read(const Ack *a, uint32_t offset)
{
    switch (offset) {
    case ACK_ASKED:
        return a->asked;
    case ACK_DONE:
        return a->done;
    default:
        return 0;
    }
}

void ack_write(Ack *a, uint32_t offset, uint32_t value)
{
    if (offset == ACK_ASKED && value != 0 && value == a->asked + 1) {
        a->asked = value;
    }
}

bool ack_done(Ack *a, uint32_t number)
{
    if (number < a->done || number > a->asked) {
        return false;
    }
    a->done = number;
    return true;
}
