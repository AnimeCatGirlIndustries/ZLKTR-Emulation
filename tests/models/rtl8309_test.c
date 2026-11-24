/*
 * Host tests of the Ethernet switch's management side (machine/rtl8309.c): the paging as
 * Realtek's accessors use it, the two registers the loaders write, the link the loaders
 * wait for, and what is not answered. The sequences are those of rtl8309n_reg_set/get and
 * rtl8309n_phyReg_get in the stock loader's rtl8309n_asicdrv.c.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "rtl8309.h"
#include "check.h"

/* static: the switch's register store is too large for some hosts' default stack frames
 * to be worth the risk, and every test powers it on */
static Rtl8309 hub;

/* rtl8309n_reg_get: select the MAC page, read */
static uint16_t mac_get(unsigned address, unsigned reg, unsigned page)
{
    uint16_t select = rtl8309_read(&hub, 8, 31);

    rtl8309_write(&hub, 8, 31, (select & ~(RTL8309_SELECT_PHY | RTL8309_PAGE_MASK)) | page);
    return rtl8309_read(&hub, address, reg);
}

/* rtl8309n_reg_set: PHY pages, park the address's PHY page, the MAC page, write */
static void mac_set(unsigned address, unsigned reg, unsigned page, uint16_t value)
{
    uint16_t word;

    rtl8309_write(&hub, 8, 31, 0x8000);
    word = rtl8309_read(&hub, address, 31);
    rtl8309_write(&hub, address, 31, (word & ~RTL8309_PAGE_MASK) | 0x0a);
    word = rtl8309_read(&hub, 8, 31);
    rtl8309_write(&hub, 8, 31, (word & ~(RTL8309_SELECT_PHY | RTL8309_PAGE_MASK)) | page);
    rtl8309_write(&hub, address, reg, value);
}

/* rtl8309n_phyReg_get: PHY pages, the port's page, read, back to MAC pages with ~0x8000 */
static uint16_t phy_get(unsigned address, unsigned reg, unsigned page)
{
    uint16_t word, value;

    rtl8309_write(&hub, 8, 31, 0x8000);
    word = rtl8309_read(&hub, address, 31);
    rtl8309_write(&hub, address, 31, (word & ~RTL8309_PAGE_MASK) | page);
    value = rtl8309_read(&hub, address, reg);
    rtl8309_write(&hub, 8, 31, 0x7fff);
    return value;
}

static void after_power_on_it_answers_with_zeroes(void)
{
    rtl8309_power_on(&hub);
    CHECK(hub.released);
    CHECK(rtl8309_read(&hub, 8, 31) == 0);
    CHECK(rtl8309_read(&hub, 3, 31) == 0);
    CHECK(mac_get(3, 16, 17) == 0 && mac_get(8, 16, 0) == 0);
    CHECK(rtl8309_ext0_mode(&hub) == 0 && rtl8309_ext0_ability(&hub) == 0);
}

/* What both loaders do: Ext0 to RMII with the other bits kept, then its ability forced. */
static void the_loaders_force_ext0(void)
{
    uint16_t mode, ability;

    rtl8309_power_on(&hub);
    hub.mac[17][3][16] = 0x00f4;
    hub.mac[0][8][16] = 0xab70;
    mode = mac_get(3, 16, 17);
    CHECK(mode == 0x00f4);
    mac_set(3, 16, 17, (mode & ~RTL8309_EXT0_MODE_MASK) | RTL8309_EXT0_MODE_RMII);
    CHECK(mac_get(3, 16, 17) == 0x00f3);
    ability = mac_get(8, 16, 0);
    CHECK(ability == 0xab70);
    mac_set(8, 16, 0, (ability & ~0x00ffu) | 0x000f);
    CHECK(mac_get(8, 16, 0) == 0xab0f);
    CHECK(rtl8309_ext0_mode(&hub) == 0x00f3 && rtl8309_ext0_ability(&hub) == 0xab0f);
    /* the write parked address 3's PHY page and left the select on the last MAC page */
    CHECK(hub.phy_page[3] == 0x000a && hub.phy_page[8 - 1] == 0);
    CHECK(rtl8309_read(&hub, 8, 31) == 0x0000);
}

/* The same register number in another page, or seen as a PHY register, is another register. */
static void pages_are_separate(void)
{
    rtl8309_power_on(&hub);
    mac_set(3, 16, 17, 0x1111);
    mac_set(3, 16, 0, 0x2222);
    CHECK(mac_get(3, 16, 17) == 0x1111 && mac_get(3, 16, 0) == 0x2222 && mac_get(3, 16, 1) == 0);
    CHECK(mac_get(4, 16, 17) == 0);
    /* PHY page 0 of address 3 */
    rtl8309_write(&hub, 8, 31, 0x8000);
    rtl8309_write(&hub, 3, 31, 0);
    CHECK(rtl8309_read(&hub, 3, 16) == 0);
    rtl8309_write(&hub, 3, 16, 0x3333);
    rtl8309_write(&hub, 3, 31, 5);
    CHECK(rtl8309_read(&hub, 3, 16) == 0);
    CHECK(phy_get(3, 16, 0) == 0x3333);
    CHECK(mac_get(3, 16, 17) == 0x1111);
}

/* The loaders wait for the cable on port 0: bit 2 of register 1 in PHY page 0. */
static void the_link_wait_sees_the_cable(void)
{
    rtl8309_power_on(&hub);
    CHECK(phy_get(0, 1, 0) == 0x7801);
    /* phyReg_get leaves the select at 0x7fff: MAC pages, a page the switch has not */
    CHECK(rtl8309_read(&hub, 8, 31) == 0x7fff);
    hub.link[0] = true;
    /* the unit's port 0 with its link: 0x7805 */
    CHECK(phy_get(0, 1, 0) == 0x7805);
    CHECK((phy_get(1, 1, 0) & RTL8309_STATUS_LINK) == 0);
    hub.link[0] = false;
    CHECK((phy_get(0, 1, 0) & RTL8309_STATUS_LINK) == 0);
    /* the status register is not written, and register 1 of another page is a plain one */
    rtl8309_write(&hub, 8, 31, 0x8000);
    rtl8309_write(&hub, 0, 31, 0);
    rtl8309_write(&hub, 0, 1, 0xffff);
    CHECK(rtl8309_read(&hub, 0, 1) == 0x7801 && hub.count[RTL8309_COUNT_STATUS_WRITES] == 1);
    rtl8309_write(&hub, 0, 31, 2);
    rtl8309_write(&hub, 0, 1, 0x1234);
    CHECK(rtl8309_read(&hub, 0, 1) == 0x1234);
    /* seen through MAC page 0, address 0 register 1 is not the status register */
    CHECK(mac_get(0, 1, 0) == 0);
}

static void what_it_does_not_hold_reads_zero_and_is_counted(void)
{
    rtl8309_power_on(&hub);
    /* MAC page 0xff, where phyReg_get leaves the select: a port shows its PHY page 0 there
     * (the stock kernel's scan), and address 8, which has no PHY, holds nothing */
    rtl8309_write(&hub, 8, 31, 0x7fff);
    rtl8309_write(&hub, 3, 16, 0x5555);
    CHECK(rtl8309_read(&hub, 3, 16) == 0x5555 && hub.count[RTL8309_COUNT_NO_PAGE] == 0);
    rtl8309_write(&hub, 8, 16, 0x5555);
    CHECK(rtl8309_read(&hub, 8, 16) == 0);
    CHECK(hub.count[RTL8309_COUNT_NO_PAGE] == 2);
    /* the parked PHY page */
    rtl8309_write(&hub, 8, 31, 0x8000);
    rtl8309_write(&hub, 3, 31, 0x0a);
    CHECK(rtl8309_read(&hub, 3, 16) == 0);
    /* a PHY page above 17, and address 8, which is no port */
    rtl8309_write(&hub, 3, 31, 18);
    CHECK(rtl8309_read(&hub, 3, 16) == 0);
    CHECK(rtl8309_read(&hub, 8, 16) == 0);
    CHECK(hub.count[RTL8309_COUNT_NO_PAGE] == 4);
    /* an address that is not the switch's */
    CHECK(rtl8309_read(&hub, 9, 1) == 0xffff && rtl8309_read(&hub, 31, 31) == 0xffff);
    rtl8309_write(&hub, 9, 31, 0);
    CHECK(hub.count[RTL8309_COUNT_OTHER_ADDRESS] == 3);
    CHECK(rtl8309_read(&hub, 8, 31) == 0x8000);
}

static void held_in_reset_it_does_not_answer_and_forgets(void)
{
    rtl8309_power_on(&hub);
    mac_set(3, 16, 17, 0x0003);
    mac_set(8, 16, 0, 0x000f);
    hub.link[0] = true;
    rtl8309_set_reset_line(&hub, false);
    CHECK(hub.count[RTL8309_COUNT_RESETS] == 1);
    CHECK(rtl8309_read(&hub, 8, 31) == 0xffff);
    rtl8309_write(&hub, 8, 31, 0x8000);
    CHECK(hub.count[RTL8309_COUNT_IN_RESET] == 2);
    /* low again while low is no second reset */
    rtl8309_set_reset_line(&hub, false);
    CHECK(hub.count[RTL8309_COUNT_RESETS] == 1);
    rtl8309_set_reset_line(&hub, true);
    CHECK(rtl8309_read(&hub, 8, 31) == 0);
    CHECK(rtl8309_ext0_mode(&hub) == 0 && rtl8309_ext0_ability(&hub) == 0);
    CHECK(hub.phy_page[3] == 0);
    /* the cable is not the switch's to forget */
    CHECK(phy_get(0, 1, 0) & RTL8309_STATUS_LINK);
    /* high while high changes nothing */
    mac_set(3, 16, 17, 0x0003);
    rtl8309_set_reset_line(&hub, true);
    CHECK(rtl8309_ext0_mode(&hub) == 0x0003);
    /* a reset of the board: the registers forgotten, the line released, the cable kept */
    rtl8309_set_reset_line(&hub, false);
    rtl8309_reset(&hub);
    CHECK(hub.released && rtl8309_read(&hub, 8, 31) == 0 && rtl8309_ext0_mode(&hub) == 0);
    CHECK(hub.link[0] && hub.count[RTL8309_COUNT_RESETS] == 2);
}

/* The stock 3.0 kernel's FEC driver, after a loader that left the select at 0x7fff: it reads
 * the identity (registers 2 and 3) at every MDIO address and takes the first neither 0 nor all
 * ones, then reads its status. Port 0 answers as on the unit: an identity, and 0x7805 with
 * its link; past the switch's addresses nothing answers. */
static void the_stock_kernels_phy_scan_finds_port_0(void)
{
    rtl8309_power_on(&hub);
    hub.link[0] = true;
    rtl8309_write(&hub, 8, 31, 0x7fff);
    for (unsigned address = 0; address < RTL8309_PORTS; address++) {
        CHECK(rtl8309_read(&hub, address, 2) == RTL8309_ID1 && rtl8309_read(&hub, address, 3) == RTL8309_ID2);
    }
    /* port 0's identity as read on the unit */
    CHECK(rtl8309_read(&hub, 0, 2) == 0x001c && rtl8309_read(&hub, 0, 3) == 0xc860);
    CHECK(rtl8309_read(&hub, 0, 1) == 0x7805);
    CHECK(rtl8309_read(&hub, 1, 1) == 0x7801);
    /* the identity is not written */
    rtl8309_write(&hub, 0, 2, 0x1234);
    CHECK(rtl8309_read(&hub, 0, 2) == RTL8309_ID1);
    /* address 8 has no PHY; above it, no device */
    CHECK(rtl8309_read(&hub, 8, 2) == 0);
    CHECK(rtl8309_read(&hub, 9, 2) == RTL8309_NO_ANSWER);
    /* the generic PHY driver's other reads of port 0 reach its PHY page 0, as with the PHY
     * pages chosen */
    rtl8309_write(&hub, 0, 0, 0x2100);
    rtl8309_write(&hub, 8, 31, 0x8000);
    rtl8309_write(&hub, 0, 31, 0);
    CHECK(rtl8309_read(&hub, 0, 0) == 0x2100);
}

int main(void)
{
    RUN(after_power_on_it_answers_with_zeroes);
    RUN(the_loaders_force_ext0);
    RUN(pages_are_separate);
    RUN(the_link_wait_sees_the_cable);
    RUN(what_it_does_not_hold_reads_zero_and_is_counted);
    RUN(held_in_reset_it_does_not_answer_and_forgets);
    RUN(the_stock_kernels_phy_scan_finds_port_0);
    return check_report("rtl8309");
}
