/*
 * The deck's USB-A hub, a TI TUSB4020BI, as two QEMU devices: the hub on the SoC's host port
 * (a USB device of ours: QEMU's own hub is USB 1.1 with NEC's identity), and its SMBus side at
 * 0x44 on I2C1 (tusb4020.c), which holds the hub off its upstream port from reset until the
 * host clears cfgActive, as the data sheet says, and puts it back off on its SMBus reset.
 *
 * The hub gives the unit's own descriptors, read off it under our kernel
 * (docs/reference/usb-hub.md): 0451:8027, bcdUSB 2.10, a hub with multiple transaction
 * translators and the single-TT alternate, its interrupt endpoint 0x81 of one byte at
 * bInterval 0x0c, two ports, high speed. Its serial string is the unit's own value on a deck;
 * here it is a made-up one of the same form, 12 hexadecimal digits. Devices behind it take the
 * speed they offer: a stick at high speed as on the deck.
 *
 * Assumed, not read off the unit (its hub class descriptor was not readable there): the port
 * power switching and over-current reporting per port that the data sheet gives for
 * FULLPWRMGMTz low, the ports removable, a power-on-to-good time of 100 ms. No over-current is
 * ever raised. The ID registers a host writes do not change the descriptors here: our kernel
 * writes none.
 *
 * QOM: the hub is /machine/usb-hub, its ports usb-bus.1's "1.1" and "1.2"; the SMBus side is
 * /machine/tusb4020, properties "released" (read) and "count-<name>" (tusb4020_count_name); its
 * input "reset-n", the reset pin.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qemu/timer.h"
#include "qemu/module.h"
#include "qemu/error-report.h"
#include "hw/usb.h"
#include "hw/usb/desc.h"
#include "hw/i2c/i2c.h"
#include "hw/qdev-properties.h"
#include "hw/resettable.h"
#include "migration/vmstate.h"
#include "xdj-xz.h"
#include "tusb4020.h"

/* ---- the hub ---- */

OBJECT_DECLARE_SIMPLE_TYPE(XzHubState, XZ_HUB)

enum { XZ_HUB_PORTS = 2 };

typedef struct XzHubPort {
    USBPort port;
    uint16_t status;
    uint16_t change;
} XzHubPort;

struct XzHubState {
    USBDevice dev;              /* first: QEMU's casts take the state for its parent's */
    USBEndpoint *intr;
    QEMUTimer *timer;
    XzHubPort ports[XZ_HUB_PORTS];
};

#define HUB_GET_STATUS          (0xa000 | USB_REQ_GET_STATUS)
#define HUB_GET_DESCRIPTOR      (0xa000 | USB_REQ_GET_DESCRIPTOR)
#define HUB_SET_FEATURE         (0x2000 | USB_REQ_SET_FEATURE)
#define HUB_CLEAR_FEATURE       (0x2000 | USB_REQ_CLEAR_FEATURE)
#define PORT_GET_STATUS         (0xa300 | USB_REQ_GET_STATUS)
#define PORT_SET_FEATURE        (0x2300 | USB_REQ_SET_FEATURE)
#define PORT_CLEAR_FEATURE      (0x2300 | USB_REQ_CLEAR_FEATURE)

/* USB 2.0, 11.24.2.7: port status bits, and the features that name them */
#define ST_CONNECTION   0x0001
#define ST_ENABLE       0x0002
#define ST_SUSPEND      0x0004
#define ST_OVERCURRENT  0x0008
#define ST_RESET        0x0010
#define ST_POWER        0x0100
#define ST_LOW_SPEED    0x0200
#define ST_HIGH_SPEED   0x0400

enum {
    HF_CONNECTION = 0, HF_ENABLE = 1, HF_SUSPEND = 2, HF_OVERCURRENT = 3, HF_RESET = 4,
    HF_POWER = 8, HF_LOWSPEED = 9, HF_C_CONNECTION = 16, HF_C_ENABLE = 17, HF_C_SUSPEND = 18,
    HF_C_OVERCURRENT = 19, HF_C_RESET = 20, HF_TEST = 21, HF_INDICATOR = 22,
};

/* the serial string: the unit's own value is its identifier; this one is made up */
static const USBDescStrings xz_hub_strings = {
    [1] = "0123456789AB",
};

#define XZ_HUB_INTERFACE(alternate, protocol) {         \
        .bInterfaceNumber = 0,                          \
        .bAlternateSetting = alternate,                 \
        .bNumEndpoints = 1,                             \
        .bInterfaceClass = USB_CLASS_HUB,               \
        .bInterfaceProtocol = protocol,                 \
        .eps = (USBDescEndpoint[]) {                    \
            {                                           \
                .bEndpointAddress = USB_DIR_IN | 0x01,  \
                .bmAttributes = USB_ENDPOINT_XFER_INT,  \
                .wMaxPacketSize = 1,                    \
                .bInterval = 0x0c,                      \
            },                                          \
        },                                              \
    }

/* the unit's: one interface in two alternate settings, single TT and multiple TTs */
static const USBDescIface xz_hub_interfaces[] = {
    XZ_HUB_INTERFACE(0, 1),
    XZ_HUB_INTERFACE(1, 2),
};

static const USBDescDevice xz_hub_device = {
    .bcdUSB = 0x0210,
    .bDeviceClass = USB_CLASS_HUB,
    .bDeviceProtocol = 2,
    .bMaxPacketSize0 = 64,
    .bNumConfigurations = 1,
    .confs = (USBDescConfig[]) {
        {
            .bNumInterfaces = 1,
            .bConfigurationValue = 1,
            .bmAttributes = USB_CFG_ATT_ONE | USB_CFG_ATT_SELFPOWER | USB_CFG_ATT_WAKEUP,
            .bMaxPower = 0,
            .nif = ARRAY_SIZE(xz_hub_interfaces),
            .ifs = xz_hub_interfaces,
        },
    },
};

static const USBDesc xz_hub_desc = {
    .id = {
        .idVendor = 0x0451,
        .idProduct = 0x8027,
        .bcdDevice = 0x0110,
        .iSerialNumber = 1,
    },
    .high = &xz_hub_device,
    .str = xz_hub_strings,
};

/* USB 2.0, 11.23.2.1. Assumed (not readable on the unit): per-port power switching and
 * over-current reporting (wHubCharacteristics 0x0009, TT think time 8 FS bit times), 100 ms
 * from power on to good, the ports removable, every port's power controlled */
static const uint8_t xz_hub_class_descriptor[] = {
    0x09, 0x29, XZ_HUB_PORTS, 0x09, 0x00, 0x32, 0x00, 0x00, 0xff,
};

static bool xz_hub_change(XzHubPort *port, uint16_t bits)
{
    if (bits & 0x1f) {
        port->change |= bits & 0x1f;
        return true;
    }
    return false;
}

static bool xz_hub_set(XzHubPort *port, uint16_t bits)
{
    if ((port->status & bits) == bits) {
        return false;
    }
    port->status |= bits;
    return xz_hub_change(port, bits);
}

static bool xz_hub_clear(XzHubPort *port, uint16_t bits)
{
    if (!(port->status & bits)) {
        return false;
    }
    port->status &= ~bits;
    return xz_hub_change(port, bits);
}

/* What a powered port shows of the device on it: connected, and at what speed. */
static bool xz_hub_update(XzHubPort *port)
{
    USBDevice *dev = port->port.dev;
    bool notify = false;

    if (!(port->status & ST_POWER)) {
        return false;
    }
    if (dev && dev->attached) {
        notify = xz_hub_set(port, ST_CONNECTION);
        port->status &= ~(ST_LOW_SPEED | ST_HIGH_SPEED);
        if (dev->speed == USB_SPEED_LOW) {
            port->status |= ST_LOW_SPEED;
        } else if (dev->speed == USB_SPEED_HIGH) {
            port->status |= ST_HIGH_SPEED;
        }
    }
    return notify;
}

static void xz_hub_timer(void *opaque)
{
    XzHubState *s = opaque;
    bool notify = false;

    for (int i = 0; i < XZ_HUB_PORTS; i++) {
        notify |= xz_hub_update(&s->ports[i]);
    }
    if (notify) {
        usb_wakeup(s->intr, 0);
    }
}

static void xz_hub_attach(USBPort *port1)
{
    XzHubState *s = port1->opaque;

    xz_hub_update(&s->ports[port1->index]);
    usb_wakeup(s->intr, 0);
}

static void xz_hub_detach(USBPort *port1)
{
    XzHubState *s = port1->opaque;
    XzHubPort *port = &s->ports[port1->index];

    if (s->dev.attached) {
        s->dev.port->ops->child_detach(s->dev.port, port1->dev);
    }
    xz_hub_clear(port, ST_CONNECTION | ST_ENABLE | ST_SUSPEND);
    port->status &= ~(ST_LOW_SPEED | ST_HIGH_SPEED);
    usb_wakeup(s->intr, 0);
}

static void xz_hub_child_detach(USBPort *port1, USBDevice *child)
{
    XzHubState *s = port1->opaque;

    if (s->dev.attached) {
        s->dev.port->ops->child_detach(s->dev.port, child);
    }
}

static void xz_hub_wakeup(USBPort *port1)
{
    XzHubState *s = port1->opaque;

    if (xz_hub_clear(&s->ports[port1->index], ST_SUSPEND)) {
        usb_wakeup(s->intr, 0);
    }
}

/* Packets to a device behind the hub complete through the port the hub is on. */
static void xz_hub_complete(USBPort *port, USBPacket *packet)
{
    XzHubState *s = port->opaque;

    s->dev.port->ops->complete(s->dev.port, packet);
}

static USBDevice *xz_hub_find_device(USBDevice *dev, uint8_t addr)
{
    XzHubState *s = XZ_HUB(dev);

    for (int i = 0; i < XZ_HUB_PORTS; i++) {
        USBDevice *found;

        if (!(s->ports[i].status & ST_ENABLE)) {
            continue;
        }
        found = usb_find_device(&s->ports[i].port, addr);
        if (found) {
            return found;
        }
    }
    return NULL;
}

/* A reset of the hub (its upstream port's): the ports unpowered, as the host then powers
 * them one by one. */
static void xz_hub_handle_reset(USBDevice *dev)
{
    XzHubState *s = XZ_HUB(dev);

    for (int i = 0; i < XZ_HUB_PORTS; i++) {
        s->ports[i].status = 0;
        s->ports[i].change = 0;
    }
}

static void xz_hub_handle_control(USBDevice *dev, USBPacket *p, int request, int value,
                                  int index, int length, uint8_t *data)
{
    XzHubState *s = XZ_HUB(dev);
    XzHubPort *port = NULL;

    if (usb_desc_handle_control(dev, p, request, value, index, length, data) >= 0) {
        return;
    }
    if (request == PORT_GET_STATUS || request == PORT_SET_FEATURE || request == PORT_CLEAR_FEATURE) {
        if (index < 1 || index > XZ_HUB_PORTS) {
            goto stall;
        }
        port = &s->ports[index - 1];
    }
    switch (request) {
    case EndpointOutRequest | USB_REQ_CLEAR_FEATURE:
        if (value == 0 && index != 0x81) {
            goto stall;
        }
        break;
    case HUB_GET_STATUS:
        memset(data, 0, 4);
        p->actual_length = 4;
        break;
    case HUB_SET_FEATURE:
    case HUB_CLEAR_FEATURE:
        if (value != 0 && value != 1) {
            goto stall;
        }
        break;
    case HUB_GET_DESCRIPTOR:
        if ((value >> 8) != 0x29) {
            goto stall;
        }
        p->actual_length = MIN(length, (int)sizeof(xz_hub_class_descriptor));
        memcpy(data, xz_hub_class_descriptor, p->actual_length);
        break;
    case PORT_GET_STATUS:
        data[0] = port->status;
        data[1] = port->status >> 8;
        data[2] = port->change;
        data[3] = port->change >> 8;
        p->actual_length = 4;
        break;
    case PORT_SET_FEATURE:
        switch (value) {
        case HF_SUSPEND:
            port->status |= ST_SUSPEND;
            break;
        case HF_RESET:
            xz_hub_set(port, ST_RESET);
            xz_hub_clear(port, ST_RESET);
            if (port->port.dev && port->port.dev->attached) {
                usb_device_reset(port->port.dev);
                xz_hub_set(port, ST_ENABLE);
            }
            usb_wakeup(s->intr, 0);
            break;
        case HF_POWER:
            /* the connection shows once the power is good */
            port->status |= ST_POWER;
            timer_mod(s->timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 5 * SCALE_MS);
            break;
        case HF_TEST:
        case HF_INDICATOR:
            break;
        default:
            goto stall;
        }
        break;
    case PORT_CLEAR_FEATURE:
        switch (value) {
        case HF_ENABLE:
            port->status &= ~ST_ENABLE;
            break;
        case HF_SUSPEND:
            xz_hub_clear(port, ST_SUSPEND);
            break;
        case HF_POWER:
            port->status &= ~(ST_POWER | ST_CONNECTION | ST_ENABLE | ST_SUSPEND |
                              ST_LOW_SPEED | ST_HIGH_SPEED);
            port->change = 0;
            break;
        case HF_C_CONNECTION:
        case HF_C_ENABLE:
        case HF_C_SUSPEND:
        case HF_C_OVERCURRENT:
        case HF_C_RESET:
            port->change &= ~(1 << (value - HF_C_CONNECTION));
            break;
        case HF_INDICATOR:
            break;
        default:
            goto stall;
        }
        break;
    default:
    stall:
        p->status = USB_RET_STALL;
        break;
    }
}

/* The status change endpoint: a bit for each port with a change (bit 0, the hub's, never). */
static void xz_hub_handle_data(USBDevice *dev, USBPacket *p)
{
    XzHubState *s = XZ_HUB(dev);
    uint8_t bits = 0;

    if (p->pid != USB_TOKEN_IN || p->ep->nr != 1) {
        p->status = USB_RET_STALL;
        return;
    }
    for (int i = 0; i < XZ_HUB_PORTS; i++) {
        if (s->ports[i].change) {
            bits |= 1 << (i + 1);
        }
    }
    if (!bits) {
        p->status = USB_RET_NAK;
        return;
    }
    usb_packet_copy(p, &bits, 1);
}

static USBPortOps xz_hub_port_ops = {
    .attach = xz_hub_attach,
    .detach = xz_hub_detach,
    .child_detach = xz_hub_child_detach,
    .wakeup = xz_hub_wakeup,
    .complete = xz_hub_complete,
};

static void xz_hub_realize(USBDevice *dev, Error **errp)
{
    XzHubState *s = XZ_HUB(dev);

    usb_desc_init(dev);
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_hub_timer, s);
    s->intr = usb_ep_get(dev, USB_TOKEN_IN, 1);
    for (int i = 0; i < XZ_HUB_PORTS; i++) {
        usb_register_port(usb_bus_from_device(dev), &s->ports[i].port, s, i, &xz_hub_port_ops,
                          USB_SPEED_MASK_LOW | USB_SPEED_MASK_FULL | USB_SPEED_MASK_HIGH);
        usb_port_location(&s->ports[i].port, dev->port, i + 1);
    }
    xz_hub_handle_reset(dev);
}

static void xz_hub_unrealize(USBDevice *dev)
{
    XzHubState *s = XZ_HUB(dev);

    for (int i = 0; i < XZ_HUB_PORTS; i++) {
        usb_unregister_port(usb_bus_from_device(dev), &s->ports[i].port);
    }
    timer_free(s->timer);
}

static const VMStateDescription xz_hub_vmstate = {
    .name = TYPE_XZ_HUB,
    .unmigratable = 1,
};

static void xz_hub_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);

    uc->realize = xz_hub_realize;
    uc->unrealize = xz_hub_unrealize;
    uc->product_desc = "TUSB4020BI USB 2.0 hub";
    uc->usb_desc = &xz_hub_desc;
    uc->find_device = xz_hub_find_device;
    uc->handle_reset = xz_hub_handle_reset;
    uc->handle_control = xz_hub_handle_control;
    uc->handle_data = xz_hub_handle_data;
    /* the descriptors for the speed the port gives: high on the SoC's port (without it the
     * device keeps the full-speed default, which the hub does not have) */
    uc->handle_attach = usb_desc_attach;
    dc->vmsd = &xz_hub_vmstate;
    dc->desc = "the deck's USB-A hub, a TUSB4020BI, its USB side";
    set_bit(DEVICE_CATEGORY_BRIDGE, dc->categories);
}

/* ---- its SMBus side ---- */

OBJECT_DECLARE_SIMPLE_TYPE(XzTusb4020State, XZ_TUSB4020)

struct XzTusb4020State {
    I2CSlave parent_obj;        /* first, as above */
    Tusb4020 chip;
    USBDevice *hub;
    bool held;                  /* its reset pin low: USBAHUB_xRST driven low by the SoC */
};

/* The hub on its upstream port while released, off it otherwise. */
static void xz_tusb4020_follow(XzTusb4020State *s)
{
    bool released = !s->held && tusb4020_released(&s->chip);

    if (!s->hub) {
        return;
    }
    if (released && !s->hub->attached) {
        Error *err = NULL;

        usb_device_attach(s->hub, &err);
        if (err) {
            error_report_err(err);
        }
    } else if (!released && s->hub->attached) {
        usb_device_detach(s->hub);
    }
}

static int xz_tusb4020_event(I2CSlave *i2c, enum i2c_event event)
{
    if (XZ_TUSB4020(i2c)->held) {
        /* in reset the chip answers nothing on its SMBus */
        return -1;
    }
    if (event == I2C_START_SEND) {
        tusb4020_write_begins(&XZ_TUSB4020(i2c)->chip);
    }
    return 0;
}

static int xz_tusb4020_send(I2CSlave *i2c, uint8_t data)
{
    XzTusb4020State *s = XZ_TUSB4020(i2c);

    tusb4020_write(&s->chip, data);
    xz_tusb4020_follow(s);
    return 0;
}

static uint8_t xz_tusb4020_recv(I2CSlave *i2c)
{
    return tusb4020_read(&XZ_TUSB4020(i2c)->chip);
}

static void xz_tusb4020_reset_hold(Object *obj, ResetType type)
{
    tusb4020_reset(&XZ_TUSB4020(obj)->chip);
}

/* Out of reset the hub waits for its configuration, off its upstream port. */
static void xz_tusb4020_reset_exit(Object *obj, ResetType type)
{
    xz_tusb4020_follow(XZ_TUSB4020(obj));
}

/*
 * Its reset pin, USBAHUB_xRST (GPIO3_IO31), active low and pulled up inside the hub, so high
 * while the SoC does not drive it (xz-linux, xz/docs/kernel/notes/board-values.md,
 * usb.a.hub). Low: the chip held in reset, off its upstream port, its SMBus silent; high
 * again: out of reset, waiting for its configuration as after power-on.
 */
static void xz_tusb4020_reset_pin(void *opaque, int n, int level)
{
    XzTusb4020State *s = XZ_TUSB4020(opaque);
    bool held = !level;

    if (held == s->held) {
        return;
    }
    s->held = held;
    if (held) {
        s->chip.count[TUSB4020_COUNT_PIN_RESETS]++;
        tusb4020_reset(&s->chip);
    }
    xz_tusb4020_follow(s);
}

static bool xz_tusb4020_get_released(Object *obj, Error **errp)
{
    return tusb4020_released(&XZ_TUSB4020(obj)->chip);
}

static void xz_tusb4020_init(Object *obj)
{
    XzTusb4020State *s = XZ_TUSB4020(obj);

    object_property_add_bool(obj, "released", xz_tusb4020_get_released, NULL);
    qdev_init_gpio_in_named(DEVICE(obj), xz_tusb4020_reset_pin, "reset-n", 1);
    for (int i = 0; i < TUSB4020_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", tusb4020_count_name[i]);

        object_property_add_uint32_ptr(obj, name, &s->chip.count[i], OBJ_PROP_FLAG_READ);
    }
}

static const Property xz_tusb4020_properties[] = {
    DEFINE_PROP_LINK("hub", XzTusb4020State, hub, TYPE_USB_DEVICE, USBDevice *),
};

static void xz_tusb4020_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);
    I2CSlaveClass *k = I2C_SLAVE_CLASS(klass);

    k->event = xz_tusb4020_event;
    k->send = xz_tusb4020_send;
    k->recv = xz_tusb4020_recv;
    rc->phases.hold = xz_tusb4020_reset_hold;
    rc->phases.exit = xz_tusb4020_reset_exit;
    dc->desc = "the deck's USB-A hub, a TUSB4020BI, its SMBus side";
    device_class_set_props(dc, xz_tusb4020_properties);
}

static const TypeInfo xz_tusb4020_types[] = {
    {
        .name = TYPE_XZ_HUB,
        .parent = TYPE_USB_DEVICE,
        .instance_size = sizeof(XzHubState),
        .class_init = xz_hub_class_init,
    }, {
        .name = TYPE_XZ_TUSB4020,
        .parent = TYPE_I2C_SLAVE,
        .instance_size = sizeof(XzTusb4020State),
        .instance_init = xz_tusb4020_init,
        .class_init = xz_tusb4020_class_init,
    },
};

DEFINE_TYPES(xz_tusb4020_types)
