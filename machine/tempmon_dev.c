/*
 * The i.MX6's temperature sensor as a QEMU device: the sensor of tempmon.c behind its two
 * registers, which the board lays over the words QEMU's clock model keeps at the same
 * addresses (stored words there: a measurement never finishes).
 *
 * Property "die-count" is what the sensor reports for the die's temperature; it can be set
 * while the machine runs, so a check can warm the die. Every counter the sensor keeps is a
 * read-only QOM property, "count-<name>" (tempmon_count_name).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "qemu/module.h"
#include "xdj-xz.h"
#include "tempmon.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzTempmonState, XZ_TEMPMON)

struct XzTempmonState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    Tempmon sensor;
};

/*
 * The die at 45 C: the count the reference manual's formula gives for that with the
 * machine's calibration word (ocotp_dev.c). The three clients report 43 to 47.5 C for it:
 * docs/components/emulator/reference/fuses-and-power-domains.md, section 4.3.
 */
#define XZ_TEMPMON_DIE_COUNT 1464

static uint64_t xz_tempmon_read(void *opaque, hwaddr offset, unsigned size)
{
    XzTempmonState *s = opaque;

    return tempmon_read(&s->sensor, offset);
}

static void xz_tempmon_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzTempmonState *s = opaque;

    tempmon_write(&s->sensor, offset, value);
}

static const MemoryRegionOps xz_tempmon_ops = {
    .read = xz_tempmon_read,
    .write = xz_tempmon_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void xz_tempmon_reset(DeviceState *dev)
{
    tempmon_reset(&XZ_TEMPMON(dev)->sensor);
}

static void xz_tempmon_realize(DeviceState *dev, Error **errp)
{
    XzTempmonState *s = XZ_TEMPMON(dev);

    s->sensor.die_count = XZ_TEMPMON_DIE_COUNT;
    tempmon_reset(&s->sensor);
    memory_region_init_io(&s->mmio, OBJECT(dev), &xz_tempmon_ops, s, TYPE_XZ_TEMPMON, TEMPMON_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    object_property_add_uint16_ptr(OBJECT(dev), "die-count", &s->sensor.die_count,
                                   OBJ_PROP_FLAG_READWRITE);
    for (int i = 0; i < TEMPMON_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", tempmon_count_name[i]);

        object_property_add_uint32_ptr(OBJECT(dev), name, &s->sensor.count[i], OBJ_PROP_FLAG_READ);
    }
}

static void xz_tempmon_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_tempmon_realize;
    device_class_set_legacy_reset(dc, xz_tempmon_reset);
    dc->desc = "i.MX6 temperature sensor (TEMPMON)";
}

static const TypeInfo xz_tempmon_types[] = {
    {
        .name = TYPE_XZ_TEMPMON,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzTempmonState),
        .class_init = xz_tempmon_class_init,
    },
};

DEFINE_TYPES(xz_tempmon_types)
