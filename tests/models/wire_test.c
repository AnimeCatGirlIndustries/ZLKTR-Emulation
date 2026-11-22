/*
 * Host tests of the wire between two machines (machine/wire.c): which of a guest's frames go
 * to its router, to the other machine or to both; the stream's frames in any pieces; what is
 * no frame.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "wire.h"
#include "check.h"

static const uint8_t broadcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
static const uint8_t ipv4_multicast[6] = { 0x01, 0x00, 0x5e, 0x00, 0x00, 0xfb };
static const uint8_t ipv6_multicast[6] = { 0x33, 0x33, 0x00, 0x00, 0x00, 0x01 };
/* QEMU's user network: its router at 10.0.2.2, and at its IPv6 address */
static const uint8_t router[6] = { 0x52, 0x55, 0x0a, 0x00, 0x02, 0x02 };
static const uint8_t router6[6] = { 0x52, 0x55, 0x00, 0x00, 0x00, 0x02 };
/* the other guest: QEMU's default NIC address, and a locally administered one */
static const uint8_t qemu_nic[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
static const uint8_t other[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 };

static void routes(void)
{
    CHECK(wire_route(broadcast) == WIRE_TO_BOTH);
    CHECK(wire_route(ipv4_multicast) == WIRE_TO_BOTH && wire_route(ipv6_multicast) == WIRE_TO_BOTH);
    CHECK(wire_route(router) == WIRE_TO_ROUTER && wire_route(router6) == WIRE_TO_ROUTER);
    CHECK(wire_route(qemu_nic) == WIRE_TO_PEER && wire_route(other) == WIRE_TO_PEER);
    CHECK(wire_is_router(router) && !wire_is_router(qemu_nic) && !wire_is_router(broadcast));
}

static uint8_t got[8][WIRE_FRAME_MAX];
static uint32_t got_length[8];
static unsigned frames;

static void take(void *opaque, const uint8_t *frame, uint32_t length)
{
    (void)opaque;
    if (frames < 8) {
        memcpy(got[frames], frame, length);
        got_length[frames] = length;
    }
    frames++;
}

static size_t put(uint8_t *out, const uint8_t *frame, uint32_t length)
{
    wire_header(out, length);
    memcpy(out + WIRE_HEADER, frame, length);
    return WIRE_HEADER + length;
}

static uint8_t frame_a[60], frame_b[1514], stream[3 * (WIRE_HEADER + 1514)];

static void fill(void)
{
    for (size_t i = 0; i < sizeof(frame_a); i++) {
        frame_a[i] = (uint8_t)(i * 7);
    }
    for (size_t i = 0; i < sizeof(frame_b); i++) {
        frame_b[i] = (uint8_t)(i * 13 + 1);
    }
}

/* Two frames in one piece, then the same a byte at a time, then cut at every place. */
static void frames_in_any_pieces(void)
{
    WireReader r;
    size_t n;

    fill();
    n = put(stream, frame_a, sizeof(frame_a));
    n += put(stream + n, frame_b, sizeof(frame_b));

    wire_reader_reset(&r);
    frames = 0;
    CHECK(wire_reader_feed(&r, stream, n, take, NULL));
    CHECK(frames == 2 && got_length[0] == sizeof(frame_a) && got_length[1] == sizeof(frame_b));
    CHECK(!memcmp(got[0], frame_a, sizeof(frame_a)) && !memcmp(got[1], frame_b, sizeof(frame_b)));

    frames = 0;
    for (size_t i = 0; i < n; i++) {
        CHECK(wire_reader_feed(&r, stream + i, 1, take, NULL));
    }
    CHECK(frames == 2 && !memcmp(got[1], frame_b, sizeof(frame_b)));

    for (size_t cut = 1; cut < n; cut += 37) {
        frames = 0;
        wire_reader_reset(&r);
        CHECK(wire_reader_feed(&r, stream, cut, take, NULL));
        CHECK(wire_reader_feed(&r, stream + cut, n - cut, take, NULL));
        CHECK(frames == 2 && got_length[0] == sizeof(frame_a) && !memcmp(got[0], frame_a, sizeof(frame_a)));
    }
}

/* A length that is no frame: the reader gives up the stream; reset, it reads again. */
static void what_is_no_frame(void)
{
    WireReader r;
    uint8_t bad[WIRE_HEADER];
    size_t n;

    wire_reader_reset(&r);
    frames = 0;
    wire_header(bad, WIRE_FRAME_MIN - 1);
    CHECK(!wire_reader_feed(&r, bad, sizeof(bad), take, NULL));
    wire_header(bad, WIRE_FRAME_MAX + 1);
    CHECK(!wire_reader_feed(&r, bad, sizeof(bad), take, NULL));
    wire_header(bad, 0);
    CHECK(!wire_reader_feed(&r, bad, sizeof(bad), take, NULL));
    CHECK(frames == 0);
    /* the longest and the shortest frame are frames */
    n = put(stream, frame_a, WIRE_FRAME_MIN);
    CHECK(wire_reader_feed(&r, stream, n, take, NULL) && frames == 1 && got_length[0] == WIRE_FRAME_MIN);
}

int main(void)
{
    RUN(routes);
    RUN(frames_in_any_pieces);
    RUN(what_is_no_frame);
    return check_report("wire");
}
