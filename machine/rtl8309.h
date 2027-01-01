/*
 * The deck's Ethernet switch, a Realtek RTL8309M, as its management port (MDIO) shows it:
 * nine addresses (0 to 8) of 32 registers, paged. The SoC's Ethernet controller is wired to
 * the switch's external MAC port ("Ext0") over RMII, and the loaders write two registers
 * to force that port to RMII at 100 Mbit/s, full duplex, link up.
 *
 * This is the register side alone, with no QEMU in it and no time: no frames, no ports
 * that forward. What the model does not hold is answered with zero and counted: see
 * Rtl8309Count.
 *
 * Paging, from Realtek's own accessors (rtl8309n_reg_set/get, rtl8309n_phyReg_set/get in
 * the stock loader's drivers/net/rtl8309n_asicdrv.c; pioneerdj_xdj_xz/BUILD/u-boot-2009.08 in
 * the XDJ-XZ GPL release, pioneerdj_xdj_xz.tar.bz2):
 *   - address 8, register 31 is the select: bit 15 set shows each address's PHY pages,
 *     clear shows the MAC page named by its low byte (0 to 17);
 *   - register 31 of an address 0 to 7 holds that port's PHY page in its low byte;
 *   - every other register is the one of the page selected at the time of the access.
 *
 * Measured on the unit: a port's status register (register 1 of PHY page 0) with its link
 * up reads 0x7805 (10 and 100 Mbit/s in both duplexes, no auto-negotiation ability,
 * extended registers, link): the stock kernel's generic PHY driver read it at port 0
 * (its boot log on the unit, read at a bench sitting, November 2026). Without the link the
 * link bit is clear, 0x7801; the
 * link bit does not latch.
 *
 * Measured on the unit, port 0's identity (registers 2 and 3 of PHY page 0): 0x001c, 0xc860
 * (Realtek's identifier), read by ZLKTR-Services' tools/mii_read under the stock capture
 * image on 2026-11-24, which the 3.0 FEC driver, taking the first MDIO address with an
 * identity neither 0 nor all ones, attaches at address 0. The same reading gave the status
 * as 0x782d: auto-negotiation able and complete, where the stock kernel's boot read 0x7805;
 * what the stock software did in between is not known, and the model keeps the boot's value.
 *
 * Not known, and so assumed (there is no data sheet in any of our trees; docs/spec/parity.md
 * lists these as differences):
 *   - every register reads zero after a reset, the select included. So Ext0's mode
 *     (address 3, register 16, MAC page 17, bits 2:0) is 0, "disabled", and its ability
 *     (address 8, register 16, MAC page 0) is 0 until a loader writes them;
 *   - that every port has port 0's identity (only port 0 was read);
 *   - a register keeps all sixteen bits written to it; none is read-only but the status
 *     register and the identity;
 *   - with the select showing no page the switch has (bit 15 clear and a MAC page above 17,
 *     0x7fff as Realtek's accessors leave it), each port shows its PHY page 0: the unit's
 *     stock kernel, booted after a loader that leaves the select so, read port 0's status as
 *     0x7805 and found its identity nonzero (the same boot log), which it
 *     could not have through a MAC page the switch has not got. Inferred, not read directly;
 *   - held in reset the switch does not answer: a read gives 0xffff, as an undriven bus.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_RTL8309_H
#define HW_ARM_XDJ_XZ_RTL8309_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    RTL8309_ADDRESSES = 9,
    RTL8309_PORTS = 8,
    RTL8309_REGISTERS = 32,
    /* MAC pages and PHY pages 0 to 17 (Realtek's RTL8309N_PAGE_NUMBER is 18) */
    RTL8309_PAGES = 18,
    RTL8309_SELECT_ADDRESS = 8,
    RTL8309_PAGE_REGISTER = 31,
    RTL8309_STATUS_REGISTER = 1,
    /* Ext0's interface mode and its forced ability */
    RTL8309_EXT0_MODE_ADDRESS = 3,
    RTL8309_EXT0_MODE_PAGE = 17,
    RTL8309_EXT0_ABILITY_ADDRESS = 8,
    RTL8309_EXT0_ABILITY_PAGE = 0,
    RTL8309_EXT0_REGISTER = 16,
};

#define RTL8309_SELECT_PHY (1u << 15)
#define RTL8309_PAGE_MASK 0x00ffu
#define RTL8309_STATUS_BASE 0x7801u
#define RTL8309_STATUS_LINK (1u << 2)
/* the identity, measured (above) */
#define RTL8309_ID1 0x001cu
#define RTL8309_ID2 0xc860u
#define RTL8309_EXT0_MODE_MASK 0x0007u
#define RTL8309_EXT0_MODE_RMII 0x0003u
#define RTL8309_NO_ANSWER 0xffffu

typedef enum {
    /* accesses while the switch answers */
    RTL8309_COUNT_READS,
    RTL8309_COUNT_WRITES,
    /* accesses while it is held in reset: not answered */
    RTL8309_COUNT_IN_RESET,
    /* an address above 8: not the switch's, not answered */
    RTL8309_COUNT_OTHER_ADDRESS,
    /* a register in a page above 17, or a PHY page of address 8: reads zero, a write is dropped */
    RTL8309_COUNT_NO_PAGE,
    /* a write to a port's status register or its identity: dropped */
    RTL8309_COUNT_STATUS_WRITES,
    /* the reset line taken low */
    RTL8309_COUNT_RESETS,
    RTL8309_COUNT_KINDS,
} Rtl8309Count;

extern const char *const rtl8309_count_name[RTL8309_COUNT_KINDS];

typedef struct Rtl8309 {
    /* the reset line's level: low holds the switch in reset */
    bool released;
    /* address 8, register 31 */
    uint16_t select;
    /* register 31 of addresses 0 to 7 */
    uint16_t phy_page[RTL8309_PORTS];
    uint16_t mac[RTL8309_PAGES][RTL8309_ADDRESSES][RTL8309_REGISTERS];
    uint16_t phy[RTL8309_PAGES][RTL8309_PORTS][RTL8309_REGISTERS];
    /* each port's cable: an input, kept over a reset */
    bool link[RTL8309_PORTS];
    uint32_t count[RTL8309_COUNT_KINDS];
} Rtl8309;

/* Power on: the registers at their reset values, the reset line released, no cable. */
void rtl8309_power_on(Rtl8309 *s);
/* A reset of the whole board: the registers at their reset values and the reset line
 * released (the SoC's pin is an input again, and its pad pulls up). The cables stay. */
void rtl8309_reset(Rtl8309 *s);
/* The reset line. Taken low, the registers go to their reset values. */
void rtl8309_set_reset_line(Rtl8309 *s, bool high);
uint16_t rtl8309_read(Rtl8309 *s, unsigned address, unsigned reg);
void rtl8309_write(Rtl8309 *s, unsigned address, unsigned reg, uint16_t value);
/* What the loaders set, read without touching the select. */
uint16_t rtl8309_ext0_mode(const Rtl8309 *s);
uint16_t rtl8309_ext0_ability(const Rtl8309 *s);

#endif
