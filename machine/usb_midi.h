/*
 * A USB MIDI device's two streams, with no QEMU in it: the MIDI bytes of a wire on one side
 * and USB MIDI event packets on the other, as the USB Device Class Definition for MIDI
 * Devices 1.0 gives them (section 4, table 4-1): four bytes, the cable number and a code
 * index in the first, up to three MIDI bytes after.
 *
 * To the host: a wire's bytes are read as MIDI 1.0 messages (running status kept, real-time
 * bytes taken out of the middle of any message, a system exclusive message cut into threes)
 * and each gives one event. A data byte with no status before it, an undefined system common
 * status, and what a system exclusive message held when another status broke it are dropped
 * and counted: no event is made up for them.
 *
 * From the host: each event gives the bytes its code index says. An event for a cable the
 * device does not have, and one with a reserved code index (0 and 1), give nothing and are
 * counted.
 *
 * This is no part of the deck: it is a device plugged into its USB-A port, made here.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_USB_MIDI_H
#define HW_ARM_XDJ_XZ_USB_MIDI_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

typedef enum {
    USB_MIDI_COUNT_TO_HOST,         /* events made from the wire's bytes */
    USB_MIDI_COUNT_FROM_HOST,       /* events the host sent that gave bytes */
    USB_MIDI_COUNT_STRAY,           /* a data byte with no status to belong to */
    USB_MIDI_COUNT_UNDEFINED,       /* an undefined system common status (F4, F5) */
    USB_MIDI_COUNT_BROKEN,          /* bytes of a system exclusive message cut off by a status */
    USB_MIDI_COUNT_RESERVED,        /* an event with code index 0 or 1 */
    USB_MIDI_COUNT_NO_CABLE,        /* an event for a cable other than 0 */
    USB_MIDI_COUNT_KINDS,
} UsbMidiCount;

extern const char *const usb_midi_count_name[USB_MIDI_COUNT_KINDS];

typedef struct UsbMidi {
    /* the wire's side: the status a data byte belongs to (0: none), how many data bytes it
     * takes and has; a system exclusive message under way and its bytes not yet sent */
    uint8_t status, need, have, data[2];
    bool exclusive;
    uint8_t held, hold[3];
    uint32_t count[USB_MIDI_COUNT_KINDS];
} UsbMidi;

void usb_midi_reset(UsbMidi *m);
/* One byte from the wire. True: it finished an event, now in `event`. */
bool usb_midi_byte(UsbMidi *m, uint8_t byte, uint8_t event[4]);
/* One event from the host. Returns how many bytes it gave, in `bytes`: none to three. */
unsigned usb_midi_event(UsbMidi *m, const uint8_t event[4], uint8_t bytes[3]);

#endif
