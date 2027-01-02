/*
 * The i.MX6Q's pad controller as a QEMU device: the registers of iomuxc.c behind its 16 KiB
 * window, reset when the power controller has cycled the supply.
 *
 * Read-only QOM properties: "reg-OOO" and "writes-OOO" for each register (OOO its offset,
 * three lower-case hex digits: "reg-04c"); "dump", every register on a line of its own,
 * "OOO VVVVVVVV WRITES NAME"; and "count-<name>" for each count (iomuxc_count_name).
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "qemu/module.h"
#include "xdj-xz.h"
#include "iomuxc.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzIomuxcState, XZ_IOMUXC)

struct XzIomuxcState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    Iomuxc pads;
    uint32_t supply;    /* the supply's cycles as of the last reset */
};

static uint64_t xz_iomuxc_read(void *opaque, hwaddr offset, unsigned size)
{
    XzIomuxcState *s = opaque;
    uint32_t value;

    iomuxc_read(&s->pads, offset, &value);
    return value;
}

static void xz_iomuxc_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzIomuxcState *s = opaque;

    iomuxc_write(&s->pads, offset, value);
}

static const MemoryRegionOps xz_iomuxc_ops = {
    .read = xz_iomuxc_read,
    .write = xz_iomuxc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static char *xz_iomuxc_dump(Object *obj, Error **errp)
{
    XzIomuxcState *s = XZ_IOMUXC(obj);
    GString *out = g_string_new(NULL);

    for (int i = 0; i < IOMUXC_REGISTERS; i++) {
        g_string_append_printf(out, "%03x %08x %u %s\n", iomuxc_registers[i].offset,
                               s->pads.value[i], s->pads.writes[i], iomuxc_registers[i].name);
    }
    return g_string_free(out, false);
}

static void xz_iomuxc_reset(DeviceState *dev)
{
    XzIomuxcState *s = XZ_IOMUXC(dev);

    iomuxc_reset(&s->pads, xz_supply_cycles() != s->supply);
    s->supply = xz_supply_cycles();
}

static void xz_iomuxc_realize(DeviceState *dev, Error **errp)
{
    XzIomuxcState *s = XZ_IOMUXC(dev);

    iomuxc_init(&s->pads);
    memory_region_init_io(&s->mmio, OBJECT(dev), &xz_iomuxc_ops, s, TYPE_XZ_IOMUXC,
                          IOMUXC_WINDOW);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    for (int i = 0; i < IOMUXC_REGISTERS; i++) {
        g_autofree char *reg = g_strdup_printf("reg-%03x", iomuxc_registers[i].offset);
        g_autofree char *writes = g_strdup_printf("writes-%03x", iomuxc_registers[i].offset);

        object_property_add_uint32_ptr(OBJECT(dev), reg, &s->pads.value[i], OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), writes, &s->pads.writes[i],
                                       OBJ_PROP_FLAG_READ);
    }
    for (int i = 0; i < IOMUXC_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", iomuxc_count_name[i]);

        object_property_add_uint32_ptr(OBJECT(dev), name, &s->pads.count[i], OBJ_PROP_FLAG_READ);
    }
    object_property_add_str(OBJECT(dev), "dump", xz_iomuxc_dump, NULL);
}

static void xz_iomuxc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_iomuxc_realize;
    device_class_set_legacy_reset(dc, xz_iomuxc_reset);
    dc->desc = "i.MX6Q pad controller (IOMUXC)";
}

static const TypeInfo xz_iomuxc_types[] = {
    {
        .name = TYPE_XZ_IOMUXC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzIomuxcState),
        .class_init = xz_iomuxc_class_init,
    },
};

DEFINE_TYPES(xz_iomuxc_types)
