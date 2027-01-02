/*
 * Pioneer DJ XDJ-XZ machine: the board. QEMU's i.MX6 Quad SoC with what the deck's main
 * board hangs on it, so the deck's own device tree (xz-linux: imx6q-xdj-xz.dts) and the
 * real SoC drivers run in the emulator.
 *
 * This file only wires: it creates each device model (one per file in this directory),
 * puts it on its bus, and connects its lines. On top of the SoC (the same one `sabrelite`
 * uses):
 *   - a PF0100 PMIC on I2C2 at 0x08 (pf0100.c);
 *   - the touch controller on I2C3 at 0x48 (tsc2007_dev.c);
 *   - the USB-A hub on the second host port, its SMBus side at 0x44 on I2C1 and its reset on
 *     GPIO3_IO31 (tusb4020_dev.c);
 *   - the Ethernet switch on the FEC's management port, its reset on GPIO4_IO31 (rtl8309_dev.c);
 *   - the board's pull-ups on the I2C buses' data lines and three active-low inputs (pullup.c);
 *   - the five panel microcontrollers as SPI peripherals, each with its ready or request
 *     line on the SoC's GPIO, and the power controller's side lines (mcu.c);
 *   - the SoC blocks QEMU's model lacks or answers differently: the NAND path (apbh_dev.c,
 *     gpmi_dev.c, with the chip), the general power controller (gpc_dev.c), the fuses (ocotp_dev.c),
 *     the temperature sensor (tempmon_dev.c), the pad controller (iomuxc_dev.c), IPU1
 *     (ipu_dev.c), the sound path (sound_dev.c), PWM1 (pwm_dev.c), the DDR controllers
 *     (mmdc_dev.c), the 2D, 3D and vector graphics cores (vivante.c), and the reset
 *     controller's boot-mode words, GPR10 and self-clearing bits (here);
 *   - under all of them, a region that counts what no model answers (void.c);
 *   - one virtio-mmio transport in a hole of the SoC's map (0x02300000, SPI 100, as the
 *     emulator's variant of the device tree declares it), carrying the entropy stand-in (the
 *     crypto block has no model). It is not on the deck;
 *   - beside it the acknowledgement between a guest's program and what drives the machine
 *     (ack.h, at 0x02301000), for checks alone.
 *
 * Wiring is from the stock board file's XZ branch; see the device tree for each line.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/arm/fsl-imx6.h"
#include "hw/arm/boot.h"
#include "hw/arm/machines-qom.h"
#include "hw/boards.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "hw/i2c/i2c.h"
#include "hw/usb.h"
#include "hw/usb/hcd-ehci.h"
#include "hw/ssi/ssi.h"
#include "hw/irq.h"
#include "hw/core/split-irq.h"
#include "hw/sysbus.h"
#include "chardev/char.h"
#include "qemu/error-report.h"
#include "qapi/visitor.h"
#include "qemu/units.h"
#include "system/qtest.h"
#include "system/reset.h"
#include "exec/icount.h"
#include "xdj-xz.h"
#include "sound.h"
#include "ack.h"

/*
 * Each panel bus: the ECSPI (1-based, as the SoC names them), the GPIO its ready or
 * request line reaches (bank 1-based, line), the GPIO chip select if it has one, and the
 * id of the chardev that is its far end (-chardev ...,id=mcu-erp and so on; a bus
 * with no such chardev still answers, as its firmware model does) and the firmware model each
 * has (mcu.c).
 */
static const struct {
    const char *name;
    int ecspi;
    int ready_bank, ready_line;
    int cs_bank, cs_line;       /* 0: none */
    int cs_index;               /* the device tree's reg; QEMU wants it unique per bus */
    int reply_len;              /* a polled microcontroller's reply; 0: a pipe with a ready line */
    const char *firmware;       /* whose firmware's behaviour the device has (mcu.c); NULL: none */
} xz_buses[] = {
    { "erp", 4, 1, 16, 3, 20, 0, 36, "erp" },
    { "panel", 4, 5, 16, 5, 21, 1, 20, "panel" },
    { "mixer", 5, 1, 12, 0, 0, 0, 0, "mixer" },
    { "jog-l", 3, 4, 24, 0, 0, 0, 0, "jog" },
    { "jog-r", 2, 3, 24, 0, 0, 0, 0, "jog" },
};

/* the 2D core's interrupt (the SoC model names only the 3D core's, 9) */
#define XZ_GPU2D_IRQ 10
/* the vector core: its address and interrupt (the SoC model names neither) */
#define XZ_GPUVG_ADDR 0x02204000
#define XZ_GPUVG_IRQ 11
/* the graphics cores: the child's name (and its chardev's), where it is, its interrupt */
static const struct {
    const char *name, *type;
    hwaddr base;
    int irq;
} xz_gpus[] = {
    { "gpu2d", TYPE_XZ_GC320, FSL_IMX6_GPU_2D_ADDR, XZ_GPU2D_IRQ },
    { "gpu3d", TYPE_XZ_GC2000, FSL_IMX6_GPU_3D_ADDR, FSL_IMX6_GPU3D_IRQ },
    { "gpuvg", TYPE_XZ_GC355, XZ_GPUVG_ADDR, XZ_GPUVG_IRQ },
};
/* the one virtio-mmio transport, for the entropy stand-in, as the emulator's tree declares it:
 * in a reserved part of the SoC's map, on an interrupt of a block the machine does not have */
#define XZ_VIRTIO_ADDR 0x02300000
#define XZ_VIRTIO_IRQ 100
/* and the acknowledgement's page (ack.h), in the same part, which no tree declares */
#define XZ_ACK_ADDR 0x02301000

static struct arm_boot_info xz_binfo = {
    .loader_start = FSL_IMX6_MMDC_ADDR,
    .board_id = -1,
};

static void xz_write_secondary(ARMCPU *cpu, const struct arm_boot_info *info)
{
}

static void xz_reset_secondary(ARMCPU *cpu, const struct arm_boot_info *info)
{
}

/* The silicon revision word: read-only, and QEMU's clock model answers 1.0 for it. */
static uint64_t xz_digprog_read(void *opaque, hwaddr offset, unsigned size)
{
    return XZ_DIGPROG;
}

static void xz_digprog_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
}

static const MemoryRegionOps xz_digprog_ops = {
    .read = xz_digprog_read,
    .write = xz_digprog_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

/*
 * The boot ROM's last page, 0x17000 to 0x17fff: a read raises a bus error on the running
 * unit, where the other 23 pages read (xz-linux, xz/docs/kernel/notes/board-values.md, "What
 * the ROM image shows"; no call or branch in the ROM lands there, and its one table entry
 * of 0x17000 reads as the start of a region it protects). Whether the ROM reads the page
 * itself before it is closed is not known, nor what a write does: the model refuses every access, counted
 * ("rom-page-refused" of /machine), and a ROM start shows whether it ever makes one.
 */
#define XZ_ROM_CLOSED_ADDR 0x17000
#define XZ_ROM_CLOSED_SIZE 0x1000
static uint32_t xz_rom_closed_refused;

static MemTxResult xz_rom_closed_read(void *opaque, hwaddr offset, uint64_t *data,
                                      unsigned size, MemTxAttrs attrs)
{
    xz_rom_closed_refused++;
    *data = 0;
    return MEMTX_ERROR;
}

static MemTxResult xz_rom_closed_write(void *opaque, hwaddr offset, uint64_t value,
                                       unsigned size, MemTxAttrs attrs)
{
    xz_rom_closed_refused++;
    return MEMTX_ERROR;
}

static const MemoryRegionOps xz_rom_closed_ops = {
    .read_with_attrs = xz_rom_closed_read,
    .write_with_attrs = xz_rom_closed_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
};

/*
 * The reset controller, where QEMU's model of it differs from the part: the two boot-mode
 * words read as the unit's, and a write of a self-clearing reset bit does not leave the bit
 * set. Everything else goes to QEMU's model, which starts and stops the processors.
 */
/*
 * GPR10 is reset only by a power-on reset (reference manual rev. 2, 60.7.16: "Reset only by
 * POR"; 8.x "Persistent Bits": bit 30 selects the secondary firmware copy across a warm
 * reset). On this board the power controller drives POR_B, so the register keeps its value
 * over a watchdog's or the reset controller's own reset and is cleared when the controller
 * cuts the supply and brings it back.
 */
static uint32_t xz_src_gpr10;
static uint32_t xz_src_gpr10_supply;   /* the supply's cycles as of the last reset */

static void xz_src_reset(void *opaque)
{
    if (xz_supply_cycles() != xz_src_gpr10_supply) {
        xz_src_gpr10_supply = xz_supply_cycles();
        xz_src_gpr10 = 0;
    }
}

/* the image processing unit's reset line, pulsed by the reset controller's software reset */
static qemu_irq xz_ipu1_reset;

static uint64_t xz_src_read(void *opaque, hwaddr offset, unsigned size)
{
    MemoryRegion *src = opaque;
    uint64_t value = 0;

    switch (offset) {
    case XZ_SRC_GPR10:
        return xz_src_gpr10;
    case XZ_SRC_SBMR1:
        return XZ_SBMR1;
    case XZ_SRC_SBMR2:
        return XZ_SBMR2;
    default:
        memory_region_dispatch_read(src, offset, &value, MO_32 | MO_LE, MEMTXATTRS_UNSPECIFIED);
        return value;
    }
}

static void xz_src_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    MemoryRegion *src = opaque;

    if (offset == XZ_SRC_SBMR1 || offset == XZ_SRC_SBMR2) {
        /* read-only */
        return;
    }
    if (offset == XZ_SRC_GPR10) {
        xz_src_gpr10 = value;
        return;
    }
    if (offset == XZ_SRC_SCR) {
        if (value & XZ_SRC_SCR_IPU1_RST) {
            qemu_irq_pulse(xz_ipu1_reset);
        }
        /* the reset itself is done the moment it is asked for */
        value &= ~(uint64_t)XZ_SRC_SCR_SELF_CLEARING;
    }
    memory_region_dispatch_write(src, offset, value, MO_32 | MO_LE, MEMTXATTRS_UNSPECIFIED);
}

static const MemoryRegionOps xz_src_ops = {
    .read = xz_src_read,
    .write = xz_src_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

/*
 * PERIPHCLK, the clock of the Cortex-A9's private timers: half the ARM clock, which the
 * clock controller's registers give as the kernel's clock driver reads them (PLL1 at
 * 24 MHz times its divider over two; or, while PLL1 is being changed, the step clock: the
 * oscillator or PLL2's third divided output; then the ARM divider). QEMU's timers count at
 * a fixed 100 MHz otherwise (patches/0004), and a kernel that loads counts for the 498 MHz
 * the part has at 996 MHz got every timer event 4.98 times late.
 */
static uint32_t xz_periphclk(void *opaque)
{
    FslIMX6State *s = opaque;
    uint32_t ccsr = s->ccm.ccm[CCM_CCSR];
    uint64_t arm;

    if (!extract32(ccsr, 2, 1)) {
        arm = 24000000ull * extract32(s->ccm.analog[CCM_ANALOG_PLL_ARM], 0, 7) / 2;
    } else if (!extract32(ccsr, 8, 1)) {
        arm = 24000000;
    } else {
        uint64_t pll2 = 24000000ull * (extract32(s->ccm.analog[CCM_ANALOG_PLL_SYS], 0, 1) ? 22 : 20);
        uint32_t frac = extract32(s->ccm.analog[CCM_ANALOG_PFD_528], 16, 6);

        arm = frac ? pll2 * 18 / frac : pll2;
    }
    arm /= extract32(s->ccm.ccm[CCM_CACRR], 0, 3) + 1;
    return arm / 2;
}

/* How many times the machine has been reset: 1 once QEMU has started it, and one more for
 * every reset after, whatever asked for it (the watchdog, the reset controller, the power
 * controller's switch, the monitor). The machine's property "resets", for a check that must
 * tell a reset of the machine from a restart of a program on it. */
static uint32_t xz_resets;
/* and "reset-ns": the machine's time (QEMU's virtual clock, the clock of the power
 * controller's `mute-changes`) at the last of them, when the SoC's resets were released */
static uint64_t xz_reset_ns;

static void xz_count_reset(void *opaque)
{
    xz_resets++;
    xz_reset_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
}

/* "clock-ns": the machine's time on the same clock, as the monitor's thread reads it: what a
 * check reads to count a wait in the guest's time and not the host's. On a counted machine the
 * clock is brought up to date only when the processors' turn ends or an idle wait does, so this
 * is never ahead and may be behind: a time no earlier than which the read happened, never one
 * no later. */
static void xz_get_clock_ns(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    uint64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    visit_type_uint64(v, name, &now, errp);
}

/* A mark: a time of the machine's clock that is known on both sides. Setting "clock-mark" to
 * a number of the asker's own arms a timer of that clock for 1 ns past what the monitor's
 * thread reads, which the clock reaches only by being brought up to date after the set (QEMU
 * ends the processors' turn or the idle wait for a new deadline, as for any device's timer);
 * the timer then keeps the clock's value ("clock-mark-ns") and "clock-mark" reads the number
 * asked with, never 0, which is what it reads from the set until then. So once "clock-mark" reads the asker's number, the mark's time is no earlier than
 * the machine's time at the set and no later than at that read: an event a check saw between
 * two marks happened between their two times. One asker at a time (a second set before the
 * first has come replaces it, and the first never comes), and only on a running machine: a
 * stopped machine's clock stands, and the mark comes when it runs again. */
static QEMUTimer *xz_mark_timer;
static uint32_t xz_mark_asked, xz_mark_came;
static uint64_t xz_mark_ns;

static void xz_mark(void *opaque)
{
    xz_mark_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    xz_mark_came = xz_mark_asked;
}

static void xz_get_clock_mark(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    visit_type_uint32(v, name, &xz_mark_came, errp);
}

static void xz_set_clock_mark(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    uint32_t asked;

    if (!visit_type_uint32(v, name, &asked, errp)) {
        return;
    }
    if (asked == 0) {
        error_setg(errp, "clock-mark: 0 is no mark's number: it is what reads until a mark comes");
        return;
    }
    /* 0 until this mark comes, whatever came before: the asker's number can then only be the
     * timer's doing after this set, even if it is the number the last mark came with */
    xz_mark_came = 0;
    xz_mark_asked = asked;
    timer_mod(xz_mark_timer, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1);
}

/* The acknowledgement (ack.h): the guest's two words at XZ_ACK_ADDR, and "asked" and "done"
 * of the machine, the second set from outside. */
static Ack xz_ack;

static uint64_t xz_ack_read(void *opaque, hwaddr offset, unsigned size)
{
    return ack_read(&xz_ack, offset);
}

static void xz_ack_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    ack_write(&xz_ack, offset, value);
}

static const MemoryRegionOps xz_ack_ops = {
    .read = xz_ack_read,
    .write = xz_ack_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void xz_ack_reset(void *opaque)
{
    ack_reset(&xz_ack);
}

static void xz_get_done(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    visit_type_uint32(v, name, &xz_ack.done, errp);
}

static void xz_set_done(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    uint32_t number;

    if (!visit_type_uint32(v, name, &number, errp)) {
        return;
    }
    if (!ack_done(&xz_ack, number)) {
        error_setg(errp, "done: %u is not between what is done, %u, and what is asked, %u", number, xz_ack.done, xz_ack.asked);
    }
}

/* A bound on a round of the processors' turns on a counted clock ("round-ns", ns of the
 * machine's clock, at least ROUND_NS_MIN; 0, the default, is none). A counted machine runs its
 * processors in turn on one thread: a round's budget is the time to the clock's next deadline
 * (QEMU's own kick timer makes that 100 ms at most), shared out equally among the processors,
 * and each runs its share whether it works or spins. The clock is the instructions of all of
 * them, so a processor spinning while it waits for another is charged its share of every
 * round, and how long a round is depends on what the host's timers and events cut short: an
 * amount that differs between runs. round-ns caps the round (patch 0014, where the budget is
 * made; no timer, so an idle machine sleeps as before): with four processors a turn is at most
 * a quarter of it, and three spinning are charged at most three quarters of it a round. It
 * does nothing on the host's clock, where the processors are threads. */
#define ROUND_NS_MIN 1000

static void xz_get_round(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    uint32_t round = qatomic_read(&icount_round_ns);

    visit_type_uint32(v, name, &round, errp);
}

static void xz_set_round(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    uint32_t round;

    if (!visit_type_uint32(v, name, &round, errp)) {
        return;
    }
    if (round != 0 && round < ROUND_NS_MIN) {
        error_setg(errp, "round-ns: %u is under %u ns, a round of a few instructions: 0 for no bound", round, ROUND_NS_MIN);
        return;
    }
    qatomic_set(&icount_round_ns, round);   /* read by the processors' thread as a round is made */
}

/* the machine's property "wire": the chardev of the wire to another machine (wire_dev.c) */
static char *xz_wire_chardev;
/* the machine's property "boot-host": the network has the host that tells a loader its boot
 * server (boothost_dev.c) */
static bool xz_boot_host;

static void xz_init(MachineState *machine)
{
    FslIMX6State *s;
    DeviceState *gic;
    int i;

    if (machine->ram_size > FSL_IMX6_MMDC_SIZE) {
        error_report("RAM size " RAM_ADDR_FMT " above max supported (%08x)",
                     machine->ram_size, FSL_IMX6_MMDC_SIZE);
        exit(1);
    }

    qemu_register_reset(xz_count_reset, NULL);
    object_property_add_uint32_ptr(OBJECT(machine), "resets", &xz_resets, OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(OBJECT(machine), "reset-ns", &xz_reset_ns, OBJ_PROP_FLAG_READ);
    object_property_add_str(OBJECT(machine), "mcu-events", xz_mcu_events, NULL);
    object_property_add(OBJECT(machine), "clock-ns", "uint64", xz_get_clock_ns, NULL, NULL, NULL);
    xz_mark_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_mark, NULL);
    object_property_add(OBJECT(machine), "clock-mark", "uint32", xz_get_clock_mark, xz_set_clock_mark, NULL, NULL);
    object_property_add_uint64_ptr(OBJECT(machine), "clock-mark-ns", &xz_mark_ns, OBJ_PROP_FLAG_READ);
    qemu_register_reset(xz_ack_reset, NULL);
    object_property_add_uint32_ptr(OBJECT(machine), "asked", &xz_ack.asked, OBJ_PROP_FLAG_READ);
    object_property_add(OBJECT(machine), "done", "uint32", xz_get_done, xz_set_done, NULL, NULL);

    s = FSL_IMX6(object_new(TYPE_FSL_IMX6));
    object_property_add_child(OBJECT(machine), "soc", OBJECT(s));
    object_property_set_int(OBJECT(s), "fec-phy-num", 0, &error_fatal);
    qdev_realize(DEVICE(s), NULL, &error_fatal);
    for (i = 0; i < ARM_MPTIMER_MAX_CPUS; i++) {
        s->a9mpcore.mptimer.timerblock[i].periphclk = xz_periphclk;
        s->a9mpcore.mptimer.timerblock[i].periphclk_opaque = s;
    }

    /* the Ethernet switch on the controller's management port, where QEMU's controller has
     * a PHY of its own: its registers only (rtl8309_dev.c); the trees use a fixed link. Its
     * reset is GPIO4_IO31 */
    {
        DeviceState *hub = qdev_new(TYPE_XZ_RTL8309);

        object_property_add_child(OBJECT(machine), "rtl8309", OBJECT(hub));
        object_property_set_link(OBJECT(hub), "fec", OBJECT(&s->eth), &error_fatal);
        sysbus_realize_and_unref(SYS_BUS_DEVICE(hub), &error_fatal);
        qdev_connect_gpio_out(DEVICE(&s->gpio[3]), 31,
                              qdev_get_gpio_in_named(hub, "reset-n", 0));
    }

    memory_region_add_subregion(get_system_memory(), FSL_IMX6_MMDC_ADDR, machine->ram);

    /* the USB-A hub: on the SoC's second host controller's one port, and its SMBus side at
     * 0x44 on I2C1, which keeps it off the port until the host releases it and is held in
     * reset while GPIO3_IO31 is driven low. Devices plugged
     * into the host port over the monitor go to the hub's two ports, 1.1 and 1.2 */
    {
        USBBus *bus = &SYS_BUS_EHCI(&s->usb[1])->ehci.bus;
        USBDevice *hub = USB_DEVICE(qdev_new(TYPE_XZ_HUB));
        I2CSlave *smbus = i2c_slave_new(TYPE_XZ_TUSB4020, 0x44);

        qdev_prop_set_string(DEVICE(hub), "port", "1");
        object_property_add_child(OBJECT(machine), "usb-hub", OBJECT(hub));
        usb_realize_and_unref(hub, bus, &error_fatal);
        object_property_add_child(OBJECT(machine), "tusb4020", OBJECT(smbus));
        object_property_set_link(OBJECT(smbus), "hub", OBJECT(hub), &error_fatal);
        i2c_slave_realize_and_unref(smbus, s->i2c[0].bus, &error_fatal);
        /* its reset pin, USBAHUB_xRST, on GPIO3_IO31 */
        qdev_connect_gpio_out(DEVICE(&s->gpio[2]), 31, qdev_get_gpio_in_named(DEVICE(smbus), "reset-n", 0));
    }

    /* PF0100 on I2C2; stock XZ_PMIC_INT is GPIO7_IO13, active low. */
    {
        I2CSlave *pmic = i2c_slave_create_simple(s->i2c[1].bus, TYPE_XZ_PF0100, 0x08);

        qdev_connect_gpio_out_named(DEVICE(pmic), "int-b", 0,
            qdev_get_gpio_in(DEVICE(&s->gpio[6]), 13));
    }

    /* the touch controller on I2C3; its pen line is GPIO4_IO14, low while touched */
    {
        I2CSlave *touch = i2c_slave_new(TYPE_XZ_TSC2007, 0x48);

        object_property_add_child(OBJECT(machine), "tsc2007", OBJECT(touch));
        i2c_slave_realize_and_unref(touch, s->i2c[2].bus, &error_fatal);
        qdev_connect_gpio_out_named(DEVICE(touch), "penirq", 0,
            qdev_get_gpio_in(DEVICE(&s->gpio[3]), 14));
    }

    /* the three I2C buses' data lines, which the board's pull-ups hold high at rest. The
     * stock loader reads each as a GPIO to tell a stuck bus (its board file's
     * mx6q_i2c_gpio_check_sda: I2C1's on GPIO5_IO26, I2C2's on GPIO4_IO13, I2C3's on
     * GPIO1_IO06) and, finding one low, clocks the bus and reports a failed recovery. The
     * clock lines it only drives.
     * And three active-low lines high at rest: the USB-A ports' over-current lines, USB1_OCS
     * (GPIO4_IO30) and USB2_OCS (GPIO7_IO12), and the debug header's card detect, SD3_xCD
     * (GPIO6_IO15). The stock kernel runs with level-low interrupts enabled on all three and
     * no storm of them (xz-linux, xz/docs/kernel/notes/board-values.md, gpio.interrupts and
     * usb.a.hub; the resistors' values are not read) */
    {
        DeviceState *pullups = qdev_new(TYPE_XZ_PULLUP);

        object_property_add_child(OBJECT(machine), "pullups", OBJECT(pullups));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(pullups), &error_fatal);
        qdev_connect_gpio_out_named(pullups, "line", 0, qdev_get_gpio_in(DEVICE(&s->gpio[4]), 26));
        qdev_connect_gpio_out_named(pullups, "line", 1, qdev_get_gpio_in(DEVICE(&s->gpio[3]), 13));
        qdev_connect_gpio_out_named(pullups, "line", 2, qdev_get_gpio_in(DEVICE(&s->gpio[0]), 6));
        qdev_connect_gpio_out_named(pullups, "line", 3, qdev_get_gpio_in(DEVICE(&s->gpio[3]), 30));
        qdev_connect_gpio_out_named(pullups, "line", 4, qdev_get_gpio_in(DEVICE(&s->gpio[6]), 12));
        qdev_connect_gpio_out_named(pullups, "line", 5, qdev_get_gpio_in(DEVICE(&s->gpio[5]), 15));
    }

    /* the panel microcontrollers */
    for (i = 0; i < ARRAY_SIZE(xz_buses); i++) {
        SSIBus *bus = (SSIBus *)qdev_get_child_bus(DEVICE(&s->spi[xz_buses[i].ecspi - 1]), "spi");
        DeviceState *dev = qdev_new(TYPE_XZ_MCU);
        g_autofree char *id = g_strdup_printf("mcu-%s", xz_buses[i].name);
        Chardev *chr = qemu_chr_find(id);

        if (chr) {
            qdev_prop_set_chr(dev, "chardev", chr);
        }
        qdev_prop_set_bit(dev, "has-cs", xz_buses[i].cs_bank != 0);
        qdev_prop_set_uint8(dev, "cs", xz_buses[i].cs_index);
        qdev_prop_set_uint32(dev, "reply-len", xz_buses[i].reply_len);
        if (xz_buses[i].firmware) {
            qdev_prop_set_string(dev, "firmware", xz_buses[i].firmware);
        }
        object_property_add_child(OBJECT(machine), id, OBJECT(dev));
        qdev_realize_and_unref(dev, BUS(bus), &error_fatal);
        qdev_connect_gpio_out_named(dev, "ready", 0,
            qdev_get_gpio_in(DEVICE(&s->gpio[xz_buses[i].ready_bank - 1]), xz_buses[i].ready_line));
        if (xz_buses[i].cs_bank) {
            qdev_connect_gpio_out(DEVICE(&s->gpio[xz_buses[i].cs_bank - 1]), xz_buses[i].cs_line,
                                  qdev_get_gpio_in_named(dev, "cs", 0));
        }
    }

    /* the power controller's side lines (xz-linux, xz/docs/kernel/notes/board-values.md,
     * mcu.side_lines): ERP_CONT from the SoC (GPIO1_IO18); ERP_WRITE to the SoC (GPIO3_IO30)
     * and the mixer, with ERP_PNL_WRITE, which moves with it, to the panel. Its ERP_REQ is
     * its "ready" line above. The jogs take ERP_WRITE too; what they do with it is not read */
    {
        DeviceState *erp = DEVICE(object_resolve_path_component(OBJECT(machine), "mcu-erp"));
        DeviceState *fan = qdev_new(TYPE_SPLIT_IRQ);

        qdev_connect_gpio_out(DEVICE(&s->gpio[0]), 18, qdev_get_gpio_in_named(erp, "cont", 0));
        object_property_add_child(OBJECT(machine), "erp-write", OBJECT(fan));
        qdev_prop_set_uint16(fan, "num-lines", 3);
        qdev_realize_and_unref(fan, NULL, &error_fatal);
        qdev_connect_gpio_out_named(erp, "write-lines", 0, qdev_get_gpio_in(fan, 0));
        qdev_connect_gpio_out(fan, 0, qdev_get_gpio_in(DEVICE(&s->gpio[2]), 30));
        qdev_connect_gpio_out(fan, 1, qdev_get_gpio_in_named(
            DEVICE(object_resolve_path_component(OBJECT(machine), "mcu-mixer")), "erp-write", 0));
        qdev_connect_gpio_out(fan, 2, qdev_get_gpio_in_named(
            DEVICE(object_resolve_path_component(OBJECT(machine), "mcu-panel")), "erp-write", 0));
    }

    gic = DEVICE(&s->a9mpcore);

    /* the graphics cores, where the SoC has them */
    for (i = 0; i < ARRAY_SIZE(xz_gpus); i++) {
        DeviceState *dev = qdev_new(xz_gpus[i].type);
        Chardev *chr = qemu_chr_find(xz_gpus[i].name);

        if (chr) {
            qdev_prop_set_chr(dev, "chardev", chr);
        }
        object_property_add_child(OBJECT(machine), xz_gpus[i].name, OBJECT(dev));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, xz_gpus[i].base);
        sysbus_connect_irq(SYS_BUS_DEVICE(dev), 0, qdev_get_gpio_in(gic, xz_gpus[i].irq));
    }

    /* the NAND controller with its DMA engine and BCH block, where the SoC has them, and
     * the deck's NAND chip on it. The chip's cells are the file "-global
     * xdj-xz-gpmi.image=<path>" names; without one the chip is blank and forgets. */
    {
        DeviceState *apbh = qdev_new(TYPE_XZ_APBH);
        DeviceState *gpmi = qdev_new(TYPE_XZ_GPMI);

        object_property_add_child(OBJECT(machine), "apbh", OBJECT(apbh));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(apbh), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(apbh), 0, FSL_IMX6_APBH_BRIDGE_DMA_ADDR);
        sysbus_connect_irq(SYS_BUS_DEVICE(apbh), 0,
                           qdev_get_gpio_in(gic, FSL_IMX6_APBH_BRIDGE_DMA_IRQ));

        object_property_add_child(OBJECT(machine), "gpmi", OBJECT(gpmi));
        object_property_set_link(OBJECT(gpmi), "apbh", OBJECT(apbh), &error_fatal);
        sysbus_realize_and_unref(SYS_BUS_DEVICE(gpmi), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(gpmi), 0, FSL_IMX6_GPMI_ADDR);
        sysbus_mmio_map(SYS_BUS_DEVICE(gpmi), 1, FSL_IMX6_BCH_ADDR);
        sysbus_connect_irq(SYS_BUS_DEVICE(gpmi), 0, qdev_get_gpio_in(gic, FSL_IMX6_BCH_IRQ));
        sysbus_connect_irq(SYS_BUS_DEVICE(gpmi), 1, qdev_get_gpio_in(gic, FSL_IMX6_GPMI_IRQ));
    }

    /* the power controller, where the SoC has it and QEMU's model of the SoC has nothing;
     * both graphics cores are in the one domain it switches, so its line fans out to them */
    {
        DeviceState *dev = qdev_new(TYPE_XZ_GPC);
        DeviceState *fan = qdev_new(TYPE_SPLIT_IRQ);

        object_property_add_child(OBJECT(machine), "gpc", OBJECT(dev));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, FSL_IMX6_GPC_ADDR);
        object_property_add_child(OBJECT(machine), "pu-power", OBJECT(fan));
        qdev_prop_set_uint16(fan, "num-lines", ARRAY_SIZE(xz_gpus));
        qdev_realize_and_unref(fan, NULL, &error_fatal);
        qdev_connect_gpio_out_named(dev, "pu-power", 0, qdev_get_gpio_in(fan, 0));
        for (i = 0; i < ARRAY_SIZE(xz_gpus); i++) {
            qdev_connect_gpio_out(fan, i,
                qdev_get_gpio_in_named(DEVICE(object_resolve_path_component(OBJECT(machine), xz_gpus[i].name)),
                                       "powered", 0));
        }
    }

    /* the fuse controller, where the SoC has it and QEMU's model of the SoC has nothing */
    {
        DeviceState *dev = qdev_new(TYPE_XZ_OCOTP);

        object_property_add_child(OBJECT(machine), "ocotp", OBJECT(dev));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, XZ_OCOTP_ADDR);
    }

    /* the temperature sensor and the silicon revision word, over the words QEMU's clock
     * model keeps there: a measurement that finishes, and the unit's revision */
    {
        DeviceState *dev = qdev_new(TYPE_XZ_TEMPMON);
        MemoryRegion *digprog = g_new(MemoryRegion, 1);

        object_property_add_child(OBJECT(machine), "tempmon", OBJECT(dev));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map_overlap(SYS_BUS_DEVICE(dev), 0, XZ_TEMPMON_ADDR, 1);
        memory_region_init_io(digprog, OBJECT(machine), &xz_digprog_ops, NULL, "xdj-xz-digprog", 4);
        memory_region_add_subregion_overlap(get_system_memory(), XZ_DIGPROG_ADDR, digprog, 1);
    }

    /* the boot ROM's last page, closed */
    {
        MemoryRegion *closed = g_new(MemoryRegion, 1);

        memory_region_init_io(closed, OBJECT(machine), &xz_rom_closed_ops, NULL,
                              "xdj-xz-rom-closed", XZ_ROM_CLOSED_SIZE);
        memory_region_add_subregion_overlap(get_system_memory(), XZ_ROM_CLOSED_ADDR, closed, 1);
        object_property_add_uint32_ptr(OBJECT(machine), "rom-page-refused",
                                       &xz_rom_closed_refused, OBJ_PROP_FLAG_READ);
    }

    /* the reset controller's boot-mode words and self-clearing bits, over QEMU's model */
    {
        MemoryRegion *under = sysbus_mmio_get_region(SYS_BUS_DEVICE(&s->src), 0);
        MemoryRegion *over = g_new(MemoryRegion, 1);

        memory_region_init_io(over, OBJECT(machine), &xz_src_ops, under, "xdj-xz-src",
                              XZ_SRC_GPR10 + 4);
        memory_region_add_subregion_overlap(get_system_memory(), FSL_IMX6_SRC_ADDR, over, 1);
        qemu_register_reset(xz_src_reset, NULL);
    }

    /* the pad controller, where the SoC has it and QEMU's model of the SoC has nothing */
    {
        DeviceState *dev = qdev_new(TYPE_XZ_IOMUXC);

        object_property_add_child(OBJECT(machine), "iomuxc", OBJECT(dev));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map_overlap(SYS_BUS_DEVICE(dev), 0, XZ_IOMUXC_ADDR, 1);
    }

    /* the first image processing unit's registers, where the SoC has the unit */
    {
        DeviceState *dev = qdev_new(TYPE_XZ_IPU);

        object_property_add_child(OBJECT(machine), "ipu1", OBJECT(dev));
        /* named, so that a screen dump can ask for its display */
        dev->id = g_strdup("ipu1");
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, FSL_IMX6_IPU_1_ADDR);
        sysbus_connect_irq(SYS_BUS_DEVICE(dev), 0, qdev_get_gpio_in(gic, FSL_IMX6_IPU1_SYNC_IRQ));
        sysbus_connect_irq(SYS_BUS_DEVICE(dev), 1, qdev_get_gpio_in(gic, FSL_IMX6_IPU1_ERROR_IRQ));
        xz_ipu1_reset = qdev_get_gpio_in_named(dev, "reset", 0);
    }

    /* the sound path: the two SSIs, the audio mux and SDMA where the SoC has them, and the
     * far end that clocks them; a capture of the far end goes to the chardev "sound" */
    {
        DeviceState *dev = qdev_new(TYPE_XZ_SOUND);
        Chardev *chr = qemu_chr_find("sound");

        if (chr) {
            qdev_prop_set_chr(dev, "chardev", chr);
        }
        object_property_add_child(OBJECT(machine), "sound", OBJECT(dev));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, SOUND_SSI1_ADDR);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 1, SOUND_SSI2_ADDR);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 2, FSL_IMX6_AUDMUX_ADDR);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 3, FSL_IMX6_SDMA_ADDR);
        sysbus_connect_irq(SYS_BUS_DEVICE(dev), 0, qdev_get_gpio_in(gic, FSL_IMX6_SDMA_IRQ));
    }

    /* the first pulse-width modulator: the panel's backlight */
    {
        DeviceState *dev = qdev_new(TYPE_XZ_PWM);

        object_property_add_child(OBJECT(machine), "pwm1", OBJECT(dev));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, FSL_IMX6_PWM1_ADDR);
    }

    /* the secure memory of the crypto block is memory: QEMU's model of the SoC makes it
     * read-only, and the boot ROM keeps its own records there (it writes one, then walks
     * them; with the write dropped the walk never ends) */
    {
        MemoryRegion *secure = g_new(MemoryRegion, 1);

        memory_region_init_ram(secure, NULL, "xdj-xz.secure-memory", FSL_IMX6_CAAM_MEM_SIZE,
                               &error_fatal);
        memory_region_add_subregion_overlap(get_system_memory(), FSL_IMX6_CAAM_MEM_ADDR, secure, 1);
    }

    /* the two memory controllers, which the boot loader's memory set-up writes and waits on */
    {
        static const hwaddr at[] = { XZ_MMDC0_ADDR, XZ_MMDC1_ADDR };

        for (i = 0; i < ARRAY_SIZE(at); i++) {
            DeviceState *dev = qdev_new(TYPE_XZ_MMDC);
            g_autofree char *id = g_strdup_printf("mmdc%d", i);

            object_property_add_child(OBJECT(machine), id, OBJECT(dev));
            sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
            sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, at[i]);
        }
    }

    /* under every model, the addresses none of them answers */
    {
        DeviceState *dev = qdev_new(TYPE_XZ_VOID);
        Chardev *chr = qemu_chr_find("void");

        if (chr) {
            qdev_prop_set_chr(dev, "chardev", chr);
        }
        object_property_add_child(OBJECT(machine), "void", OBJECT(dev));
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map_overlap(SYS_BUS_DEVICE(dev), 0, XZ_VOID_BASE, -1000);
    }

    /* the acknowledgement's page */
    {
        MemoryRegion *ack = g_new(MemoryRegion, 1);

        memory_region_init_io(ack, OBJECT(machine), &xz_ack_ops, NULL, "xdj-xz-ack", ACK_REGION);
        memory_region_add_subregion(get_system_memory(), XZ_ACK_ADDR, ack);
    }

    /* the virtio-mmio transport */
    {
        DeviceState *dev = qdev_new("virtio-mmio");

        /* the modern transport (version 2), which the tree's node and the rng device use */
        qdev_prop_set_bit(dev, "force-legacy", false);
        sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
        sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, XZ_VIRTIO_ADDR);
        sysbus_connect_irq(SYS_BUS_DEVICE(dev), 0, qdev_get_gpio_in(gic, XZ_VIRTIO_IRQ));
    }

    xz_binfo.ram_size = machine->ram_size;
    xz_binfo.secure_boot = true;
    xz_binfo.write_secondary_boot = xz_write_secondary;
    xz_binfo.secondary_cpu_reset_hook = xz_reset_secondary;

    if (!qtest_enabled()) {
        arm_load_kernel(&s->cpu[0], machine, &xz_binfo);
    }

    /* two machines on one wire: the filter on the machine's network, made here because a
     * type of the machine's own cannot be given to -object, which takes only QEMU's list of
     * types. The network is the netdev the launcher names n0 */
    if (xz_wire_chardev) {
        object_new_with_props(TYPE_XZ_WIRE, object_get_objects_root(), "wire", &error_fatal,
                              "netdev", "n0", "chardev", xz_wire_chardev, NULL);
    }
    /* the boot host, on the same network and made here for the same reason */
    if (xz_boot_host) {
        object_new_with_props(TYPE_XZ_BOOTHOST, object_get_objects_root(), "boot-host", &error_fatal,
                              "netdev", "n0", NULL);
    }

}

static char *xz_get_wire(Object *obj, Error **errp)
{
    return g_strdup(xz_wire_chardev);
}

static void xz_set_wire(Object *obj, const char *value, Error **errp)
{
    g_free(xz_wire_chardev);
    xz_wire_chardev = g_strdup(value);
}

static bool xz_get_boot_host(Object *obj, Error **errp)
{
    return xz_boot_host;
}

static void xz_set_boot_host(Object *obj, bool value, Error **errp)
{
    xz_boot_host = value;
}

static void xz_machine_init(MachineClass *mc)
{
    object_class_property_add_bool(OBJECT_CLASS(mc), "boot-host", xz_get_boot_host, xz_set_boot_host);
    object_class_property_set_description(OBJECT_CLASS(mc), "boot-host",
        "a host on netdev n0 that answers a boot loader of ours with the network's file server");
    object_class_property_add(OBJECT_CLASS(mc), "round-ns", "uint32", xz_get_round, xz_set_round, NULL, NULL);
    object_class_property_set_description(OBJECT_CLASS(mc), "round-ns",
        "the longest round of the processors' turns on a counted clock, in ns of the machine's clock (0: no bound)");
    object_class_property_add_str(OBJECT_CLASS(mc), "wire", xz_get_wire, xz_set_wire);
    object_class_property_set_description(OBJECT_CLASS(mc), "wire",
        "the chardev of a wire to another machine's Ethernet (the filter goes on netdev n0)");
    mc->desc = "Pioneer DJ XDJ-XZ (i.MX6 Quad, Cortex-A9)";
    mc->init = xz_init;
    mc->max_cpus = FSL_IMX6_NUM_CPUS;
    mc->default_cpus = FSL_IMX6_NUM_CPUS;
    mc->default_ram_size = 1 * GiB;
    mc->ignore_memory_transaction_failures = true;
    mc->default_ram_id = "xdj-xz.ram";
}

DEFINE_MACHINE_ARM("xdj-xz", xz_machine_init)
