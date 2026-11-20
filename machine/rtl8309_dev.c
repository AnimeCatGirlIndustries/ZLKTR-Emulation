/*
 * The deck's Ethernet switch as a QEMU device: the registers of rtl8309.c as the peer of
 * the Ethernet controller's management port, in place of the PHY QEMU's controller has
 * built in (patches/0003: every management frame goes to the peer).
 *
 * Input line "reset-n": the switch's reset, GPIO4_IO31 on the board, low to reset. It is
 * high until the SoC drives it: the pin is an input after a reset and its pad pulls up
 * (assumed: no board pull-down is known), and both loaders find the switch answering
 * before they have touched the line's level.
 *
 * A reset of the machine resets the switch's registers. Whether a warm reset of the SoC
 * does on the board is not known (docs/spec/parity.md); this way a loader's writes are
 * what configure the switch at every start.
 *
 * The model forwards no frames and the controller's link does not depend on it: the
 * registers are what a loader's switch set-up is checked against.
 *
 * QOM properties: "link-0" to "link-7", each port's cable, read and set while the machine
 * runs (none connected at start); read-only "ext0-mode" and "ext0-ability" (the two
 * registers the loaders write), "select", "released", and "count-<name>"
 * (rtl8309_count_name).
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "hw/sysbus.h"
#include "hw/qdev-properties.h"
#include "hw/net/imx_fec.h"
#include "qemu/module.h"
#include "xdj-xz.h"
#include "rtl8309.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzRtl8309State, XZ_RTL8309)

struct XzRtl8309State {
    SysBusDevice parent_obj;
    IMXFECState *fec;
    Rtl8309 hub;
};

static uint16_t xz_rtl8309_mdio_read(void *opaque, unsigned address, unsigned reg)
{
    XzRtl8309State *s = opaque;

    return rtl8309_read(&s->hub, address, reg);
}

static void xz_rtl8309_mdio_write(void *opaque, unsigned address, unsigned reg, uint16_t value)
{
    XzRtl8309State *s = opaque;

    rtl8309_write(&s->hub, address, reg, value);
}

static void xz_rtl8309_reset_line(void *opaque, int n, int level)
{
    XzRtl8309State *s = opaque;

    rtl8309_set_reset_line(&s->hub, level);
}

/* a flag of the switch, read: a port's cable, or the reset line */
static void xz_rtl8309_get_flag(Object *obj, Visitor *v, const char *name, void *opaque,
                                Error **errp)
{
    bool *flag = opaque;

    visit_type_bool(v, name, flag, errp);
}

static void xz_rtl8309_set_link(Object *obj, Visitor *v, const char *name, void *opaque,
                                Error **errp)
{
    bool *link = opaque;
    bool value;

    if (visit_type_bool(v, name, &value, errp)) {
        *link = value;
    }
}

static void xz_rtl8309_reset(DeviceState *dev)
{
    XzRtl8309State *s = XZ_RTL8309(dev);

    rtl8309_reset(&s->hub);
}

static void xz_rtl8309_realize(DeviceState *dev, Error **errp)
{
    XzRtl8309State *s = XZ_RTL8309(dev);
    Object *obj = OBJECT(dev);

    if (!s->fec) {
        error_setg(errp, "%s: property \"fec\" is not set", TYPE_XZ_RTL8309);
        return;
    }
    rtl8309_power_on(&s->hub);
    s->fec->mdio_read = xz_rtl8309_mdio_read;
    s->fec->mdio_write = xz_rtl8309_mdio_write;
    s->fec->mdio_opaque = s;
    qdev_init_gpio_in_named(dev, xz_rtl8309_reset_line, "reset-n", 1);
    for (int i = 0; i < RTL8309_PORTS; i++) {
        g_autofree char *name = g_strdup_printf("link-%d", i);

        object_property_add(obj, name, "bool", xz_rtl8309_get_flag, xz_rtl8309_set_link, NULL,
                            &s->hub.link[i]);
    }
    object_property_add_uint16_ptr(obj, "ext0-mode",
        &s->hub.mac[RTL8309_EXT0_MODE_PAGE][RTL8309_EXT0_MODE_ADDRESS][RTL8309_EXT0_REGISTER],
        OBJ_PROP_FLAG_READ);
    object_property_add_uint16_ptr(obj, "ext0-ability",
        &s->hub.mac[RTL8309_EXT0_ABILITY_PAGE][RTL8309_EXT0_ABILITY_ADDRESS][RTL8309_EXT0_REGISTER],
        OBJ_PROP_FLAG_READ);
    object_property_add_uint16_ptr(obj, "select", &s->hub.select, OBJ_PROP_FLAG_READ);
    object_property_add(obj, "released", "bool", xz_rtl8309_get_flag, NULL, NULL,
                        &s->hub.released);
    for (int i = 0; i < RTL8309_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", rtl8309_count_name[i]);

        object_property_add_uint32_ptr(obj, name, &s->hub.count[i], OBJ_PROP_FLAG_READ);
    }
}

static const Property xz_rtl8309_properties[] = {
    DEFINE_PROP_LINK("fec", XzRtl8309State, fec, TYPE_IMX_FEC, IMXFECState *),
};

static void xz_rtl8309_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_rtl8309_realize;
    device_class_set_legacy_reset(dc, xz_rtl8309_reset);
    device_class_set_props(dc, xz_rtl8309_properties);
    dc->desc = "Realtek RTL8309M Ethernet switch, management side";
}

static const TypeInfo xz_rtl8309_types[] = {
    {
        .name = TYPE_XZ_RTL8309,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzRtl8309State),
        .class_init = xz_rtl8309_class_init,
    },
};

DEFINE_TYPES(xz_rtl8309_types)
