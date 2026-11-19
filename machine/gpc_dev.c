/*
 * The i.MX6's general power controller as a QEMU device: the controller of gpc.c behind a
 * register window, with one output line, "pu-power": whether the graphics and video domain
 * has power. The models of the cores in that domain take it as their "powered" input.
 *
 * An access to the power-gating registers from user mode fails, as the read of them on
 * the unit did. Every counter the controller keeps is a read-only QOM property,
 * "count-<name>" (gpc_count_name).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "qemu/module.h"
#include "xdj-xz.h"
#include "gpc.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzGpcState, XZ_GPC)

struct XzGpcState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    qemu_irq pu_power;
    Gpc controller;
};

static MemTxResult xz_gpc_read(void *opaque, hwaddr offset, uint64_t *data, unsigned size,
                               MemTxAttrs attrs)
{
    XzGpcState *s = opaque;
    uint32_t value;
    bool ok = gpc_read(&s->controller, offset, attrs.user, &value);

    *data = value;
    return ok ? MEMTX_OK : MEMTX_ERROR;
}

static MemTxResult xz_gpc_write(void *opaque, hwaddr offset, uint64_t value, unsigned size,
                                MemTxAttrs attrs)
{
    XzGpcState *s = opaque;
    bool ok = gpc_write(&s->controller, offset, attrs.user, value);

    qemu_set_irq(s->pu_power, s->controller.pu_on);
    return ok ? MEMTX_OK : MEMTX_ERROR;
}

static const MemoryRegionOps xz_gpc_ops = {
    .read_with_attrs = xz_gpc_read,
    .write_with_attrs = xz_gpc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void xz_gpc_reset(DeviceState *dev)
{
    XzGpcState *s = XZ_GPC(dev);

    gpc_reset(&s->controller);
    qemu_set_irq(s->pu_power, s->controller.pu_on);
}

static void xz_gpc_realize(DeviceState *dev, Error **errp)
{
    XzGpcState *s = XZ_GPC(dev);

    gpc_reset(&s->controller);
    memory_region_init_io(&s->mmio, OBJECT(dev), &xz_gpc_ops, s, TYPE_XZ_GPC, GPC_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    qdev_init_gpio_out_named(dev, &s->pu_power, "pu-power", 1);
    for (int i = 0; i < GPC_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", gpc_count_name[i]);

        object_property_add_uint32_ptr(OBJECT(dev), name, &s->controller.count[i],
                                       OBJ_PROP_FLAG_READ);
    }
}

static void xz_gpc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_gpc_realize;
    device_class_set_legacy_reset(dc, xz_gpc_reset);
    dc->desc = "i.MX6 general power controller (GPC)";
}

static const TypeInfo xz_gpc_types[] = {
    {
        .name = TYPE_XZ_GPC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzGpcState),
        .class_init = xz_gpc_class_init,
    },
};

DEFINE_TYPES(xz_gpc_types)
