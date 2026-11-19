/*
 * What is not there: one region under everything else in the SoC's peripheral space, so
 * that an access to an address no model answers is seen. It answers as the bus has until
 * now on this machine (a read is zero, a write is dropped) and counts; with a chardev
 * called "void" it writes one line for each address the first time it is touched:
 *
 *   <read|write> <address> <value written, or 0> pc <the processor's program counter>
 *
 * The program counter is the one QEMU has for the access, which can be the start of the
 * block of code being run and not the instruction itself. This is how a run says which
 * blocks a piece of software wants that the machine lacks: the stock boot ROM, the stock
 * kernel's graphics driver.
 *
 * Counters, as read-only QOM properties: "accesses", and "addresses" (distinct ones, up to
 * the table's size; "overflowed" once the table is full and further addresses go unlisted).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "hw/core/cpu.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "chardev/char-fe.h"
#include "qemu/module.h"
#include "xdj-xz.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzVoidState, XZ_VOID)

/* distinct addresses remembered: a boot touches a few hundred at most */
#define XZ_VOID_ADDRESSES 4096

struct XzVoidState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    CharFrontend chr;
    uint64_t accesses;
    uint32_t addresses;
    uint32_t overflowed;
    /* each entry: the address, with bit 0 set for a write (accesses are word-aligned or
     * are kept apart by the low bits being part of the address otherwise) */
    uint64_t seen[XZ_VOID_ADDRESSES];
};

static void xz_void_touch(XzVoidState *s, hwaddr offset, bool write, uint64_t value)
{
    uint64_t key = ((uint64_t)(XZ_VOID_BASE + offset) << 1) | write;

    s->accesses++;
    for (uint32_t i = 0; i < s->addresses; i++) {
        if (s->seen[i] == key) {
            return;
        }
    }
    if (s->addresses == XZ_VOID_ADDRESSES) {
        s->overflowed = 1;
        return;
    }
    s->seen[s->addresses++] = key;
    if (qemu_chr_fe_backend_connected(&s->chr)) {
        g_autofree char *line = g_strdup_printf("%s 0x%08" PRIx64 " 0x%08" PRIx64 " pc 0x%08" PRIx64 "\n",
                                                write ? "write" : "read", (uint64_t)(XZ_VOID_BASE + offset),
                                                write ? value : 0,
                                                current_cpu ? (uint64_t)current_cpu->cc->get_pc(current_cpu) : 0);

        qemu_chr_fe_write(&s->chr, (const uint8_t *)line, strlen(line));
    }
}

static uint64_t xz_void_read(void *opaque, hwaddr offset, unsigned size)
{
    xz_void_touch(opaque, offset, false, 0);
    return 0;
}

static void xz_void_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    xz_void_touch(opaque, offset, true, value);
}

static const MemoryRegionOps xz_void_ops = {
    .read = xz_void_read,
    .write = xz_void_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
};

static void xz_void_realize(DeviceState *dev, Error **errp)
{
    XzVoidState *s = XZ_VOID(dev);

    memory_region_init_io(&s->mmio, OBJECT(dev), &xz_void_ops, s, TYPE_XZ_VOID, XZ_VOID_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    object_property_add_uint64_ptr(OBJECT(dev), "accesses", &s->accesses, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(OBJECT(dev), "addresses", &s->addresses, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(OBJECT(dev), "overflowed", &s->overflowed, OBJ_PROP_FLAG_READ);
}

static const Property xz_void_properties[] = {
    DEFINE_PROP_CHR("chardev", XzVoidState, chr),
};

static void xz_void_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_void_realize;
    device_class_set_props(dc, xz_void_properties);
    dc->desc = "addresses of the SoC that no model answers";
}

static const TypeInfo xz_void_types[] = {
    {
        .name = TYPE_XZ_VOID,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzVoidState),
        .class_init = xz_void_class_init,
    },
};

DEFINE_TYPES(xz_void_types)
