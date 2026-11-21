/*
 * The deck's sound path as a QEMU device: the SSIs, the audio mux and SDMA of sound.c behind
 * their four windows, SDMA's interrupt line, and the far end's clock run from the guest's
 * time.
 *
 * The clock: frames of the far end's clock are counted from the guest's clock at the rate of
 * the property "rate-millihertz" (44,100,400: the unit's, by the SoC's clock), at every look
 * at the path (a register access, a property read) and by a timer. The timer is set to the
 * guest time of the frame at which a channel next finishes a descriptor, the one thing a
 * guest is told of without looking, so a period's interrupt bit is set at its own frame;
 * the bursts between are counted then or at the next look, not one timer each: a timer a
 * burst, ten thousand a second and more with two links playing, kept QEMU's main loop from
 * the machine's other work and cost a third of the display's frames. With nothing running
 * there is no timer.
 *
 * The far end, for a test, over the monitor (/machine/sound): "clock-1" and "clock-2", true
 * while the link's clock runs, false to hold it; "record-ramp", a count on the record input
 * in place of the decks' mix; "capture", true to be told everything the far end sees;
 * "frames", the one clock's count; "count-<name>" (sound_count_name), "capture-dropped".
 *
 * The capture goes to the chardev "sound": records of 20 bytes, little-endian: the frame
 * (64 bits) on the far end's one clock; the kind and the link (a byte each); flags (16
 * bits); two words. The kinds are sound.h's SOUND_HEARD_*, and 9: records were dropped, their
 * count in the first word, because the reader fell behind. When capture goes true the first
 * records say what stands (sound_tell_state). Nothing waits for the reader: and nothing is
 * kept for one that is not there, so a reader connects once, for the machine's life, before
 * it sets capture; a connection made an instant before may not have been accepted yet.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "chardev/char-fe.h"
#include "qemu/fifo8.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "system/address-spaces.h"
#include "xdj-xz.h"
#include "sound.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzSoundState, XZ_SOUND)

#define XZ_SOUND_RECORD 20
/* the records waiting for the reader: 2^20 */
#define XZ_SOUND_OUTBOX (XZ_SOUND_RECORD << 20)
#define XZ_SOUND_HEARD_DROPPED 9

struct XzSoundState {
    SysBusDevice parent_obj;
    MemoryRegion ssi[SOUND_LINKS];
    MemoryRegion audmux;
    MemoryRegion sdma;
    qemu_irq irq;
    CharFrontend chr;
    QEMUTimer *timer;
    uint64_t rate_millihertz;
    /* frames counted so far, and the guest time they are counted from */
    uint64_t counted;
    int64_t since;
    Sound sound;
    /* the capture */
    bool capture;
    Fifo8 outbox;
    bool outbox_made;
    guint outbox_watch;
    uint32_t dropped;           /* records dropped since the last one that said so */
    uint32_t dropped_total;
};

/* ---- the capture's records, never waited for ---- */

static gboolean xz_sound_drain(void *do_not_use, GIOCondition cond, void *opaque)
{
    XzSoundState *s = opaque;

    s->outbox_watch = 0;
    while (!fifo8_is_empty(&s->outbox)) {
        uint32_t n;
        const uint8_t *bytes = fifo8_peek_bufptr(&s->outbox, fifo8_num_used(&s->outbox), &n);
        int wrote = qemu_chr_fe_write(&s->chr, bytes, n);

        if (wrote <= 0) {
            s->outbox_watch = qemu_chr_fe_add_watch(&s->chr, G_IO_OUT | G_IO_HUP, xz_sound_drain, s);
            if (!s->outbox_watch) {
                fifo8_reset(&s->outbox);
            }
            break;
        }
        fifo8_drop(&s->outbox, wrote);
    }
    return G_SOURCE_REMOVE;
}

static void xz_sound_record(XzSoundState *s, unsigned kind, unsigned link, uint64_t frame, uint32_t left,
                            uint32_t right, unsigned flags)
{
    uint8_t r[XZ_SOUND_RECORD];

    stq_le_p(r, frame);
    r[8] = kind;
    r[9] = link;
    stw_le_p(r + 10, flags);
    stl_le_p(r + 12, left);
    stl_le_p(r + 16, right);
    fifo8_push_all(&s->outbox, r, sizeof(r));
}

static void xz_sound_heard(void *opaque, unsigned kind, unsigned link, uint64_t frame, uint32_t left,
                           uint32_t right, unsigned flags)
{
    XzSoundState *s = opaque;

    if (!s->capture || !qemu_chr_fe_backend_connected(&s->chr)) {
        return;
    }
    /* room is kept for the record that says records were dropped */
    if (fifo8_num_free(&s->outbox) < 2 * XZ_SOUND_RECORD) {
        s->dropped++;
        s->dropped_total++;
        return;
    }
    if (s->dropped) {
        xz_sound_record(s, XZ_SOUND_HEARD_DROPPED, 0, frame, s->dropped, 0, 0);
        s->dropped = 0;
    }
    xz_sound_record(s, kind, link, frame, left, right, flags);
}

static void xz_sound_flush(XzSoundState *s)
{
    if (s->outbox_made && !s->outbox_watch && !fifo8_is_empty(&s->outbox)) {
        xz_sound_drain(NULL, G_IO_OUT, s);
    }
}

/* ---- the guest's memory ---- */

static bool xz_sound_read_memory(void *opaque, uint32_t address, void *data, uint32_t length)
{
    return address_space_read(&address_space_memory, address, MEMTXATTRS_UNSPECIFIED, data, length) == MEMTX_OK;
}

static bool xz_sound_write_memory(void *opaque, uint32_t address, const void *data, uint32_t length)
{
    return address_space_write(&address_space_memory, address, MEMTXATTRS_UNSPECIFIED, data, length) == MEMTX_OK;
}

/* ---- the far end's clock ---- */

/* The guest time at which frame `frame` (counted from `since`) ends. */
static int64_t xz_sound_time_of(XzSoundState *s, uint64_t frame)
{
    /* a nanosecond on, so that the count made at that time has reached the frame */
    return s->since + muldiv64(frame * 1000, 1000000000, s->rate_millihertz) + 1;
}

/* Count the frames that have ended by now; then the line, the reader, the timer. */
static void xz_sound_update(XzSoundState *s)
{
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    /* nanoseconds times millihertz, over ten to the twelfth */
    uint64_t due = muldiv64(now - s->since, s->rate_millihertz, 1000000000) / 1000;
    uint32_t wait;

    while (due > s->counted) {
        uint64_t n = MIN(due - s->counted, 1u << 30);

        sound_frames(&s->sound, n);
        s->counted += n;
    }
    qemu_set_irq(s->irq, sound_sdma_line(&s->sound));
    xz_sound_flush(s);
    wait = sound_frames_until_period(&s->sound);
    if (wait) {
        timer_mod(s->timer, xz_sound_time_of(s, s->counted + wait));
    } else {
        timer_del(s->timer);
    }
}

static void xz_sound_tick(void *opaque)
{
    xz_sound_update(opaque);
}

/* ---- the registers ---- */

static uint64_t xz_ssi_read(void *opaque, hwaddr offset, unsigned size)
{
    MemoryRegion *mr = opaque;
    XzSoundState *s = XZ_SOUND(memory_region_owner(mr));
    uint32_t value;

    xz_sound_update(s);
    value = sound_ssi_read(&s->sound, mr - s->ssi, offset);
    xz_sound_update(s);
    return value;
}

static void xz_ssi_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    MemoryRegion *mr = opaque;
    XzSoundState *s = XZ_SOUND(memory_region_owner(mr));

    xz_sound_update(s);
    sound_ssi_write(&s->sound, mr - s->ssi, offset, value);
    xz_sound_update(s);
}

static uint64_t xz_audmux_read(void *opaque, hwaddr offset, unsigned size)
{
    XzSoundState *s = opaque;

    return sound_audmux_read(&s->sound, offset);
}

static void xz_audmux_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzSoundState *s = opaque;

    xz_sound_update(s);
    sound_audmux_write(&s->sound, offset, value);
    xz_sound_update(s);
}

static uint64_t xz_sdma_read(void *opaque, hwaddr offset, unsigned size)
{
    XzSoundState *s = opaque;

    xz_sound_update(s);
    return sound_sdma_read(&s->sound, offset);
}

static void xz_sdma_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzSoundState *s = opaque;

    xz_sound_update(s);
    sound_sdma_write(&s->sound, offset, value);
    xz_sound_update(s);
}

#define XZ_SOUND_OPS(name)                              \
    static const MemoryRegionOps xz_##name##_ops = {    \
        .read = xz_##name##_read,                       \
        .write = xz_##name##_write,                     \
        .endianness = DEVICE_LITTLE_ENDIAN,             \
        .valid.min_access_size = 4,                     \
        .valid.max_access_size = 4,                     \
        .impl.min_access_size = 4,                      \
        .impl.max_access_size = 4,                      \
    }

XZ_SOUND_OPS(ssi);
XZ_SOUND_OPS(audmux);
XZ_SOUND_OPS(sdma);

/* ---- the far end's properties ---- */

static void xz_sound_get_clock(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    bool *held = opaque, running = !*held;

    visit_type_bool(v, name, &running, errp);
}

static void xz_sound_set_clock(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzSoundState *s = XZ_SOUND(obj);
    bool *held = opaque, running;

    if (visit_type_bool(v, name, &running, errp)) {
        xz_sound_update(s);
        *held = !running;
        xz_sound_update(s);
    }
}

static void xz_sound_get_flag(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    visit_type_bool(v, name, opaque, errp);
}

static void xz_sound_set_ramp(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzSoundState *s = XZ_SOUND(obj);
    bool value;

    if (visit_type_bool(v, name, &value, errp)) {
        xz_sound_update(s);
        s->sound.record_ramp = value;
    }
}

static void xz_sound_set_capture(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzSoundState *s = XZ_SOUND(obj);
    bool value;

    if (!visit_type_bool(v, name, &value, errp)) {
        return;
    }
    xz_sound_update(s);
    if (value && !s->outbox_made) {
        fifo8_create(&s->outbox, XZ_SOUND_OUTBOX);
        s->outbox_made = true;
    }
    if (value && !s->capture) {
        /* a listener that begins in the middle is told what stands */
        s->capture = true;
        s->dropped = 0;
        sound_tell_state(&s->sound);
    }
    s->capture = value;
    xz_sound_flush(s);
}

static void xz_sound_get_frames(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzSoundState *s = XZ_SOUND(obj);
    uint64_t frames;

    xz_sound_update(s);
    frames = s->sound.clock;
    visit_type_uint64(v, name, &frames, errp);
}

static void xz_sound_get_count(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzSoundState *s = XZ_SOUND(obj);

    xz_sound_update(s);
    visit_type_uint32(v, name, opaque, errp);
}

/* ---- the device ---- */

static void xz_sound_reset(DeviceState *dev)
{
    XzSoundState *s = XZ_SOUND(dev);

    /* the SoC's blocks are reset; the far end's clock goes on, and what a test set of it stays */
    xz_sound_update(s);
    sound_reset(&s->sound);
    xz_sound_update(s);
}

static void xz_sound_realize(DeviceState *dev, Error **errp)
{
    static const char *const ssi_name[SOUND_LINKS] = { "xdj-xz-ssi1", "xdj-xz-ssi2" };
    XzSoundState *s = XZ_SOUND(dev);
    Object *obj = OBJECT(dev);
    SoundMemory memory = { xz_sound_read_memory, xz_sound_write_memory, xz_sound_heard, s };

    if (s->rate_millihertz == 0 || s->rate_millihertz > UINT32_MAX) {
        error_setg(errp, "%s: rate-millihertz must be between 1 and %u", TYPE_XZ_SOUND, UINT32_MAX);
        return;
    }
    sound_init(&s->sound, &memory);
    for (unsigned n = 0; n < SOUND_LINKS; n++) {
        memory_region_init_io(&s->ssi[n], obj, &xz_ssi_ops, &s->ssi[n], ssi_name[n], SSI_REGION);
        sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->ssi[n]);
    }
    memory_region_init_io(&s->audmux, obj, &xz_audmux_ops, s, "xdj-xz-audmux", AUDMUX_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->audmux);
    memory_region_init_io(&s->sdma, obj, &xz_sdma_ops, s, "xdj-xz-sdma", SDMA_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->sdma);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->irq);
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_sound_tick, s);
    s->since = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    qemu_chr_fe_set_handlers(&s->chr, NULL, NULL, NULL, NULL, s, NULL, true);
    object_property_add(obj, "clock-1", "bool", xz_sound_get_clock, xz_sound_set_clock, NULL, &s->sound.held[0]);
    object_property_add(obj, "clock-2", "bool", xz_sound_get_clock, xz_sound_set_clock, NULL, &s->sound.held[1]);
    object_property_add(obj, "record-ramp", "bool", xz_sound_get_flag, xz_sound_set_ramp, NULL,
                        &s->sound.record_ramp);
    object_property_add(obj, "capture", "bool", xz_sound_get_flag, xz_sound_set_capture, NULL, &s->capture);
    object_property_add(obj, "frames", "uint64", xz_sound_get_frames, NULL, NULL, NULL);
    object_property_add(obj, "capture-dropped", "uint32", xz_sound_get_count, NULL, NULL, &s->dropped_total);
    for (int i = 0; i < SOUND_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", sound_count_name[i]);

        object_property_add(obj, name, "uint32", xz_sound_get_count, NULL, NULL, &s->sound.count[i]);
    }
}

static const Property xz_sound_properties[] = {
    DEFINE_PROP_CHR("chardev", XzSoundState, chr),
    DEFINE_PROP_UINT64("rate-millihertz", XzSoundState, rate_millihertz, 44100400),
};

static void xz_sound_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_sound_realize;
    device_class_set_legacy_reset(dc, xz_sound_reset);
    device_class_set_props(dc, xz_sound_properties);
    dc->desc = "i.MX6 SSI1, SSI2, audio mux and SDMA's SSI channels, with the far end's clock";
}

static const TypeInfo xz_sound_types[] = {
    {
        .name = TYPE_XZ_SOUND,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzSoundState),
        .class_init = xz_sound_class_init,
    },
};

DEFINE_TYPES(xz_sound_types)
