/*
 * The boot host on the machine's network, as a QEMU net filter: boothost.c's answer on the
 * netdev of the machine's user network.
 *
 * The board makes it, as /objects/boot-host on netdev n0, when the machine's property
 * "boot-host" is on (-M xdj-xz,boot-host=on): QEMU's -object takes only its own list of types.
 *
 * The host is the one the user network's file server is (its TFTP, at the network's host
 * address): a loader's DHCP broadcast still reaches the network's DHCP server, which gives the
 * lease, and this host's answer follows BOOTHOST_AFTER_NS later, as a second station's does
 * on a unit's network. One answer waits at a time: a broadcast that comes before the last
 * one's answer has gone takes its place.
 *
 * QOM properties: read-only "answered" (answers sent to the guest).
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/iov.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qom/object.h"
#include "net/filter.h"
#include "xdj-xz.h"
#include "boothost.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzBootHostState, XZ_BOOTHOST)

enum {
    /* from the guest's broadcast to the answer: a host on the same switch, 1 ms */
    BOOTHOST_AFTER_NS = 1000 * 1000,
    /* the longest frame looked at: a DHCP message is within one Ethernet frame */
    BOOTHOST_FRAME_MAX = 1514,
};

/* QEMU's user network at its defaults: its host, which is its file server, 10.0.2.2, and the
 * Ethernet address the network gives that host */
static const uint8_t xz_boothost_ip[4] = { 10, 0, 2, 2 };
static const uint8_t xz_boothost_mac[6] = { 0x52, 0x55, 10, 0, 2, 2 };

struct XzBootHostState {
    NetFilterState parent_obj;
    QEMUTimer *timer;
    uint8_t answer[BOOTHOST_ANSWER];
    uint32_t answered;
};

static void xz_boothost_send(void *opaque)
{
    XzBootHostState *s = opaque;
    NetFilterState *nf = NETFILTER(s);
    struct iovec iov = { .iov_base = s->answer, .iov_len = sizeof(s->answer) };

    s->answered++;
    /* to the guest, past the filters after this one */
    qemu_netfilter_pass_to_next(nf->netdev, 0, &iov, 1, nf);
}

static ssize_t xz_boothost_receive_iov(NetFilterState *nf, NetClientState *sender, unsigned flags,
                                       const struct iovec *iov, int iovcnt, NetPacketSent *sent_cb)
{
    XzBootHostState *s = XZ_BOOTHOST(nf);
    uint8_t frame[BOOTHOST_FRAME_MAX];
    size_t size = iov_size(iov, iovcnt);

    /* only what the guest sends is a question; the frame goes on to the network either way */
    if (sender == nf->netdev || size > sizeof(frame)) {
        return 0;
    }
    iov_to_buf(iov, iovcnt, 0, frame, size);
    if (boothost_answer(frame, size, xz_boothost_mac, xz_boothost_ip, xz_boothost_ip, s->answer)) {
        timer_mod(s->timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + BOOTHOST_AFTER_NS);
    }
    return 0;
}

static void xz_boothost_setup(NetFilterState *nf, Error **errp)
{
    XzBootHostState *s = XZ_BOOTHOST(nf);

    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_boothost_send, s);
}

static void xz_boothost_cleanup(NetFilterState *nf)
{
    XzBootHostState *s = XZ_BOOTHOST(nf);

    if (s->timer) {
        timer_free(s->timer);
        s->timer = NULL;
    }
}

static void xz_boothost_init(Object *obj)
{
    XzBootHostState *s = XZ_BOOTHOST(obj);

    object_property_add_uint32_ptr(obj, "answered", &s->answered, OBJ_PROP_FLAG_READ);
}

static void xz_boothost_class_init(ObjectClass *klass, const void *data)
{
    NetFilterClass *nfc = NETFILTER_CLASS(klass);

    nfc->setup = xz_boothost_setup;
    nfc->cleanup = xz_boothost_cleanup;
    nfc->receive_iov = xz_boothost_receive_iov;
}

static const TypeInfo xz_boothost_types[] = {
    {
        .name = TYPE_XZ_BOOTHOST,
        .parent = TYPE_NETFILTER,
        .instance_size = sizeof(XzBootHostState),
        .instance_init = xz_boothost_init,
        .class_init = xz_boothost_class_init,
    },
};

DEFINE_TYPES(xz_boothost_types)
