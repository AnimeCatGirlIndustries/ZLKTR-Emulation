/*
 * A USB MIDI device's two streams: usb_midi.h says what they are.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "usb_midi.h"

const char *const usb_midi_count_name[USB_MIDI_COUNT_KINDS] = {
    [USB_MIDI_COUNT_TO_HOST] = "to-host",
    [USB_MIDI_COUNT_FROM_HOST] = "from-host",
    [USB_MIDI_COUNT_STRAY] = "stray",
    [USB_MIDI_COUNT_UNDEFINED] = "undefined",
    [USB_MIDI_COUNT_BROKEN] = "broken",
    [USB_MIDI_COUNT_RESERVED] = "reserved",
    [USB_MIDI_COUNT_NO_CABLE] = "no-cable",
};

void usb_midi_reset(UsbMidi *m)
{
    m->status = m->need = m->have = 0;
    m->exclusive = false;
    m->held = 0;
}

static bool give(UsbMidi *m, uint8_t event[4], uint8_t index, uint8_t a, uint8_t b, uint8_t c)
{
    event[0] = index;
    event[1] = a;
    event[2] = b;
    event[3] = c;
    m->count[USB_MIDI_COUNT_TO_HOST]++;
    return true;
}

/* A status other than a real-time one ends whatever was under way. */
static void new_status(UsbMidi *m)
{
    if (m->exclusive) {
        m->count[USB_MIDI_COUNT_BROKEN] += m->held;
    }
    m->exclusive = false;
    m->held = 0;
    m->status = m->need = m->have = 0;
}

bool usb_midi_byte(UsbMidi *m, uint8_t byte, uint8_t event[4])
{
    if (byte >= 0xf8) {
        /* real time: a message of its own, wherever it falls; nothing else is disturbed */
        return give(m, event, 0xf, byte, 0, 0);
    }
    if (byte < 0x80) {
        if (m->exclusive) {
            m->hold[m->held++] = byte;
            if (m->held < 3) {
                return false;
            }
            m->held = 0;
            return give(m, event, 0x4, m->hold[0], m->hold[1], m->hold[2]);
        }
        if (!m->status) {
            m->count[USB_MIDI_COUNT_STRAY]++;
            return false;
        }
        m->data[m->have++] = byte;
        if (m->have < m->need) {
            return false;
        }
        m->have = 0;
        if (m->status >= 0xf0) {
            /* a system common message: no running status after it */
            uint8_t status = m->status;

            m->status = 0;
            return give(m, event, m->need == 2 ? 0x3 : 0x2, status, m->data[0], m->need == 2 ? m->data[1] : 0);
        }
        return give(m, event, m->status >> 4, m->status, m->data[0], m->need == 2 ? m->data[1] : 0);
    }
    if (byte == 0xf7 && m->exclusive) {
        /* the end of a system exclusive message, with the one to three bytes it leaves */
        uint8_t held = m->held;

        m->hold[held] = 0xf7;
        m->exclusive = false;
        m->held = 0;
        m->status = 0;
        return give(m, event, 0x5 + held, m->hold[0], held >= 1 ? m->hold[1] : 0, held >= 2 ? m->hold[2] : 0);
    }
    new_status(m);
    switch (byte) {
    case 0xf0:
        m->exclusive = true;
        m->hold[0] = byte;
        m->held = 1;
        return false;
    case 0xf1:
    case 0xf3:
        m->status = byte;
        m->need = 1;
        return false;
    case 0xf2:
        m->status = byte;
        m->need = 2;
        return false;
    case 0xf4:
    case 0xf5:
        m->count[USB_MIDI_COUNT_UNDEFINED]++;
        return false;
    case 0xf6:
    case 0xf7:
        /* tune request, and an end with no message before it: a system common byte alone */
        return give(m, event, 0x5, byte, 0, 0);
    default:
        m->status = byte;
        m->need = (byte & 0xe0) == 0xc0 ? 1 : 2;
        return false;
    }
}

unsigned usb_midi_event(UsbMidi *m, const uint8_t event[4], uint8_t bytes[3])
{
    /* table 4-1: the MIDI bytes each code index carries */
    static const uint8_t length[16] = { 0, 0, 2, 3, 3, 1, 2, 3, 3, 3, 3, 3, 2, 2, 3, 1 };
    unsigned n = length[event[0] & 0xf];

    if (!n) {
        m->count[USB_MIDI_COUNT_RESERVED]++;
        return 0;
    }
    if (event[0] >> 4) {
        m->count[USB_MIDI_COUNT_NO_CABLE]++;
        return 0;
    }
    memcpy(bytes, event + 1, n);
    m->count[USB_MIDI_COUNT_FROM_HOST]++;
    return n;
}
