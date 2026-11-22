/*
 * Two machines' Ethernet on one wire: wire.h says what it is.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "wire.h"

bool wire_is_router(const uint8_t address[6])
{
    return address[0] == 0x52 && address[1] == 0x55;
}

WireRoute wire_route(const uint8_t destination[6])
{
    if (destination[0] & 1) {
        return WIRE_TO_BOTH;
    }
    return wire_is_router(destination) ? WIRE_TO_ROUTER : WIRE_TO_PEER;
}

void wire_header(uint8_t header[WIRE_HEADER], uint32_t length)
{
    header[0] = length >> 24;
    header[1] = length >> 16;
    header[2] = length >> 8;
    header[3] = length;
}

void wire_reader_reset(WireReader *r)
{
    r->have = 0;
}

static uint32_t wanted(const WireReader *r)
{
    return (uint32_t)r->buf[0] << 24 | (uint32_t)r->buf[1] << 16 | (uint32_t)r->buf[2] << 8 | r->buf[3];
}

bool wire_reader_feed(WireReader *r, const uint8_t *bytes, size_t n,
                      void (*frame)(void *opaque, const uint8_t *frame, uint32_t length), void *opaque)
{
    while (n) {
        uint32_t need = r->have < WIRE_HEADER ? WIRE_HEADER : WIRE_HEADER + wanted(r);
        uint32_t take = need - r->have < n ? need - r->have : (uint32_t)n;

        memcpy(r->buf + r->have, bytes, take);
        r->have += take;
        bytes += take;
        n -= take;
        if (r->have == WIRE_HEADER) {
            uint32_t length = wanted(r);

            if (length < WIRE_FRAME_MIN || length > WIRE_FRAME_MAX) {
                wire_reader_reset(r);
                return false;
            }
        } else if (r->have > WIRE_HEADER && r->have == WIRE_HEADER + wanted(r)) {
            frame(opaque, r->buf + WIRE_HEADER, wanted(r));
            r->have = 0;
        }
    }
    return true;
}
