/*
 * The board's pull-up resistors on lines that nothing on the machine drives: each of the
 * device's output lines is high from the end of every reset, after the SoC's GPIO reset
 * has cleared its inputs. A line a model drives has no place here.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/resettable.h"
#include "hw/sysbus.h"
#include "qemu/module.h"
#include "xdj-xz.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzPullupState, XZ_PULLUP)

struct XzPullupState {
    SysBusDevice parent_obj;
    qemu_irq line[XZ_PULLUP_LINES];
};

static void xz_pullup_reset_exit(Object *obj, ResetType type)
{
    XzPullupState *s = XZ_PULLUP(obj);

    for (int i = 0; i < XZ_PULLUP_LINES; i++) {
        qemu_set_irq(s->line[i], 1);
    }
}

static void xz_pullup_init(Object *obj)
{
    XzPullupState *s = XZ_PULLUP(obj);

    qdev_init_gpio_out_named(DEVICE(obj), s->line, "line", XZ_PULLUP_LINES);
}

static void xz_pullup_class_init(ObjectClass *klass, const void *data)
{
    RESETTABLE_CLASS(klass)->phases.exit = xz_pullup_reset_exit;
    DEVICE_CLASS(klass)->desc = "the board's pull-up resistors on undriven lines";
}

static const TypeInfo xz_pullup_types[] = {
    {
        .name = TYPE_XZ_PULLUP,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzPullupState),
        .instance_init = xz_pullup_init,
        .class_init = xz_pullup_class_init,
    },
};

DEFINE_TYPES(xz_pullup_types)
