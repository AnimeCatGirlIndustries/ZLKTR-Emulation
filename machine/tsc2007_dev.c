/*
 * The deck's touch controller as a QEMU device: the chip and panel of tsc2007.c as an I2C
 * slave, with the pen line as an output.
 *
 * QOM properties: "touch", read and set while the machine runs: "X Y OHMS" presses or moves
 * (the controller's raw values, 0 to 4095 each, and the touch's resistance: lower is a
 * harder press), "up" releases; one step, so a move is never half made. Read-only:
 * "count-<name>" (tsc2007_count_name).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/i2c/i2c.h"
#include "hw/irq.h"
#include "hw/resettable.h"
#include "qemu/module.h"
#include "xdj-xz.h"
#include "tsc2007.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzTsc2007State, XZ_TSC2007)

struct XzTsc2007State {
    I2CSlave parent_obj;
    Tsc2007 chip;
    qemu_irq penirq;
};

static void xz_tsc2007_line(XzTsc2007State *s)
{
    qemu_set_irq(s->penirq, tsc2007_pen_line(&s->chip));
}

static int xz_tsc2007_event(I2CSlave *i2c, enum i2c_event event)
{
    XzTsc2007State *s = XZ_TSC2007(i2c);

    if (event == I2C_START_RECV) {
        tsc2007_read_begins(&s->chip);
    }
    return 0;
}

static int xz_tsc2007_send(I2CSlave *i2c, uint8_t data)
{
    XzTsc2007State *s = XZ_TSC2007(i2c);

    tsc2007_write(&s->chip, data);
    xz_tsc2007_line(s);
    return 0;
}

static uint8_t xz_tsc2007_recv(I2CSlave *i2c)
{
    return tsc2007_read(&XZ_TSC2007(i2c)->chip);
}

static char *xz_tsc2007_get_touch(Object *obj, Error **errp)
{
    XzTsc2007State *s = XZ_TSC2007(obj);

    if (!s->chip.touched) {
        return g_strdup("up");
    }
    return g_strdup_printf("%u %u %u", s->chip.x, s->chip.y, s->chip.ohms);
}

static void xz_tsc2007_set_touch(Object *obj, const char *value, Error **errp)
{
    XzTsc2007State *s = XZ_TSC2007(obj);
    unsigned x, y, ohms;
    char rest;

    if (!strcmp(value, "up")) {
        tsc2007_release(&s->chip);
    } else if (sscanf(value, "%u %u %u %c", &x, &y, &ohms, &rest) == 3 && x <= TSC2007_MAX && y <= TSC2007_MAX) {
        tsc2007_touch(&s->chip, x, y, ohms);
    } else {
        error_setg(errp, "touch: \"X Y OHMS\" with X and Y from 0 to %d, or \"up\"", TSC2007_MAX);
        return;
    }
    xz_tsc2007_line(s);
}

static void xz_tsc2007_reset_hold(Object *obj, ResetType type)
{
    tsc2007_reset(&XZ_TSC2007(obj)->chip);
}

/* The line is driven after the SoC's GPIO reset has cleared its inputs. */
static void xz_tsc2007_reset_exit(Object *obj, ResetType type)
{
    xz_tsc2007_line(XZ_TSC2007(obj));
}

static void xz_tsc2007_init(Object *obj)
{
    XzTsc2007State *s = XZ_TSC2007(obj);

    qdev_init_gpio_out_named(DEVICE(obj), &s->penirq, "penirq", 1);
    object_property_add_str(obj, "touch", xz_tsc2007_get_touch, xz_tsc2007_set_touch);
    for (int i = 0; i < TSC2007_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", tsc2007_count_name[i]);

        object_property_add_uint32_ptr(obj, name, &s->chip.count[i], OBJ_PROP_FLAG_READ);
    }
}

static void xz_tsc2007_class_init(ObjectClass *klass, const void *data)
{
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);

    k->event = xz_tsc2007_event;
    k->send = xz_tsc2007_send;
    k->recv = xz_tsc2007_recv;
    rc->phases.hold = xz_tsc2007_reset_hold;
    rc->phases.exit = xz_tsc2007_reset_exit;
    DEVICE_CLASS(klass)->desc = "TSC2007 touch controller with its resistive panel";
}

static const TypeInfo xz_tsc2007_types[] = {
    {
        .name = TYPE_XZ_TSC2007,
        .parent = TYPE_I2C_SLAVE,
        .instance_size = sizeof(XzTsc2007State),
        .instance_init = xz_tsc2007_init,
        .class_init = xz_tsc2007_class_init,
    },
};

DEFINE_TYPES(xz_tsc2007_types)
