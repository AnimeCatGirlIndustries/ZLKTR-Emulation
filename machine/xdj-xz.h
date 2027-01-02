/*
 * Pioneer DJ XDJ-XZ machine: what the board file and the device models share.
 *
 * Adding a device model:
 *   1. a new file in this directory holding the device's state structure, its behaviour
 *      and its own type registration (DEFINE_TYPES); build_qemu.sh builds every .c
 *      file here, so there is no list to edit;
 *   2. its type name below;
 *   3. board.c creates it, puts it on its bus or in the memory map, and connects its lines.
 * A model's state is one structure and its registers are data; what an access does is a
 * switch over the register. A model refuses what it does not implement and counts the
 * refusal: it never answers with made-up data.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_H
#define HW_ARM_XDJ_XZ_H

/* PF0100 power-management chip: an I2C slave (pf0100.c) */
#define TYPE_XZ_PF0100 "xdj-xz-pf0100"
/* a panel microcontroller: an SPI peripheral that is a byte pipe to a chardev (mcu.c) */
#define TYPE_XZ_MCU "xdj-xz-mcu"
/* the SoC's graphics cores, stand-ins: the 2D core, the 3D core and the vector core
 * (vivante.c). Input line "powered": the supply of the core's power domain */
#define TYPE_XZ_GC320 "xdj-xz-gc320"
#define TYPE_XZ_GC2000 "xdj-xz-gc2000"
#define TYPE_XZ_GC355 "xdj-xz-gc355"
/* the SoC's APBH bridge DMA engine, which serves the NAND controller (apbh_dev.c around
 * the engine in apbh.c) */
#define TYPE_XZ_APBH "xdj-xz-apbh"
/* the SoC's NAND controller and BCH block with the deck's NAND chip (gpmi_dev.c around
 * gpmi.c, bch.c and nand.c). Property "apbh": the DMA engine; "image": the chip's cells */
#define TYPE_XZ_GPMI "xdj-xz-gpmi"
/* the SoC's fuse controller (ocotp_dev.c around ocotp.c). Property "fuses": a file of the
 * part's fuse words */
#define TYPE_XZ_OCOTP "xdj-xz-ocotp"
/* the SoC's temperature sensor (tempmon_dev.c around tempmon.c), laid over two words of
 * QEMU's clock model. Property "die-count": what the sensor reports */
#define TYPE_XZ_TEMPMON "xdj-xz-tempmon"
/* the SoC's general power controller (gpc_dev.c around gpc.c). Output line "pu-power":
 * whether the graphics and video domain has power; the cores in it take it as "powered" */
#define TYPE_XZ_GPC "xdj-xz-gpc"
/* the deck's Ethernet switch, its management side: the peer of the Ethernet controller's
 * MDIO port (rtl8309_dev.c around rtl8309.c). Property "fec": the controller; input line
 * "reset-n"; properties "link-0" to "link-7": each port's cable */
#define TYPE_XZ_RTL8309 "xdj-xz-rtl8309"
/* the SoC's first image processing unit, its registers: what a loader's display set-up
 * leaves and a kernel's hand-over reads (ipu_dev.c around ipu.c). Input line "reset": the
 * reset controller's; two interrupt lines, sync and error */
#define TYPE_XZ_IPU "xdj-xz-ipu"
/* the deck's sound path in the SoC: SSI1, SSI2, the audio mux and SDMA's channels for them,
 * with the mixer DSP's two links as the far end that clocks them (sound_dev.c around
 * sound.c). Property "chardev": where a capture of the far end goes */
#define TYPE_XZ_SOUND "xdj-xz-sound"
/* the SoC's first pulse-width modulator, PWM1: the panel's backlight (pwm_dev.c around
 * pwm.c) */
#define TYPE_XZ_PWM "xdj-xz-pwm"
/* the deck's touch controller, a TSC2007 on I2C3 at 0x48, with its resistive panel
 * (tsc2007_dev.c around tsc2007.c). Output line "penirq": low while touched. Property
 * "touch": the touch, set by a test */
#define TYPE_XZ_TSC2007 "xdj-xz-tsc2007"
/* the board's pull-up resistors on lines nothing on the machine drives (pullup.c). Output
 * lines "line": each high from the end of every reset */
#define TYPE_XZ_PULLUP "xdj-xz-pullup"
#define XZ_PULLUP_LINES 6
/* two machines' Ethernet on one wire: a net filter on a machine's user network, its stream
 * on a chardev joined to the other machine's (wire_dev.c around wire.c). Made by the board
 * when the machine's property "wire" names the chardev. Property "cut" */
#define TYPE_XZ_WIRE "xdj-xz-wire"
/* the boot host on a machine's network: a net filter on the user network that answers a boot
 * loader of ours with the network's file server, as the development host does on a unit's
 * network (boothost_dev.c around boothost.c). Made by the board when the machine's property
 * "boot-host" is on. Property "answered" */
#define TYPE_XZ_BOOTHOST "xdj-xz-boot-host"
/* the deck's USB-A hub, a TUSB4020BI: the hub on the SoC's second host port, and its SMBus
 * side at 0x44 on I2C1, which holds the hub off the port until released (tusb4020_dev.c
 * around tusb4020.c). Property "hub" of the SMBus side: the hub */
#define TYPE_XZ_HUB "xdj-xz-usb-hub"
#define TYPE_XZ_TUSB4020 "xdj-xz-tusb4020"
/* a class-compliant USB MIDI device for the USB-A port, no part of the board: plugged over
 * the monitor as a stick is (usb_midi_dev.c around usb_midi.c). Property "chardev": its
 * MIDI wire */
#define TYPE_XZ_USB_MIDI "xdj-xz-usb-midi"
/* the pad controller (iomuxc_dev.c around iomuxc.c): its 590 registers as storage, with the
 * part's reset values at a power-on, kept over any other reset. GPR2 has the LVDS bridge's channel modes, which a kernel reads to
 * tell a display a loader left running */
#define TYPE_XZ_IOMUXC "xdj-xz-iomuxc"
#define XZ_IOMUXC_ADDR 0x020e0000
/* what no model answers: a region under all the others that counts and lists the
 * addresses touched (void.c). Property "chardev": where the list goes */
#define TYPE_XZ_VOID "xdj-xz-void"
/* the SoC's peripheral space, from the end of the boot ROM to the start of memory */
#define XZ_VOID_BASE 0x00100000
#define XZ_VOID_SIZE 0x0ff00000
/* the SoC's DDR memory controller, one of two (mmdc_dev.c around mmdc.c) */
#define TYPE_XZ_MMDC "xdj-xz-mmdc"
/* the two controllers' registers (QEMU's header gives the name MMDC to the memory itself) */
#define XZ_MMDC0_ADDR 0x021b0000
#define XZ_MMDC1_ADDR 0x021b4000

/* Where QEMU's SoC header has no name. */
#define XZ_OCOTP_ADDR 0x021bc000
/* TEMPSENSE0 and TEMPSENSE1 with their aliases, and the silicon revision word, in the
 * anatop block */
#define XZ_TEMPMON_ADDR 0x020c8180
#define XZ_DIGPROG_ADDR 0x020c8260
/* i.MX 6Quad, silicon revision 1.5, as the unit reads:
 * xz-linux's xz docs, kernel/notes/board-values.md#soc-clocks-reset */
#define XZ_DIGPROG 0x00630005
/* The reset controller's words QEMU's model answers otherwise: the boot mode the unit was
 * started in (internal boot from NAND, as its pins and fuses give it), in SBMR1 and SBMR2:
 * xz-linux's xz docs, kernel/notes/board-values.md#soc-clocks-reset */
#define XZ_SRC_SCR 0x00
#define XZ_SRC_SBMR1 0x04
#define XZ_SRC_SBMR2 0x1c
/* GPR10: where the boot ROM notes, across the reset it then asks for, that the first copy
 * of the firmware failed and the second is to be started (the manual's "persistent" bit).
 * QEMU's model clears every word at a reset. */
#define XZ_SRC_GPR10 0x44
#define XZ_SBMR1 0x00000ac3
#define XZ_SBMR2 0x02000001
/* SCR bits the reference manual calls self-clearing, which QEMU's model keeps set: the
 * software resets of the graphics, video and vector graphics blocks (60.7.1) */
#define XZ_SRC_SCR_SELF_CLEARING ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 4))
/* the software reset of the first image processing unit, which the kernel polls until it
 * reads clear (60.7.1) */
#define XZ_SRC_SCR_IPU1_RST (1u << 3)

/*
 * What the NAND controller needs of the DMA engine's device: to be the peripheral behind
 * one of its channels, and to tell it when the chip has become ready.
 */
struct ApbhDevice;
struct ApbhMemory;
/* guest memory, for the models that are bus masters on it (the DMA engine, the BCH block) */
extern const struct ApbhMemory xz_guest_memory;
/* How many times the power controller has taken the main supply (mcu.c): a device on the
 * board that keeps its state over the SoC's reset resets when this has moved. */
uint32_t xz_supply_cycles(void);
char *xz_mcu_events(Object *obj, Error **errp);

void xz_apbh_attach(DeviceState *apbh, unsigned channel, const struct ApbhDevice *device,
                    void *opaque);
void xz_apbh_poke(DeviceState *apbh, unsigned channel);

#endif
