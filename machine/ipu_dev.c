/*
 * The i.MX6's image processing unit as a QEMU device: the registers of ipu.c behind the
 * unit's window, its two interrupt lines ("sync" and "error"), and a frame's end once a
 * frame while a display scans out.
 *
 * The frame's time is the property "frame-ns": 16,240,000 by default, the deck's panel as
 * both the loader and the kernel set it (800 by 480 in totals of 928 by 525 at 30 MHz,
 * 61.58 Hz). It is not yet read from the display interface's own counters, which hold it.
 * A ready buffer is taken IPU_TAKE_NS after each frame's end, in the blanking, as measured
 * on the unit (ipu.h); the frame must be longer than that.
 *
 * The picture: what channel 23 scans out is a QEMU display of this device, read from the
 * guest's memory when a display is looked at (a screen dump over the monitor: `screendump`
 * with device "ipu1"). The display exists from the first time a display scans out, so a
 * machine whose guest never starts the unit has no display of it and its other displays
 * keep their numbers. A colour of eight bits is shown unchanged, a narrower one widened.
 * With nothing scanning out the display is black.
 *
 * Input line "reset": the unit's reset from the SoC's reset controller (a pulse). A reset
 * of the machine resets it too.
 *
 * QOM properties, read-only: "scanning" (a display interface and a display channel
 * enabled), "conf" and "cha-en" (IPU_CONF and IDMAC_CHA_EN), "count-<name>"
 * (ipu_count_name).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "system/address-spaces.h"
#include "ui/console.h"
#include "xdj-xz.h"
#include "ipu.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzIpuState, XZ_IPU)

struct XzIpuState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    qemu_irq sync;
    qemu_irq error;
    QEMUTimer *frame;
    uint64_t frame_ns;
    /* the picture's display, made when a display first scans out */
    QemuConsole *console;
    /* while a display scans out: when its frame under way ends, in the guest's time */
    bool counting;
    int64_t frame_ends;
    /* after a frame's end: when the unit takes a ready buffer, while that is still to come */
    bool taking;
    int64_t take_at;
    uint32_t *words;
    Ipu unit;
};

/*
 * Frames end by the guest's time, not by this device's timer having run: the timer is
 * QEMU's main loop's, which a guest that polls registers without pause (a boot loader at its
 * prompt) keeps from running for seconds, and the frames that ended meanwhile are counted
 * here, at the next look at the unit: a register access, a property read, or the timer.
 */
static void xz_ipu_frames_ended(XzIpuState *s)
{
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    if (!ipu_scanning(&s->unit)) {
        s->counting = false;
        s->taking = false;
        return;
    }
    if (!s->counting) {
        s->counting = true;
        s->frame_ends = now + s->frame_ns;
        return;
    }
    for (;;) {
        /* in the order they happened: a take due before the next frame's end, then that end */
        if (s->taking && s->take_at <= now) {
            ipu_take(&s->unit);
            s->taking = false;
        } else if (now >= s->frame_ends) {
            /* frames that ended unseen, all but the last with their takes long past */
            uint64_t ended = 1 + (now - s->frame_ends) / s->frame_ns;

            if (ended > 1) {
                ipu_frames(&s->unit, MIN(ended - 1, UINT32_MAX));
                ipu_take(&s->unit);
                s->frame_ends += (ended - 1) * s->frame_ns;
            }
            ipu_frames(&s->unit, 1);
            s->taking = true;
            s->take_at = s->frame_ends + IPU_TAKE_NS;
            s->frame_ends += s->frame_ns;
        } else {
            return;
        }
    }
}

/* The picture, read from the guest's memory into the display: when someone looks. */
static void xz_ipu_show(void *opaque)
{
    XzIpuState *s = opaque;
    IpuPicture pic;
    DisplaySurface *surface;
    g_autofree uint8_t *line = NULL;
    uint32_t bytes;

    xz_ipu_frames_ended(s);
    if (!ipu_picture(&s->unit, &pic)) {
        surface = qemu_console_surface(s->console);
        memset(surface_data(surface), 0, (size_t)surface_stride(surface) * surface_height(surface));
        dpy_gfx_update_full(s->console);
        return;
    }
    surface = qemu_console_surface(s->console);
    if (surface_width(surface) != pic.width || surface_height(surface) != pic.height) {
        qemu_console_resize(s->console, pic.width, pic.height);
        surface = qemu_console_surface(s->console);
    }
    bytes = pic.bits / 8;
    line = g_malloc(pic.width * bytes);
    for (uint32_t y = 0; y < pic.height; y++) {
        uint32_t *out = (uint32_t *)((uint8_t *)surface_data(surface) + (size_t)y * surface_stride(surface));

        if (address_space_read(&address_space_memory, (hwaddr)pic.address + (hwaddr)y * pic.stride,
                               MEMTXATTRS_UNSPECIFIED, line, pic.width * bytes) != MEMTX_OK) {
            /* a buffer that is not memory: black */
            memset(line, 0, pic.width * bytes);
        }
        for (uint32_t x = 0; x < pic.width; x++) {
            const uint8_t *p = line + x * bytes;
            uint32_t pixel = p[0] | p[1] << 8 | (bytes > 2 ? p[2] << 16 : 0) | (bytes > 3 ? (uint32_t)p[3] << 24 : 0);
            uint8_t rgb[3];

            ipu_pixel(&pic, pixel, rgb);
            out[x] = (uint32_t)rgb[0] << 16 | rgb[1] << 8 | rgb[2];
        }
    }
    dpy_gfx_update_full(s->console);
}

static const GraphicHwOps xz_ipu_display = {
    .gfx_update = xz_ipu_show,
};

static void xz_ipu_update(XzIpuState *s)
{
    xz_ipu_frames_ended(s);
    qemu_set_irq(s->sync, ipu_sync_line(&s->unit));
    qemu_set_irq(s->error, ipu_error_line(&s->unit));
    /* the timer brings the frame's end to a guest that waits for its interrupt */
    if (s->counting) {
        timer_mod(s->frame, s->taking ? s->take_at : s->frame_ends);
    } else {
        timer_del(s->frame);
    }
}

static void xz_ipu_frame(void *opaque)
{
    XzIpuState *s = opaque;

    xz_ipu_update(s);
    /* the picture's display is made here, in QEMU's main loop, where displays are made: not
     * in the register write that starts the display, which a processor's thread makes */
    if (s->counting && !s->console) {
        s->console = graphic_console_init(DEVICE(s), 0, &xz_ipu_display, s);
        qemu_console_resize(s->console, 800, 480);
    }
}

static uint64_t xz_ipu_read(void *opaque, hwaddr offset, unsigned size)
{
    XzIpuState *s = opaque;

    xz_ipu_update(s);
    return ipu_read(&s->unit, offset);
}

static void xz_ipu_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzIpuState *s = opaque;

    xz_ipu_frames_ended(s);
    ipu_write(&s->unit, offset, value);
    xz_ipu_update(s);
}

static const MemoryRegionOps xz_ipu_ops = {
    .read = xz_ipu_read,
    .write = xz_ipu_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void xz_ipu_reset(DeviceState *dev)
{
    XzIpuState *s = XZ_IPU(dev);

    ipu_reset(&s->unit);
    s->counting = false;
    s->taking = false;
    xz_ipu_update(s);
}

/* the reset controller's line: the reset is done on its rising edge */
static void xz_ipu_reset_line(void *opaque, int n, int level)
{
    if (level) {
        xz_ipu_reset(DEVICE(opaque));
    }
}

static void xz_ipu_get_scanning(Object *obj, Visitor *v, const char *name, void *opaque,
                                Error **errp)
{
    XzIpuState *s = XZ_IPU(obj);
    bool scanning = ipu_scanning(&s->unit);

    visit_type_bool(v, name, &scanning, errp);
}

/* a count, read after the frames that have ended are counted */
static void xz_ipu_get_count(Object *obj, Visitor *v, const char *name, void *opaque,
                             Error **errp)
{
    XzIpuState *s = XZ_IPU(obj);
    uint32_t *count = opaque;

    xz_ipu_update(s);
    visit_type_uint32(v, name, count, errp);
}

static void xz_ipu_realize(DeviceState *dev, Error **errp)
{
    XzIpuState *s = XZ_IPU(dev);
    Object *obj = OBJECT(dev);

    if (s->frame_ns <= IPU_TAKE_NS) {
        error_setg(errp, "%s: frame-ns must be longer than a buffer's take, %u ns", TYPE_XZ_IPU, IPU_TAKE_NS);
        return;
    }
    s->words = g_new0(uint32_t, IPU_WORDS);
    ipu_init(&s->unit, s->words);
    memory_region_init_io(&s->mmio, obj, &xz_ipu_ops, s, TYPE_XZ_IPU, IPU_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->sync);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->error);
    qdev_init_gpio_in_named(dev, xz_ipu_reset_line, "reset", 1);
    s->frame = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_ipu_frame, s);
    object_property_add(obj, "scanning", "bool", xz_ipu_get_scanning, NULL, NULL, NULL);
    object_property_add_uint32_ptr(obj, "conf", &s->words[IPU_CONF / 4], OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(obj, "cha-en", &s->words[IPU_IDMAC_CHA_EN / 4], OBJ_PROP_FLAG_READ);
    for (int i = 0; i < IPU_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", ipu_count_name[i]);

        object_property_add(obj, name, "uint32", xz_ipu_get_count, NULL, NULL, &s->unit.count[i]);
    }
}

static const Property xz_ipu_properties[] = {
    DEFINE_PROP_UINT64("frame-ns", XzIpuState, frame_ns, 16240000),
};

static void xz_ipu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_ipu_realize;
    device_class_set_legacy_reset(dc, xz_ipu_reset);
    device_class_set_props(dc, xz_ipu_properties);
    dc->desc = "i.MX6 image processing unit, its registers";
}

static const TypeInfo xz_ipu_types[] = {
    {
        .name = TYPE_XZ_IPU,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzIpuState),
        .class_init = xz_ipu_class_init,
    },
};

DEFINE_TYPES(xz_ipu_types)
