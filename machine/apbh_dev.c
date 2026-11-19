/*
 * The i.MX6's APBH bridge DMA engine as a QEMU device: the engine of apbh.c behind a
 * register window and an interrupt line, with guest memory as its memory.
 *
 * Every counter the engine keeps is a read-only QOM property of the device, named
 * "count-<name>" (apbh_count_name).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "qemu/module.h"
#include "system/address-spaces.h"
#include "xdj-xz.h"
#include "apbh.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzApbhState, XZ_APBH)

struct XzApbhState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    qemu_irq irq;
    Apbh engine;
};

static bool xz_apbh_mem_read(void *opaque, uint32_t address, void *buffer, uint32_t length)
{
    return address_space_read(&address_space_memory, address, MEMTXATTRS_UNSPECIFIED, buffer,
                              length) == MEMTX_OK;
}

static bool xz_apbh_mem_write(void *opaque, uint32_t address, const void *buffer,
                              uint32_t length)
{
    return address_space_write(&address_space_memory, address, MEMTXATTRS_UNSPECIFIED, buffer,
                               length) == MEMTX_OK;
}

const ApbhMemory xz_guest_memory = {
    .read = xz_apbh_mem_read,
    .write = xz_apbh_mem_write,
};

static uint64_t xz_apbh_read(void *opaque, hwaddr offset, unsigned size)
{
    XzApbhState *s = opaque;

    return apbh_read(&s->engine, offset);
}

static void xz_apbh_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzApbhState *s = opaque;

    apbh_write(&s->engine, offset, value);
    qemu_set_irq(s->irq, apbh_irq(&s->engine));
}

void xz_apbh_attach(DeviceState *apbh, unsigned channel, const struct ApbhDevice *device,
                    void *opaque)
{
    apbh_attach(&XZ_APBH(apbh)->engine, channel, device, opaque);
}

void xz_apbh_poke(DeviceState *apbh, unsigned channel)
{
    XzApbhState *s = XZ_APBH(apbh);

    apbh_poke(&s->engine, channel);
    qemu_set_irq(s->irq, apbh_irq(&s->engine));
}

static const MemoryRegionOps xz_apbh_ops = {
    .read = xz_apbh_read,
    .write = xz_apbh_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void xz_apbh_reset(DeviceState *dev)
{
    XzApbhState *s = XZ_APBH(dev);

    apbh_reset(&s->engine);
    qemu_set_irq(s->irq, 0);
}

static void xz_apbh_realize(DeviceState *dev, Error **errp)
{
    XzApbhState *s = XZ_APBH(dev);

    apbh_init(&s->engine, &xz_guest_memory, s);
    memory_region_init_io(&s->mmio, OBJECT(dev), &xz_apbh_ops, s, TYPE_XZ_APBH, APBH_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->irq);
    for (int i = 0; i < APBH_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", apbh_count_name[i]);

        object_property_add_uint32_ptr(OBJECT(dev), name, &s->engine.count[i],
                                       OBJ_PROP_FLAG_READ);
    }
}

static void xz_apbh_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_apbh_realize;
    device_class_set_legacy_reset(dc, xz_apbh_reset);
    dc->desc = "i.MX6 APBH bridge DMA engine";
}

static const TypeInfo xz_apbh_types[] = {
    {
        .name = TYPE_XZ_APBH,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzApbhState),
        .class_init = xz_apbh_class_init,
    },
};

DEFINE_TYPES(xz_apbh_types)
