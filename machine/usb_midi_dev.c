/*
 * A class-compliant USB MIDI device as a QEMU device: something plugged into the deck's
 * USB-A port, for a deck that is to follow a MIDI clock or send one. It is no part of the
 * board and is made here, not taken from a product: its descriptors are those of the USB
 * Device Class Definition for MIDI Devices 1.0, appendix B (one MIDI in and one MIDI out,
 * two bulk endpoints), which a kernel's class driver binds with no knowledge of the device.
 Each form has its descriptors at both speeds, the bulk packets 64 bytes at full speed and
 * 512 at high speed: behind the deck's hub, as on the host port, it runs at high speed.
 *
 * The caller plugs it into the host port while the machine runs, as it does a stick
 * (device_add xdj-xz-usb-midi, bus usb-bus.1, chardev a socket of its own). The socket is
 * the device's MIDI wire: the bytes a peer writes reach the host as events on the bulk in
 * endpoint, and the host's events on the bulk out endpoint reach the peer as bytes
 * (usb_midi.c). The device is plugged whether or not a peer is connected; the host's bytes
 * with no peer go nowhere. A peer that does not read is not waited for: its bytes queue,
 * and past the queue's size are dropped and counted.
 *
 * Property "ways", given at device_add: "both" (the default), "out" (the deck writes and the
 * device only receives, as a box that follows a clock: one bulk out endpoint), "in" (the
 * device only sends: one bulk in endpoint). A device of one way has no endpoint for the
 * other: a host can open it only in its way.
 *
 * QOM properties, read-only: "count-<name>" (usb_midi_count_name), "dropped" (bytes for a
 * peer that the queue had no room for, and, with ways=out, every byte a peer sends, which
 * the device has no way to give the host). Otherwise nothing a peer sends is dropped: when
 * the host has not taken its events the peer is made to wait.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/fifo8.h"
#include "qemu/module.h"
#include "chardev/char-fe.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "hw/usb.h"
#include "migration/vmstate.h"
#include "hw/usb/desc.h"
#include "xdj-xz.h"
#include "usb_midi.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzUsbMidiState, XZ_USB_MIDI)

enum {
    /* events waiting for the host, in bytes; bytes waiting for the peer */
    XZ_USB_MIDI_INBOX = 4096,
    XZ_USB_MIDI_OUTBOX = 65536,
    /* the bulk endpoints' packet at full speed */
    /* the bulk endpoints' packets: 64 bytes at full speed, 512 at high speed (USB 2.0, 5.8.3) */
    XZ_USB_MIDI_PACKET_FULL = 64,
    XZ_USB_MIDI_PACKET = 512,
};

struct XzUsbMidiState {
    USBDevice dev;              /* first: QEMU's casts take the device's state for its parent's */
    char *ways;
    bool to_host, from_host;
    CharFrontend chr;
    USBEndpoint *in;
    UsbMidi midi;
    Fifo8 inbox, outbox;
    guint outbox_watch;
    uint32_t dropped;
};

enum {
    STR_MANUFACTURER = 1,
    STR_PRODUCT,
    STR_SERIAL,
};

static const USBDescStrings xz_usb_midi_strings = {
    [STR_MANUFACTURER] = "ZLKTR",
    [STR_PRODUCT] = "ZLKTR-Emulation USB MIDI",
    [STR_SERIAL] = "1",
};

/* Appendix B of the class definition. The audio control interface: its header alone,
 * naming the MIDI streaming interface as its one streaming interface. */
static const uint8_t xz_ac_header[] = { 0x09, 0x24, 0x01, 0x00, 0x01, 0x09, 0x00, 0x01, 0x01 };
/* The MIDI streaming interface, in one of three forms (property "ways", as the deck sees the
 * device):
 *   both: an embedded and an external in jack (1, 2), an embedded out jack (3) fed by the
 *         external in jack, an external out jack (4) fed by the embedded in jack; a bulk out
 *         endpoint carrying jack 1 and a bulk in endpoint carrying jack 3 (appendix B);
 *   out:  the deck writes and the device only receives (a clock follower): jacks 1 and 4 and
 *         the bulk out endpoint alone;
 *   in:   the deck reads and the device only sends: jacks 2 and 3 and the bulk in endpoint
 *         alone.
 * The header's total length is of the class's own descriptors and the endpoints' (9 bytes
 * standard and 5 class-specific each): 7 + 6 + 6 + 9 + 9 + 2 x 14 = 65 for both, 7 + 6 + 9
 * + 14 = 36 for either alone. */
static const uint8_t xz_ms_header_both[] = { 0x07, 0x24, 0x01, 0x00, 0x01, 0x41, 0x00 };
static const uint8_t xz_ms_header_one[] = { 0x07, 0x24, 0x01, 0x00, 0x01, 0x24, 0x00 };
static const uint8_t xz_in_jack_embedded[] = { 0x06, 0x24, 0x02, 0x01, 0x01, 0x00 };
static const uint8_t xz_in_jack_external[] = { 0x06, 0x24, 0x02, 0x02, 0x02, 0x00 };
static const uint8_t xz_out_jack_embedded[] = { 0x09, 0x24, 0x03, 0x01, 0x03, 0x01, 0x02, 0x01, 0x00 };
static const uint8_t xz_out_jack_external[] = { 0x09, 0x24, 0x03, 0x02, 0x04, 0x01, 0x01, 0x01, 0x00 };
/* each endpoint's class descriptor: the one embedded jack it carries */
static uint8_t xz_out_endpoint_jack[] = { 0x05, 0x25, 0x01, 0x01, 0x01 };
static uint8_t xz_in_endpoint_jack[] = { 0x05, 0x25, 0x01, 0x01, 0x03 };

#define XZ_OUT_ENDPOINT(size) {                         \
        .bEndpointAddress = USB_DIR_OUT | 0x01,         \
        .bmAttributes = USB_ENDPOINT_XFER_BULK,         \
        .wMaxPacketSize = size,                         \
        .is_audio = 1,                                  \
        .extra = xz_out_endpoint_jack,                  \
    }
#define XZ_IN_ENDPOINT(size) {                          \
        .bEndpointAddress = USB_DIR_IN | 0x01,          \
        .bmAttributes = USB_ENDPOINT_XFER_BULK,         \
        .wMaxPacketSize = size,                         \
        .is_audio = 1,                                  \
        .extra = xz_in_endpoint_jack,                   \
    }
#define XZ_AUDIO_CONTROL {                              \
        .bInterfaceNumber = 0,                          \
        .bNumEndpoints = 0,                             \
        .bInterfaceClass = USB_CLASS_AUDIO,             \
        .bInterfaceSubClass = 0x01,     /* audio control */ \
        .ndesc = 1,                                     \
        .descs = (USBDescOther[]) {                     \
            { .data = xz_ac_header },                   \
        },                                              \
    }

/* each form at full speed and at high speed, with the speed's bulk packet size */
static const USBDescIface xz_usb_midi_ifaces_both_full[] = {
    XZ_AUDIO_CONTROL,
    {
        .bInterfaceNumber = 1,
        .bNumEndpoints = 2,
        .bInterfaceClass = USB_CLASS_AUDIO,
        .bInterfaceSubClass = 0x03,     /* MIDI streaming */
        .ndesc = 5,
        .descs = (USBDescOther[]) {
            { .data = xz_ms_header_both },
            { .data = xz_in_jack_embedded },
            { .data = xz_in_jack_external },
            { .data = xz_out_jack_embedded },
            { .data = xz_out_jack_external },
        },
        .eps = (USBDescEndpoint[]) { XZ_OUT_ENDPOINT(XZ_USB_MIDI_PACKET_FULL), XZ_IN_ENDPOINT(XZ_USB_MIDI_PACKET_FULL) },
    },
};

static const USBDescIface xz_usb_midi_ifaces_out_full[] = {
    XZ_AUDIO_CONTROL,
    {
        .bInterfaceNumber = 1,
        .bNumEndpoints = 1,
        .bInterfaceClass = USB_CLASS_AUDIO,
        .bInterfaceSubClass = 0x03,
        .ndesc = 3,
        .descs = (USBDescOther[]) {
            { .data = xz_ms_header_one },
            { .data = xz_in_jack_embedded },
            { .data = xz_out_jack_external },
        },
        .eps = (USBDescEndpoint[]) { XZ_OUT_ENDPOINT(XZ_USB_MIDI_PACKET_FULL) },
    },
};

/* in alone: the external in jack 2 feeds the embedded out jack 3, as in both */
static const USBDescIface xz_usb_midi_ifaces_in_full[] = {
    XZ_AUDIO_CONTROL,
    {
        .bInterfaceNumber = 1,
        .bNumEndpoints = 1,
        .bInterfaceClass = USB_CLASS_AUDIO,
        .bInterfaceSubClass = 0x03,
        .ndesc = 3,
        .descs = (USBDescOther[]) {
            { .data = xz_ms_header_one },
            { .data = xz_in_jack_external },
            { .data = xz_out_jack_embedded },
        },
        .eps = (USBDescEndpoint[]) { XZ_IN_ENDPOINT(XZ_USB_MIDI_PACKET_FULL) },
    },
};

static const USBDescIface xz_usb_midi_ifaces_both_high[] = {
    XZ_AUDIO_CONTROL,
    {
        .bInterfaceNumber = 1,
        .bNumEndpoints = 2,
        .bInterfaceClass = USB_CLASS_AUDIO,
        .bInterfaceSubClass = 0x03,     /* MIDI streaming */
        .ndesc = 5,
        .descs = (USBDescOther[]) {
            { .data = xz_ms_header_both },
            { .data = xz_in_jack_embedded },
            { .data = xz_in_jack_external },
            { .data = xz_out_jack_embedded },
            { .data = xz_out_jack_external },
        },
        .eps = (USBDescEndpoint[]) { XZ_OUT_ENDPOINT(XZ_USB_MIDI_PACKET), XZ_IN_ENDPOINT(XZ_USB_MIDI_PACKET) },
    },
};

static const USBDescIface xz_usb_midi_ifaces_out_high[] = {
    XZ_AUDIO_CONTROL,
    {
        .bInterfaceNumber = 1,
        .bNumEndpoints = 1,
        .bInterfaceClass = USB_CLASS_AUDIO,
        .bInterfaceSubClass = 0x03,
        .ndesc = 3,
        .descs = (USBDescOther[]) {
            { .data = xz_ms_header_one },
            { .data = xz_in_jack_embedded },
            { .data = xz_out_jack_external },
        },
        .eps = (USBDescEndpoint[]) { XZ_OUT_ENDPOINT(XZ_USB_MIDI_PACKET) },
    },
};

/* in alone: the external in jack 2 feeds the embedded out jack 3, as in both */
static const USBDescIface xz_usb_midi_ifaces_in_high[] = {
    XZ_AUDIO_CONTROL,
    {
        .bInterfaceNumber = 1,
        .bNumEndpoints = 1,
        .bInterfaceClass = USB_CLASS_AUDIO,
        .bInterfaceSubClass = 0x03,
        .ndesc = 3,
        .descs = (USBDescOther[]) {
            { .data = xz_ms_header_one },
            { .data = xz_in_jack_external },
            { .data = xz_out_jack_embedded },
        },
        .eps = (USBDescEndpoint[]) { XZ_IN_ENDPOINT(XZ_USB_MIDI_PACKET) },
    },
};

#define XZ_USB_MIDI_DEVICE(name, interfaces)            \
    static const USBDescDevice name = {                 \
        .bcdUSB = 0x0200,                               \
        .bMaxPacketSize0 = 64,                          \
        .bNumConfigurations = 1,                        \
        .confs = (USBDescConfig[]) {                    \
            {                                           \
                .bNumInterfaces = 2,                    \
                .bConfigurationValue = 1,               \
                .bmAttributes = USB_CFG_ATT_ONE,        \
                .bMaxPower = 50,                        \
                .nif = ARRAY_SIZE(interfaces),          \
                .ifs = interfaces,                      \
            },                                          \
        },                                              \
    }
XZ_USB_MIDI_DEVICE(xz_usb_midi_device_both_full, xz_usb_midi_ifaces_both_full);
XZ_USB_MIDI_DEVICE(xz_usb_midi_device_out_full, xz_usb_midi_ifaces_out_full);
XZ_USB_MIDI_DEVICE(xz_usb_midi_device_in_full, xz_usb_midi_ifaces_in_full);
XZ_USB_MIDI_DEVICE(xz_usb_midi_device_both_high, xz_usb_midi_ifaces_both_high);
XZ_USB_MIDI_DEVICE(xz_usb_midi_device_out_high, xz_usb_midi_ifaces_out_high);
XZ_USB_MIDI_DEVICE(xz_usb_midi_device_in_high, xz_usb_midi_ifaces_in_high);

/* QEMU's own vendor number, and product numbers no QEMU device has: the device is made here
 * and stands for no product. Each form has its own, so that a host which keeps what it learnt
 * of a device by its numbers does not take one form for another. */
#define XZ_USB_MIDI_DESC(name, product, full_speed, high_speed) \
    static const USBDesc name = {                       \
        .id = {                                         \
            .idVendor = 0x46f4,                         \
            .idProduct = product,                       \
            .bcdDevice = 0x0100,                        \
            .iManufacturer = STR_MANUFACTURER,          \
            .iProduct = STR_PRODUCT,                    \
            .iSerialNumber = STR_SERIAL,                \
        },                                              \
        .full = &full_speed,                            \
        .high = &high_speed,                            \
        .str = xz_usb_midi_strings,                     \
    }
XZ_USB_MIDI_DESC(xz_usb_midi_desc_both, 0x0404, xz_usb_midi_device_both_full, xz_usb_midi_device_both_high);
XZ_USB_MIDI_DESC(xz_usb_midi_desc_out, 0x0405, xz_usb_midi_device_out_full, xz_usb_midi_device_out_high);
XZ_USB_MIDI_DESC(xz_usb_midi_desc_in, 0x0406, xz_usb_midi_device_in_full, xz_usb_midi_device_in_high);

/* Hand the peer what it will take now; what it will not take waits for it to read. */
static gboolean xz_usb_midi_drain(void *do_not_use, GIOCondition cond, void *opaque)
{
    XzUsbMidiState *s = opaque;

    s->outbox_watch = 0;
    while (!fifo8_is_empty(&s->outbox)) {
        uint32_t n;
        const uint8_t *bytes = fifo8_peek_bufptr(&s->outbox, fifo8_num_used(&s->outbox), &n);
        int wrote = qemu_chr_fe_write(&s->chr, bytes, n);

        if (wrote <= 0) {
            s->outbox_watch = qemu_chr_fe_add_watch(&s->chr, G_IO_OUT | G_IO_HUP, xz_usb_midi_drain, s);
            if (!s->outbox_watch) {
                /* no peer to wait for: what is queued goes nowhere */
                fifo8_reset(&s->outbox);
            }
            break;
        }
        fifo8_drop(&s->outbox, wrote);
    }
    return G_SOURCE_REMOVE;
}

static void xz_usb_midi_send(XzUsbMidiState *s, const uint8_t *bytes, uint32_t len)
{
    uint32_t room = fifo8_num_free(&s->outbox);

    if (len > room) {
        s->dropped += len - room;
        len = room;
    }
    if (len) {
        fifo8_push_all(&s->outbox, bytes, len);
    }
    if (!s->outbox_watch) {
        xz_usb_midi_drain(NULL, G_IO_OUT, s);
    }
}

/* The class has no request of its own that a host must make: the standard ones alone. */
static void xz_usb_midi_handle_control(USBDevice *dev, USBPacket *p, int request, int value,
                                       int index, int length, uint8_t *data)
{
    if (usb_desc_handle_control(dev, p, request, value, index, length, data) < 0) {
        p->status = USB_RET_STALL;
    }
}

static void xz_usb_midi_handle_data(USBDevice *dev, USBPacket *p)
{
    XzUsbMidiState *s = XZ_USB_MIDI(dev);
    uint8_t packet[XZ_USB_MIDI_PACKET];

    /* a device of one way has no endpoint for the other */
    if (p->ep->nr != 1 || (p->pid == USB_TOKEN_OUT && !s->from_host) ||
        (p->pid == USB_TOKEN_IN && !s->to_host)) {
        p->status = USB_RET_STALL;
        return;
    }
    if (p->pid == USB_TOKEN_OUT) {
        size_t len = MIN(p->iov.size, sizeof(packet));

        usb_packet_copy(p, packet, len);
        /* whole events; what is left of a packet that is not a multiple of four is no event */
        for (size_t i = 0; i + 4 <= len; i += 4) {
            uint8_t bytes[3];
            unsigned n = usb_midi_event(&s->midi, packet + i, bytes);

            if (n) {
                xz_usb_midi_send(s, bytes, n);
            }
        }
    } else if (p->pid == USB_TOKEN_IN) {
        uint32_t len = MIN(MIN(p->iov.size, sizeof(packet)), fifo8_num_used(&s->inbox)) & ~3u;

        if (!len) {
            p->status = USB_RET_NAK;
            return;
        }
        for (uint32_t i = 0; i < len; i++) {
            packet[i] = fifo8_pop(&s->inbox);
        }
        usb_packet_copy(p, packet, len);
        /* the peer may send again */
        qemu_chr_fe_accept_input(&s->chr);
    } else {
        p->status = USB_RET_STALL;
    }
}

/* Each of a peer's bytes makes one event at most: it may send as many as there is room
 * for events, and waits for the host to take them when there is none. */
static int xz_usb_midi_can_receive(void *opaque)
{
    XzUsbMidiState *s = opaque;

    /* a device with no way to the host takes a peer's bytes and drops them, counted */
    if (!s->to_host) {
        return XZ_USB_MIDI_INBOX;
    }
    return fifo8_num_free(&s->inbox) / 4;
}

static void xz_usb_midi_receive(void *opaque, const uint8_t *buf, int size)
{
    XzUsbMidiState *s = opaque;
    bool any = false;

    if (!s->to_host) {
        s->dropped += size;
        return;
    }
    for (int i = 0; i < size; i++) {
        uint8_t event[4];

        if (usb_midi_byte(&s->midi, buf[i], event)) {
            fifo8_push_all(&s->inbox, event, 4);
            any = true;
        }
    }
    if (any) {
        usb_wakeup(s->in, 0);
    }
}

/* A peer that leaves in the middle of a message leaves no half of it for the next. */
static void xz_usb_midi_event(void *opaque, QEMUChrEvent event)
{
    XzUsbMidiState *s = opaque;

    if (event == CHR_EVENT_CLOSED) {
        usb_midi_reset(&s->midi);
    }
}

static void xz_usb_midi_handle_reset(USBDevice *dev)
{
    XzUsbMidiState *s = XZ_USB_MIDI(dev);

    usb_midi_reset(&s->midi);
    fifo8_reset(&s->inbox);
    fifo8_reset(&s->outbox);
}

static void xz_usb_midi_realize(USBDevice *dev, Error **errp)
{
    XzUsbMidiState *s = XZ_USB_MIDI(dev);
    Object *obj = OBJECT(dev);

    if (!s->ways || !strcmp(s->ways, "both")) {
        dev->usb_desc = &xz_usb_midi_desc_both;
        s->to_host = s->from_host = true;
    } else if (!strcmp(s->ways, "out")) {
        dev->usb_desc = &xz_usb_midi_desc_out;
        s->from_host = true;
    } else if (!strcmp(s->ways, "in")) {
        dev->usb_desc = &xz_usb_midi_desc_in;
        s->to_host = true;
    } else {
        error_setg(errp, "xdj-xz-usb-midi: ways is both, out (the deck writes, the device "
                   "only receives) or in (the device only sends)");
        return;
    }
    usb_desc_create_serial(dev);
    usb_desc_init(dev);
    fifo8_create(&s->inbox, XZ_USB_MIDI_INBOX);
    fifo8_create(&s->outbox, XZ_USB_MIDI_OUTBOX);
    usb_midi_reset(&s->midi);
    s->in = usb_ep_get(dev, USB_TOKEN_IN, 1);
    object_property_add_uint32_ptr(obj, "dropped", &s->dropped, OBJ_PROP_FLAG_READ);
    for (int i = 0; i < USB_MIDI_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", usb_midi_count_name[i]);

        object_property_add_uint32_ptr(obj, name, &s->midi.count[i], OBJ_PROP_FLAG_READ);
    }
    qemu_chr_fe_set_handlers(&s->chr, xz_usb_midi_can_receive, xz_usb_midi_receive,
                             xz_usb_midi_event, NULL, s, NULL, true);
}

static void xz_usb_midi_unrealize(USBDevice *dev)
{
    XzUsbMidiState *s = XZ_USB_MIDI(dev);

    if (s->outbox_watch) {
        g_source_remove(s->outbox_watch);
    }
    qemu_chr_fe_deinit(&s->chr, false);
    fifo8_destroy(&s->inbox);
    fifo8_destroy(&s->outbox);
}

static const VMStateDescription xz_usb_midi_vmstate = {
    .name = TYPE_XZ_USB_MIDI,
    .unmigratable = 1,
};

static const Property xz_usb_midi_properties[] = {
    DEFINE_PROP_CHR("chardev", XzUsbMidiState, chr),
    DEFINE_PROP_STRING("ways", XzUsbMidiState, ways),
};

static void xz_usb_midi_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);

    uc->product_desc = "ZLKTR-Emulation USB MIDI";
    uc->usb_desc = &xz_usb_midi_desc_both;
    uc->realize = xz_usb_midi_realize;
    uc->unrealize = xz_usb_midi_unrealize;
    uc->handle_reset = xz_usb_midi_handle_reset;
    uc->handle_control = xz_usb_midi_handle_control;
    uc->handle_data = xz_usb_midi_handle_data;
    uc->handle_attach = usb_desc_attach;
    dc->vmsd = &xz_usb_midi_vmstate;
    dc->desc = "a class-compliant USB MIDI device, its wire a chardev";
    device_class_set_props(dc, xz_usb_midi_properties);
    set_bit(DEVICE_CATEGORY_SOUND, dc->categories);
}

static const TypeInfo xz_usb_midi_types[] = {
    {
        .name = TYPE_XZ_USB_MIDI,
        .parent = TYPE_USB_DEVICE,
        .instance_size = sizeof(XzUsbMidiState),
        .class_init = xz_usb_midi_class_init,
    },
};

DEFINE_TYPES(xz_usb_midi_types)
