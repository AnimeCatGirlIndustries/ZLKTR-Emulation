/*
 * Host tests of the USB MIDI device's two streams (machine/usb_midi.c): a wire's bytes as
 * event packets and event packets as bytes, by the class definition's table 4-1 and the
 * examples under it.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "usb_midi.h"
#include "check.h"

static UsbMidi m;
static uint8_t out[64][4];
static unsigned events;

static void plug(void)
{
    memset(&m, 0, sizeof(m));
    usb_midi_reset(&m);
    events = 0;
}

static void wire(const uint8_t *bytes, size_t n)
{
    events = 0;
    for (size_t i = 0; i < n; i++) {
        if (usb_midi_byte(&m, bytes[i], out[events])) {
            events++;
        }
    }
}

#define WIRE(...) do { const uint8_t b_[] = { __VA_ARGS__ }; wire(b_, sizeof(b_)); } while (0)

static bool is(unsigned i, uint8_t a, uint8_t b, uint8_t c, uint8_t d)
{
    return i < events && out[i][0] == a && out[i][1] == b && out[i][2] == c && out[i][3] == d;
}

/* The class definition's examples: a note on, a control change. */
static void channel_messages_are_one_event_each(void)
{
    plug();
    WIRE(0x90, 0x3c, 0x7f, 0x80, 0x3c, 0x00, 0xb1, 0x07, 0x64, 0xe2, 0x00, 0x40, 0xa3, 0x3c, 0x10);
    CHECK(events == 5);
    CHECK(is(0, 0x09, 0x90, 0x3c, 0x7f) && is(1, 0x08, 0x80, 0x3c, 0x00) && is(2, 0x0b, 0xb1, 0x07, 0x64));
    CHECK(is(3, 0x0e, 0xe2, 0x00, 0x40) && is(4, 0x0a, 0xa3, 0x3c, 0x10));
    /* program change and channel pressure have one data byte */
    WIRE(0xc4, 0x05, 0xd4, 0x33);
    CHECK(events == 2 && is(0, 0x0c, 0xc4, 0x05, 0x00) && is(1, 0x0d, 0xd4, 0x33, 0x00));
    CHECK(m.count[USB_MIDI_COUNT_TO_HOST] == 7);
}

/* A status stands for the data bytes after it until another comes. */
static void running_status_is_kept(void)
{
    plug();
    WIRE(0x90, 0x3c, 0x7f, 0x3e, 0x7f, 0x3c, 0x00);
    CHECK(events == 3 && is(0, 0x09, 0x90, 0x3c, 0x7f) && is(1, 0x09, 0x90, 0x3e, 0x7f) && is(2, 0x09, 0x90, 0x3c, 0x00));
    WIRE(0xc0, 0x01, 0x02);
    CHECK(events == 2 && is(0, 0x0c, 0xc0, 0x01, 0x00) && is(1, 0x0c, 0xc0, 0x02, 0x00));
}

/* The clock: a byte of its own, in the middle of anything, which goes on as if it had not
 * come. */
static void real_time_bytes_pass_through_the_middle(void)
{
    plug();
    WIRE(0xf8, 0xfa, 0xfc, 0xfb, 0xfe, 0xff);
    CHECK(events == 6 && is(0, 0x0f, 0xf8, 0, 0) && is(1, 0x0f, 0xfa, 0, 0) && is(5, 0x0f, 0xff, 0, 0));
    WIRE(0x90, 0xf8, 0x3c, 0xf8, 0x7f, 0x3e, 0xf8, 0x40);
    CHECK(events == 5);
    CHECK(is(0, 0x0f, 0xf8, 0, 0) && is(1, 0x0f, 0xf8, 0, 0) && is(2, 0x09, 0x90, 0x3c, 0x7f));
    CHECK(is(3, 0x0f, 0xf8, 0, 0) && is(4, 0x09, 0x90, 0x3e, 0x40));
    /* and through a system exclusive message */
    WIRE(0xf0, 0x7e, 0xf8, 0x7f, 0x06, 0xf8, 0x01, 0xf7);
    CHECK(events == 4);
    CHECK(is(0, 0x0f, 0xf8, 0, 0) && is(1, 0x04, 0xf0, 0x7e, 0x7f) && is(2, 0x0f, 0xf8, 0, 0));
    CHECK(is(3, 0x07, 0x06, 0x01, 0xf7));
}

static void system_common_messages(void)
{
    plug();
    /* quarter frame, song select: two bytes; song position: three; tune request: one */
    WIRE(0xf1, 0x25, 0xf3, 0x04, 0xf2, 0x10, 0x02, 0xf6);
    CHECK(events == 4);
    CHECK(is(0, 0x02, 0xf1, 0x25, 0x00) && is(1, 0x02, 0xf3, 0x04, 0x00));
    CHECK(is(2, 0x03, 0xf2, 0x10, 0x02) && is(3, 0x05, 0xf6, 0x00, 0x00));
    /* no running status after one: a data byte that follows belongs to nothing */
    WIRE(0x90, 0x3c, 0x7f, 0xf1, 0x25, 0x3c, 0x7f);
    CHECK(events == 2 && is(1, 0x02, 0xf1, 0x25, 0x00));
    CHECK(m.count[USB_MIDI_COUNT_STRAY] == 2);
    /* the two undefined ones give nothing */
    WIRE(0xf4, 0xf5);
    CHECK(events == 0 && m.count[USB_MIDI_COUNT_UNDEFINED] == 2);
}

/* The class definition's system exclusive examples: threes while it goes on, and an end
 * with one, two or three bytes. */
static void system_exclusive_is_cut_into_threes(void)
{
    plug();
    WIRE(0xf0, 0x00, 0x01, 0xf7);
    CHECK(events == 2 && is(0, 0x04, 0xf0, 0x00, 0x01) && is(1, 0x05, 0xf7, 0x00, 0x00));
    WIRE(0xf0, 0x00, 0x01, 0x02, 0xf7);
    CHECK(events == 2 && is(0, 0x04, 0xf0, 0x00, 0x01) && is(1, 0x06, 0x02, 0xf7, 0x00));
    WIRE(0xf0, 0x00, 0x01, 0x02, 0x03, 0xf7);
    CHECK(events == 2 && is(1, 0x07, 0x02, 0x03, 0xf7));
    /* the two short ones: F0 F7, and F0 d F7 */
    WIRE(0xf0, 0xf7);
    CHECK(events == 1 && is(0, 0x06, 0xf0, 0xf7, 0x00));
    WIRE(0xf0, 0x11, 0xf7);
    CHECK(events == 1 && is(0, 0x07, 0xf0, 0x11, 0xf7));
    /* an end with nothing begun is a byte alone */
    WIRE(0xf7);
    CHECK(events == 1 && is(0, 0x05, 0xf7, 0x00, 0x00));
    /* one cut off by a status: what it held and had not sent is dropped and counted, and
     * the status's message is whole */
    WIRE(0xf0, 0x01, 0x02, 0x03, 0x04, 0x90, 0x3c, 0x7f);
    CHECK(events == 2 && is(0, 0x04, 0xf0, 0x01, 0x02) && is(1, 0x09, 0x90, 0x3c, 0x7f));
    CHECK(m.count[USB_MIDI_COUNT_BROKEN] == 2);
}

static void data_with_no_status_is_dropped(void)
{
    plug();
    WIRE(0x3c, 0x7f, 0x90, 0x3c, 0x7f);
    CHECK(events == 1 && is(0, 0x09, 0x90, 0x3c, 0x7f) && m.count[USB_MIDI_COUNT_STRAY] == 2);
    /* a message cut short by a status: its data bytes are gone with it, uncounted, as on a
     * wire */
    WIRE(0x90, 0x3c, 0x80, 0x3c, 0x00);
    CHECK(events == 1 && is(0, 0x08, 0x80, 0x3c, 0x00));
}

static void the_hosts_events_give_their_bytes(void)
{
    static const struct { uint8_t event[4]; unsigned n; } cases[] = {
        { { 0x09, 0x90, 0x3c, 0x7f }, 3 }, { { 0x08, 0x80, 0x3c, 0x00 }, 3 },
        { { 0x0a, 0xa0, 0x3c, 0x01 }, 3 }, { { 0x0b, 0xb0, 0x07, 0x64 }, 3 },
        { { 0x0c, 0xc0, 0x05, 0x00 }, 2 }, { { 0x0d, 0xd0, 0x33, 0x00 }, 2 },
        { { 0x0e, 0xe0, 0x00, 0x40 }, 3 }, { { 0x0f, 0xf8, 0x00, 0x00 }, 1 },
        { { 0x02, 0xf1, 0x25, 0x00 }, 2 }, { { 0x03, 0xf2, 0x10, 0x02 }, 3 },
        { { 0x04, 0xf0, 0x00, 0x01 }, 3 }, { { 0x05, 0xf7, 0x00, 0x00 }, 1 },
        { { 0x06, 0x02, 0xf7, 0x00 }, 2 }, { { 0x07, 0x02, 0x03, 0xf7 }, 3 },
    };
    uint8_t bytes[3];

    plug();
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK(usb_midi_event(&m, cases[i].event, bytes) == cases[i].n);
        CHECK(!memcmp(bytes, cases[i].event + 1, cases[i].n));
    }
    CHECK(m.count[USB_MIDI_COUNT_FROM_HOST] == 14);
    /* reserved code indexes, a packet of zeros among them, and another cable */
    CHECK(usb_midi_event(&m, (const uint8_t[4]){ 0, 0, 0, 0 }, bytes) == 0);
    CHECK(usb_midi_event(&m, (const uint8_t[4]){ 0x01, 0x90, 0x3c, 0x7f }, bytes) == 0);
    CHECK(m.count[USB_MIDI_COUNT_RESERVED] == 2);
    CHECK(usb_midi_event(&m, (const uint8_t[4]){ 0x19, 0x90, 0x3c, 0x7f }, bytes) == 0);
    CHECK(m.count[USB_MIDI_COUNT_NO_CABLE] == 1 && m.count[USB_MIDI_COUNT_FROM_HOST] == 14);
}

/* What the host sends, turned to bytes and read back from a wire, is what it sent. */
static void there_and_back(void)
{
    static const uint8_t sent[][4] = {
        { 0x09, 0x90, 0x3c, 0x7f }, { 0x0f, 0xf8, 0, 0 }, { 0x04, 0xf0, 0x7e, 0x7f },
        { 0x04, 0x06, 0x01, 0x02 }, { 0x06, 0x03, 0xf7, 0 }, { 0x03, 0xf2, 0x10, 0x02 },
        { 0x0c, 0xc1, 0x09, 0 }, { 0x05, 0xf6, 0, 0 },
    };
    uint8_t stream[64];
    size_t n = 0;

    plug();
    for (size_t i = 0; i < sizeof(sent) / sizeof(sent[0]); i++) {
        n += usb_midi_event(&m, sent[i], stream + n);
    }
    wire(stream, n);
    CHECK(events == sizeof(sent) / sizeof(sent[0]));
    for (size_t i = 0; i < events; i++) {
        CHECK(!memcmp(out[i], sent[i], 4));
    }
}

int main(void)
{
    RUN(channel_messages_are_one_event_each);
    RUN(running_status_is_kept);
    RUN(real_time_bytes_pass_through_the_middle);
    RUN(system_common_messages);
    RUN(system_exclusive_is_cut_into_threes);
    RUN(data_with_no_status_is_dropped);
    RUN(the_hosts_events_give_their_bytes);
    RUN(there_and_back);
    return check_report("usb_midi");
}
