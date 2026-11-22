/*
 * Two machines' Ethernet on one wire, with no QEMU in it: which of a guest's frames cross to
 * the other machine, and the stream that carries them.
 *
 * Each machine keeps its own user network (QEMU's router, with its DHCP and its SSH
 * forward), private to its own guest. A frame the guest sends goes to its own router alone
 * when it is addressed to the router; to the other machine alone when it is addressed to any
 * other station (the other guest); to both when it is broadcast or multicast. A frame from
 * the other machine goes to the guest alone, never to the router, so each router serves only
 * its own guest and the two never answer each other's DHCP or ARP. The routers are known by
 * their Ethernet addresses, which QEMU's user network makes 52:55:xx:xx:xx:xx; a frame from
 * the wire that claims one is refused.
 *
 * The stream: each frame as a 4-byte big-endian length and the frame's bytes.
 *
 * This is no part of the deck: it stands for a cable and a switch between two decks.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_WIRE_H
#define HW_ARM_XDJ_XZ_WIRE_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    WIRE_HEADER = 4,
    /* the shortest frame, its two addresses and its type; and a bound well above any frame
     * the user network or the guest's controller makes */
    WIRE_FRAME_MIN = 14,
    WIRE_FRAME_MAX = 16384,
};

typedef enum {
    WIRE_TO_ROUTER,     /* the guest's own router only */
    WIRE_TO_BOTH,       /* broadcast or multicast: the router and the other machine */
    WIRE_TO_PEER,       /* another station: the other machine only */
} WireRoute;

/* Where a frame the guest sends goes, by its destination address. */
WireRoute wire_route(const uint8_t destination[6]);
/* Whether an address is a user network's router's. */
bool wire_is_router(const uint8_t address[6]);

/* A frame's header on the stream. */
void wire_header(uint8_t header[WIRE_HEADER], uint32_t length);

typedef struct WireReader {
    uint32_t have;
    uint8_t buf[WIRE_HEADER + WIRE_FRAME_MAX];
} WireReader;

void wire_reader_reset(WireReader *r);
/* Bytes from the stream, in any pieces. Each whole frame is given to `frame`. A length
 * outside WIRE_FRAME_MIN to WIRE_FRAME_MAX is no frame: the reader is reset and false is
 * returned, the rest of these bytes unread (the stream is lost until it is reopened). */
bool wire_reader_feed(WireReader *r, const uint8_t *bytes, size_t n,
                      void (*frame)(void *opaque, const uint8_t *frame, uint32_t length), void *opaque);

#endif
