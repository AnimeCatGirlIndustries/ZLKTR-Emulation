/*
 * Two machines' Ethernet on one wire, as a QEMU net filter: the routing and stream of wire.c
 * on the netdev of a machine's user network, the stream on a chardev joined to the other
 * machine's (a unix socket: one machine listens, the other connects).
 *
 * The board makes it, as /objects/wire on netdev n0, when the machine's property "wire" names
 * the chardev (-M xdj-xz,wire=CHARDEV): QEMU's -object takes only its own list of types.
 *
 * The guest's frames for the other machine leave by the chardev; frames from it reach the
 * guest as if its router had sent them, and never the router. A frame for the other machine
 * that the stream has no room for, or that finds the other machine not connected, is dropped
 * and counted: a machine is never made to wait for the other. Nothing is sent or taken while
 * the wire is cut.
 *
 * QOM properties: "cut", read and set while the machine runs (true: no frame crosses, either
 * way; each machine's own network and SSH go on); read-only "sent", "received", "dropped"
 * (frames for the other machine with no room or no one connected), "refused" (frames from the
 * other machine that claimed a router's address, and streams given up for a bad length).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/iov.h"
#include "qemu/fifo8.h"
#include "qemu/module.h"
#include "qom/object.h"
#include "qom/object_interfaces.h"
#include "net/filter.h"
#include "chardev/char-fe.h"
#include "xdj-xz.h"
#include "wire.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzWireState, XZ_WIRE)

enum {
    /* what may wait for the other machine to read: some hundred full frames */
    XZ_WIRE_OUTBOX = 256 * 1024,
};

struct XzWireState {
    NetFilterState parent_obj;
    char *chardev;
    CharFrontend chr;
    WireReader reader;
    Fifo8 outbox;
    guint watch;
    bool cut;
    uint32_t sent, received, dropped, refused;
};

static gboolean xz_wire_drain(void *do_not_use, GIOCondition cond, void *opaque)
{
    XzWireState *s = opaque;

    s->watch = 0;
    while (!fifo8_is_empty(&s->outbox)) {
        uint32_t n;
        const uint8_t *bytes = fifo8_peek_bufptr(&s->outbox, fifo8_num_used(&s->outbox), &n);
        int wrote = qemu_chr_fe_write(&s->chr, bytes, n);

        if (wrote <= 0) {
            s->watch = qemu_chr_fe_add_watch(&s->chr, G_IO_OUT | G_IO_HUP, xz_wire_drain, s);
            if (!s->watch) {
                fifo8_reset(&s->outbox);
            }
            break;
        }
        fifo8_drop(&s->outbox, wrote);
    }
    return G_SOURCE_REMOVE;
}

static void xz_wire_send(XzWireState *s, const struct iovec *iov, int iovcnt, size_t size)
{
    uint8_t frame[WIRE_HEADER + WIRE_FRAME_MAX];

    if (s->cut) {
        return;
    }
    if (!qemu_chr_fe_backend_open(&s->chr) || size > WIRE_FRAME_MAX ||
        fifo8_num_free(&s->outbox) < WIRE_HEADER + size) {
        s->dropped++;
        return;
    }
    wire_header(frame, size);
    iov_to_buf(iov, iovcnt, 0, frame + WIRE_HEADER, size);
    fifo8_push_all(&s->outbox, frame, WIRE_HEADER + size);
    s->sent++;
    if (!s->watch) {
        xz_wire_drain(NULL, G_IO_OUT, s);
    }
}

static ssize_t xz_wire_receive_iov(NetFilterState *nf, NetClientState *sender, unsigned flags,
                                   const struct iovec *iov, int iovcnt, NetPacketSent *sent_cb)
{
    XzWireState *s = XZ_WIRE(nf);
    size_t size = iov_size(iov, iovcnt);
    uint8_t destination[6];
    WireRoute route;

    /* from the router to the guest: not the wire's */
    if (sender == nf->netdev || size < WIRE_FRAME_MIN) {
        return 0;
    }
    iov_to_buf(iov, iovcnt, 0, destination, sizeof(destination));
    route = wire_route(destination);
    if (route == WIRE_TO_ROUTER) {
        return 0;
    }
    xz_wire_send(s, iov, iovcnt, size);
    /* a frame for the other guest alone is taken here: the router never sees it */
    return route == WIRE_TO_BOTH ? 0 : size;
}

/* A frame from the other machine: to the guest, as if from its router, past the filters
 * after this one. */
static void xz_wire_frame(void *opaque, const uint8_t *frame, uint32_t length)
{
    XzWireState *s = opaque;
    NetFilterState *nf = NETFILTER(s);
    struct iovec iov = { .iov_base = (void *)frame, .iov_len = length };

    if (s->cut) {
        return;
    }
    if (wire_is_router(frame + 6)) {
        s->refused++;
        return;
    }
    s->received++;
    qemu_netfilter_pass_to_next(nf->netdev, 0, &iov, 1, nf);
}

static int xz_wire_can_read(void *opaque)
{
    return WIRE_HEADER + WIRE_FRAME_MAX;
}

static void xz_wire_read(void *opaque, const uint8_t *buf, int size)
{
    XzWireState *s = opaque;

    if (!wire_reader_feed(&s->reader, buf, size, xz_wire_frame, s)) {
        /* the stream is lost: what follows is read as the start of a frame, which a peer
         * that wrote a bad length will not give; reopening the socket starts it again */
        s->refused++;
    }
}

static void xz_wire_event(void *opaque, QEMUChrEvent event)
{
    XzWireState *s = opaque;

    if (event == CHR_EVENT_OPENED || event == CHR_EVENT_CLOSED) {
        /* a new peer starts at a frame's beginning, and nothing queued for the old one goes
         * to it */
        wire_reader_reset(&s->reader);
        fifo8_reset(&s->outbox);
    }
}

static void xz_wire_setup(NetFilterState *nf, Error **errp)
{
    XzWireState *s = XZ_WIRE(nf);
    Chardev *chr;

    if (!s->chardev) {
        error_setg(errp, "xdj-xz-wire: a chardev, the wire's socket, is needed");
        return;
    }
    chr = qemu_chr_find(s->chardev);
    if (!chr) {
        error_setg(errp, "xdj-xz-wire: no chardev %s", s->chardev);
        return;
    }
    if (!qemu_chr_fe_init(&s->chr, chr, errp)) {
        return;
    }
    fifo8_create(&s->outbox, XZ_WIRE_OUTBOX);
    wire_reader_reset(&s->reader);
    qemu_chr_fe_set_handlers(&s->chr, xz_wire_can_read, xz_wire_read, xz_wire_event, NULL, s, NULL, true);
}

static void xz_wire_cleanup(NetFilterState *nf)
{
    XzWireState *s = XZ_WIRE(nf);

    if (s->watch) {
        g_source_remove(s->watch);
        s->watch = 0;
    }
    qemu_chr_fe_deinit(&s->chr, false);
    if (s->outbox.data) {
        fifo8_destroy(&s->outbox);
    }
}

static char *xz_wire_get_chardev(Object *obj, Error **errp)
{
    return g_strdup(XZ_WIRE(obj)->chardev);
}

static void xz_wire_set_chardev(Object *obj, const char *value, Error **errp)
{
    XzWireState *s = XZ_WIRE(obj);

    g_free(s->chardev);
    s->chardev = g_strdup(value);
}

static bool xz_wire_get_cut(Object *obj, Error **errp)
{
    return XZ_WIRE(obj)->cut;
}

static void xz_wire_set_cut(Object *obj, bool value, Error **errp)
{
    XzWireState *s = XZ_WIRE(obj);

    s->cut = value;
    if (value && s->outbox.data) {
        fifo8_reset(&s->outbox);
    }
}

static void xz_wire_init(Object *obj)
{
    XzWireState *s = XZ_WIRE(obj);

    object_property_add_uint32_ptr(obj, "sent", &s->sent, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(obj, "received", &s->received, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(obj, "dropped", &s->dropped, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(obj, "refused", &s->refused, OBJ_PROP_FLAG_READ);
}

static void xz_wire_finalize(Object *obj)
{
    g_free(XZ_WIRE(obj)->chardev);
}

static void xz_wire_class_init(ObjectClass *klass, const void *data)
{
    NetFilterClass *nfc = NETFILTER_CLASS(klass);

    nfc->setup = xz_wire_setup;
    nfc->cleanup = xz_wire_cleanup;
    nfc->receive_iov = xz_wire_receive_iov;
    object_class_property_add_str(klass, "chardev", xz_wire_get_chardev, xz_wire_set_chardev);
    object_class_property_add_bool(klass, "cut", xz_wire_get_cut, xz_wire_set_cut);
}

static const TypeInfo xz_wire_types[] = {
    {
        .name = TYPE_XZ_WIRE,
        .parent = TYPE_NETFILTER,
        .instance_size = sizeof(XzWireState),
        .instance_init = xz_wire_init,
        .instance_finalize = xz_wire_finalize,
        .class_init = xz_wire_class_init,
    },
};

DEFINE_TYPES(xz_wire_types)
