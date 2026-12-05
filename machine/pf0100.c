/*
 * Pioneer DJ XDJ-XZ machine: the PF0100 power-management chip.
 * One device model per file in this directory; xdj-xz.h says how a model is added.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "hw/i2c/i2c.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/resettable.h"
#include "qemu/module.h"
#include "xdj-xz.h"

/* ---- PF0100: enough for Linux's pfuze100 driver to probe and read its rails ---------- */

OBJECT_DECLARE_SIMPLE_TYPE(XzPf0100State, XZ_PF0100)

struct XzPf0100State {
    I2CSlave parent_obj;
    uint8_t regs[0x80];
    uint8_t ptr;
    bool have_ptr;
    qemu_irq int_b;
    bool powered;               /* its registers have been set up since its supply came */
    uint32_t supply_seen;       /* the main supply's cycles as of that */
};

/*
 * The registers keep what was written over the SoC's reset: on the unit a warm restart left
 * the rails as Linux had set them (xz-linux's session, 2026-12-05: the loader ran with the
 * five unused rails off after a warm restart). They go back to their reset values only when
 * the main supply comes back (the power controller's cycle, mcu.c), which is assumed to
 * power the chip down: whether its registers outlive the supply's absence is not known.
 */
static void xz_pf0100_reset_hold(Object *obj, ResetType type)
{
    XzPf0100State *s = XZ_PF0100(obj);

    s->have_ptr = false;
    if (s->powered && s->supply_seen == xz_supply_cycles()) {
        return;
    }
    s->powered = true;
    s->supply_seen = xz_supply_cycles();
    memset(s->regs, 0, sizeof(s->regs));
    s->regs[0x00] = 0x10;   /* DEVICEID: PF0100 */
    s->regs[0x03] = 0x21;   /* SILICONREVID */
    s->regs[0x04] = 0x00;   /* FABID */
}

static void xz_pf0100_reset_exit(Object *obj, ResetType type)
{
    XzPf0100State *s = XZ_PF0100(obj);

    /* No PMIC events are modelled. INT_B must idle high, after the SoC GPIO
     * reset clears its inputs. A floating low causes a stock-kernel IRQ storm.
     */
    qemu_set_irq(s->int_b, 1);
}

static void xz_pf0100_init(Object *obj)
{
    XzPf0100State *s = XZ_PF0100(obj);

    qdev_init_gpio_out_named(DEVICE(obj), &s->int_b, "int-b", 1);
}

static int xz_pf0100_event(I2CSlave *i2c, enum i2c_event event)
{
    XzPf0100State *s = XZ_PF0100(i2c);

    if (event == I2C_START_SEND) {
        s->have_ptr = false;
    }
    return 0;
}

static int xz_pf0100_send(I2CSlave *i2c, uint8_t data)
{
    XzPf0100State *s = XZ_PF0100(i2c);

    if (!s->have_ptr) {
        s->ptr = data & 0x7f;
        s->have_ptr = true;
    } else {
        if (s->ptr >= 0x05) {   /* the identification registers are read-only */
            s->regs[s->ptr] = data;
        }
        s->ptr = (s->ptr + 1) & 0x7f;
    }
    return 0;
}

static uint8_t xz_pf0100_recv(I2CSlave *i2c)
{
    XzPf0100State *s = XZ_PF0100(i2c);
    uint8_t v = s->regs[s->ptr];

    s->ptr = (s->ptr + 1) & 0x7f;
    return v;
}

static void xz_pf0100_class_init(ObjectClass *klass, const void *data)
{
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);

    k->event = xz_pf0100_event;
    k->send = xz_pf0100_send;
    k->recv = xz_pf0100_recv;
    rc->phases.hold = xz_pf0100_reset_hold;
    rc->phases.exit = xz_pf0100_reset_exit;
}


static const TypeInfo xz_pf0100_types[] = {
    {
        .name = TYPE_XZ_PF0100,
        .parent = TYPE_I2C_SLAVE,
        .instance_size = sizeof(XzPf0100State),
        .instance_init = xz_pf0100_init,
        .class_init = xz_pf0100_class_init,
    },
};

DEFINE_TYPES(xz_pf0100_types)
