/*
 * The i.MX6's DDR memory controller as a QEMU device: the controller of mmdc.c behind a
 * register window. The part has two, one for each half of the data bus; the board makes
 * both. Every counter is a read-only QOM property, "count-<name>" (mmdc_count_name).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "qemu/module.h"
#include "xdj-xz.h"
#include "mmdc.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzMmdcState, XZ_MMDC)

struct XzMmdcState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    Mmdc controller;
};

static uint64_t xz_mmdc_read(void *opaque, hwaddr offset, unsigned size)
{
    XzMmdcState *s = opaque;

    return mmdc_read(&s->controller, offset);
}

static void xz_mmdc_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzMmdcState *s = opaque;

    mmdc_write(&s->controller, offset, value);
}

static const MemoryRegionOps xz_mmdc_ops = {
    .read = xz_mmdc_read,
    .write = xz_mmdc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void xz_mmdc_reset(DeviceState *dev)
{
    mmdc_reset(&XZ_MMDC(dev)->controller);
}

static void xz_mmdc_realize(DeviceState *dev, Error **errp)
{
    XzMmdcState *s = XZ_MMDC(dev);

    mmdc_reset(&s->controller);
    memory_region_init_io(&s->mmio, OBJECT(dev), &xz_mmdc_ops, s, TYPE_XZ_MMDC, MMDC_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    for (int i = 0; i < MMDC_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", mmdc_count_name[i]);

        object_property_add_uint32_ptr(OBJECT(dev), name, &s->controller.count[i],
                                       OBJ_PROP_FLAG_READ);
    }
}

static void xz_mmdc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_mmdc_realize;
    device_class_set_legacy_reset(dc, xz_mmdc_reset);
    dc->desc = "i.MX6 DDR memory controller (MMDC)";
}

static const TypeInfo xz_mmdc_types[] = {
    {
        .name = TYPE_XZ_MMDC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzMmdcState),
        .class_init = xz_mmdc_class_init,
    },
};

DEFINE_TYPES(xz_mmdc_types)
