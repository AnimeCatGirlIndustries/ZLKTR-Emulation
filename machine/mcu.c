/*
 * Pioneer DJ XDJ-XZ machine: a panel microcontroller on an SPI bus.
 * One device model per file in this directory; xdj-xz.h says how a model is added.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/ssi/ssi.h"
#include "hw/irq.h"
#include "hw/resettable.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "chardev/char-fe.h"
#include "qemu/fifo8.h"
#include "mcu_check.h"
#include "qemu/module.h"
#include "system/runstate.h"
#include "xdj-xz.h"

/* ---- a panel microcontroller: an SPI peripheral that is a byte pipe to a chardev ------
 *
 * The SoC is master and clocks bytes; the model knows nothing about frames. Bytes the
 * chardev's peer writes are queued and go out on MISO one per clocked byte (0x00 when the
 * queue is empty); every MOSI byte is written to the chardev. The "ready" output is asserted
 * while bytes are queued: low for the ready lines of the mixer and jog display buses, high
 * ("active-high") for the request lines of the power and panel microcontrollers, as the
 * schematic's pulls have them idle. The peer (the caller, at the socket's far end) owns framing,
 * CRC and timing, the way the microcontroller's firmware does.
 *
 * "cs" is an input for the two devices that have a chip select (active low); the other
 * three have none on the board and are always selected.
 *
 * A polled microcontroller ("reply-len" set: the power and panel ones, which the SoC asks
 * every 2 ms without looking at a line) is not a pipe: it answers every select period with
 * its present reply from the first byte, as the real one does, and zeros after it. The
 * peer sets the reply by writing reply-len bytes; until it has, the reply is zeros. Of
 * what the SoC sends, the peer is handed each select period's bytes only when they differ
 * from the period before, so a frame repeated 500 times a second is one message. The
 * request line is never raised: neither moves on the unit.
 *
 * The power controller ("power-controller") removes the machine's supply when the SoC
 * sends it the last frame while its reply says the power switch is off, as on the unit.
 * The switch is read as the driver reads it: byte 27 of a reply that passes the links'
 * check (mcu_check.c), 0 off. A reply that fails the check, the all-zero one of a machine
 * with no peer among them, says nothing of the switch, and the supply stays. With the
 * switch on, or no good reply, the last frame is counted ("last-frames") and nothing more
 * happens; that the unit does nothing then is a guess, not measured.
 *
 * Nothing here waits for the peer. What the SoC sent is queued (up to XZ_MCU_OUTBOX bytes)
 * and handed to the socket as the peer reads; a write that waited for a peer that was not
 * reading stopped the whole machine, its timers and its other processors with it, for as
 * long as the peer took. Past the queue's size bytes are dropped and counted ("dropped").
 */

OBJECT_DECLARE_SIMPLE_TYPE(XzMcuState, XZ_MCU)

#define XZ_MCU_FIFO 4096
#define XZ_MCU_OUT 64
#define XZ_MCU_OUTBOX (1024 * 1024)
#define XZ_MCU_FRAME 256
/* the power controller's reply: the power switch; the last frame: its two marks */
#define XZ_POWER_SWITCH_AT 27
#define XZ_POWER_LAST_ONE_AT 109
#define XZ_POWER_LAST_MARK_AT 111
#define XZ_POWER_LAST_MARK 0x53

struct XzMcuState {
    SSIPeripheral parent_obj;
    CharFrontend chr;
    Fifo8 miso;
    uint8_t out[XZ_MCU_OUT];
    uint32_t out_len;
    qemu_irq ready;
    bool active_high;
    bool has_cs;
    bool selected;
    /* a polled microcontroller */
    uint32_t reply_len;             /* 0: a pipe */
    uint8_t reply[XZ_MCU_FRAME];
    uint8_t next[XZ_MCU_FRAME];     /* the peer's bytes until they are a whole reply */
    uint32_t next_len;
    uint32_t pos;                   /* bytes clocked this select period */
    uint8_t in[XZ_MCU_FRAME];       /* what the SoC sent this period, and the period before */
    uint8_t last_in[XZ_MCU_FRAME];
    uint32_t last_in_len;
    bool power_controller;
    uint32_t last_frames;
    uint32_t periods;
    /* what the SoC sent, on its way to the peer */
    Fifo8 outbox;
    guint outbox_watch;
    uint32_t dropped;
};

static void xz_mcu_update_ready(XzMcuState *s)
{
    bool queued = !fifo8_is_empty(&s->miso);

    qemu_set_irq(s->ready, queued == s->active_high);
}

/* Hand the peer what it will take now; what it will not take waits for it to read. */
static gboolean xz_mcu_drain(void *do_not_use, GIOCondition cond, void *opaque)
{
    XzMcuState *s = opaque;

    s->outbox_watch = 0;
    while (!fifo8_is_empty(&s->outbox)) {
        uint32_t n;
        const uint8_t *bytes = fifo8_peek_bufptr(&s->outbox, fifo8_num_used(&s->outbox), &n);
        int wrote = qemu_chr_fe_write(&s->chr, bytes, n);

        if (wrote <= 0) {
            s->outbox_watch = qemu_chr_fe_add_watch(&s->chr, G_IO_OUT | G_IO_HUP, xz_mcu_drain, s);
            if (!s->outbox_watch) {
                /* a peer that cannot be waited for: what is queued is lost */
                s->dropped += fifo8_num_used(&s->outbox);
                fifo8_reset(&s->outbox);
            }
            break;
        }
        fifo8_drop(&s->outbox, wrote);
    }
    return G_SOURCE_REMOVE;
}

/* Bytes for the peer: never waited for. With no peer they go nowhere, as before. */
static void xz_mcu_send(XzMcuState *s, const uint8_t *bytes, uint32_t len)
{
    uint32_t room = fifo8_num_free(&s->outbox);

    if (!qemu_chr_fe_backend_connected(&s->chr)) {
        return;
    }
    if (len > room) {
        s->dropped += len - room;
        len = room;
    }
    if (len) {
        fifo8_push_all(&s->outbox, bytes, len);
    }
    if (!s->outbox_watch) {
        xz_mcu_drain(NULL, G_IO_OUT, s);
    }
}

static void xz_mcu_flush(XzMcuState *s)
{
    if (s->out_len) {
        xz_mcu_send(s, s->out, s->out_len);
    }
    s->out_len = 0;
}

/* A polled microcontroller's select period ended: what the SoC sent in it. */
static void xz_mcu_period(XzMcuState *s)
{
    uint32_t n = MIN(s->pos, XZ_MCU_FRAME);

    if (!n) {
        return;
    }
    s->periods++;
    if (n != s->last_in_len || memcmp(s->in, s->last_in, n)) {
        memcpy(s->last_in, s->in, n);
        s->last_in_len = n;
        xz_mcu_send(s, s->in, n);
    }
    if (s->power_controller && n > XZ_POWER_LAST_MARK_AT &&
        s->in[XZ_POWER_LAST_MARK_AT] == XZ_POWER_LAST_MARK && s->in[XZ_POWER_LAST_ONE_AT] == 1) {
        s->last_frames++;
        if (s->reply_len > XZ_POWER_SWITCH_AT && mcu_check_frame(s->reply, s->reply_len) &&
            s->reply[XZ_POWER_SWITCH_AT] == 0) {
            qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
        }
    }
    s->pos = 0;
}

static uint32_t xz_mcu_transfer(SSIPeripheral *dev, uint32_t val)
{
    XzMcuState *s = XZ_MCU(dev);
    uint8_t miso = 0;

    if (s->has_cs && !s->selected) {
        return 0;
    }
    if (s->reply_len) {
        miso = s->pos < s->reply_len ? s->reply[s->pos] : 0;
        if (s->pos < XZ_MCU_FRAME) {
            s->in[s->pos] = val;
        }
        s->pos++;
        return miso;
    }
    if (!fifo8_is_empty(&s->miso)) {
        miso = fifo8_pop(&s->miso);
        if (fifo8_is_empty(&s->miso)) {
            xz_mcu_update_ready(s);
        }
        qemu_chr_fe_accept_input(&s->chr);
    }
    s->out[s->out_len++] = val;
    /* the stock drivers move 32-bit words: hand them on a word at a time */
    if (s->out_len >= 4 && (s->out_len % 4) == 0) {
        xz_mcu_flush(s);
    }
    return miso;
}

static void xz_mcu_cs(void *opaque, int n, int level)
{
    XzMcuState *s = XZ_MCU(opaque);

    s->selected = !level;
    if (s->reply_len) {
        if (level) {
            xz_mcu_period(s);
        } else {
            s->pos = 0;
        }
        return;
    }
    if (level) {
        xz_mcu_flush(s);
    }
}

static int xz_mcu_can_receive(void *opaque)
{
    XzMcuState *s = XZ_MCU(opaque);

    if (s->reply_len) {
        return s->reply_len - s->next_len;
    }
    return fifo8_num_free(&s->miso);
}

static void xz_mcu_receive(void *opaque, const uint8_t *buf, int size)
{
    XzMcuState *s = XZ_MCU(opaque);

    if (s->reply_len) {
        memcpy(s->next + s->next_len, buf, size);
        s->next_len += size;
        if (s->next_len == s->reply_len) {
            memcpy(s->reply, s->next, s->reply_len);
            s->next_len = 0;
        }
        return;
    }
    fifo8_push_all(&s->miso, buf, size);
    xz_mcu_update_ready(s);
}

static void xz_mcu_reset_hold(Object *obj, ResetType type)
{
    XzMcuState *s = XZ_MCU(obj);

    fifo8_reset(&s->miso);
    s->out_len = 0;
    s->selected = false;
    /* the reply is the microcontroller's own state and outlives the SoC's reset */
    s->pos = 0;
    s->last_in_len = 0;
}

/*
 * The line is raised in the exit phase: the SoC's GPIO block clears its inputs in its own
 * reset, and a level set before that is lost.
 */
static void xz_mcu_reset_exit(Object *obj, ResetType type)
{
    xz_mcu_update_ready(XZ_MCU(obj));
}

static void xz_mcu_realize(SSIPeripheral *dev, Error **errp)
{
    XzMcuState *s = XZ_MCU(dev);

    if (s->reply_len > XZ_MCU_FRAME || (s->reply_len && !s->has_cs)) {
        error_setg(errp, "xz-mcu: a polled microcontroller needs a chip select and a reply of at most %d bytes", XZ_MCU_FRAME);
        return;
    }
    fifo8_create(&s->miso, XZ_MCU_FIFO);
    fifo8_create(&s->outbox, XZ_MCU_OUTBOX);
    object_property_add_uint32_ptr(OBJECT(dev), "dropped", &s->dropped, OBJ_PROP_FLAG_READ);
    /* for a test: select periods seen, and last frames among them */
    object_property_add_uint32_ptr(OBJECT(dev), "periods", &s->periods, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(OBJECT(dev), "last-frames", &s->last_frames, OBJ_PROP_FLAG_READ);
    qdev_init_gpio_out_named(DEVICE(dev), &s->ready, "ready", 1);
    qdev_init_gpio_in_named(DEVICE(dev), xz_mcu_cs, "cs", 1);
    qemu_chr_fe_set_handlers(&s->chr, xz_mcu_can_receive, xz_mcu_receive,
                             NULL, NULL, s, NULL, true);
}

static const Property xz_mcu_properties[] = {
    DEFINE_PROP_CHR("chardev", XzMcuState, chr),
    DEFINE_PROP_BOOL("has-cs", XzMcuState, has_cs, false),
    DEFINE_PROP_BOOL("active-high", XzMcuState, active_high, false),
    DEFINE_PROP_UINT32("reply-len", XzMcuState, reply_len, 0),
    DEFINE_PROP_BOOL("power-controller", XzMcuState, power_controller, false),
};

static void xz_mcu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    SSIPeripheralClass *k = SSI_PERIPHERAL_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    k->realize = xz_mcu_realize;
    k->transfer = xz_mcu_transfer;
    k->cs_polarity = SSI_CS_NONE;   /* the select input is handled here, per device */
    rc->phases.hold = xz_mcu_reset_hold;
    rc->phases.exit = xz_mcu_reset_exit;
    device_class_set_props(dc, xz_mcu_properties);
}


static const TypeInfo xz_mcu_types[] = {
    {
        .name = TYPE_XZ_MCU,
        .parent = TYPE_SSI_PERIPHERAL,
        .instance_size = sizeof(XzMcuState),
        .class_init = xz_mcu_class_init,
    },
};

DEFINE_TYPES(xz_mcu_types)
