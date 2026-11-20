/*
 * An i.MX pulse-width modulator as a QEMU device: the registers of pwm.c behind the
 * modulator's window. The board has the first of the SoC's four, PWM1, whose output is the
 * panel's backlight.
 *
 * QOM properties, read-only: "enabled", "duty-permille" (how much of each period the
 * output is high, in thousandths: the backlight's level; 0 when off), "period", "sample",
 * "count-<name>" (pwm_count_name).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "hw/sysbus.h"
#include "qemu/module.h"
#include "xdj-xz.h"
#include "pwm.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzPwmState, XZ_PWM)

struct XzPwmState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    Pwm pwm;
};

static uint64_t xz_pwm_read(void *opaque, hwaddr offset, unsigned size)
{
    XzPwmState *s = opaque;

    return pwm_read(&s->pwm, offset);
}

static void xz_pwm_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzPwmState *s = opaque;

    pwm_write(&s->pwm, offset, value);
}

static const MemoryRegionOps xz_pwm_ops = {
    .read = xz_pwm_read,
    .write = xz_pwm_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void xz_pwm_reset(DeviceState *dev)
{
    pwm_reset(&XZ_PWM(dev)->pwm);
}

static void xz_pwm_get_enabled(Object *obj, Visitor *v, const char *name, void *opaque,
                               Error **errp)
{
    bool enabled = pwm_enabled(&XZ_PWM(obj)->pwm);

    visit_type_bool(v, name, &enabled, errp);
}

static void xz_pwm_get_duty(Object *obj, Visitor *v, const char *name, void *opaque,
                            Error **errp)
{
    uint32_t duty = pwm_duty_permille(&XZ_PWM(obj)->pwm);

    visit_type_uint32(v, name, &duty, errp);
}

static void xz_pwm_realize(DeviceState *dev, Error **errp)
{
    XzPwmState *s = XZ_PWM(dev);
    Object *obj = OBJECT(dev);

    pwm_reset(&s->pwm);
    memory_region_init_io(&s->mmio, obj, &xz_pwm_ops, s, TYPE_XZ_PWM, PWM_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    object_property_add(obj, "enabled", "bool", xz_pwm_get_enabled, NULL, NULL, NULL);
    object_property_add(obj, "duty-permille", "uint32", xz_pwm_get_duty, NULL, NULL, NULL);
    object_property_add_uint32_ptr(obj, "period", &s->pwm.period, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(obj, "sample", &s->pwm.sample, OBJ_PROP_FLAG_READ);
    for (int i = 0; i < PWM_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", pwm_count_name[i]);

        object_property_add_uint32_ptr(obj, name, &s->pwm.count[i], OBJ_PROP_FLAG_READ);
    }
}

static void xz_pwm_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_pwm_realize;
    device_class_set_legacy_reset(dc, xz_pwm_reset);
    dc->desc = "i.MX pulse-width modulator, its registers";
}

static const TypeInfo xz_pwm_types[] = {
    {
        .name = TYPE_XZ_PWM,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzPwmState),
        .class_init = xz_pwm_class_init,
    },
};

DEFINE_TYPES(xz_pwm_types)
