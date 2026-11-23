/*
 * The deck's Ethernet switch as its management port shows it: rtl8309.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "rtl8309.h"

const char *const rtl8309_count_name[RTL8309_COUNT_KINDS] = {
    [RTL8309_COUNT_READS] = "reads",
    [RTL8309_COUNT_WRITES] = "writes",
    [RTL8309_COUNT_IN_RESET] = "in-reset",
    [RTL8309_COUNT_OTHER_ADDRESS] = "other-address",
    [RTL8309_COUNT_NO_PAGE] = "no-page",
    [RTL8309_COUNT_STATUS_WRITES] = "status-writes",
    [RTL8309_COUNT_RESETS] = "resets",
};

static void rtl8309_reset_registers(Rtl8309 *s)
{
    s->select = 0;
    memset(s->phy_page, 0, sizeof(s->phy_page));
    memset(s->mac, 0, sizeof(s->mac));
    memset(s->phy, 0, sizeof(s->phy));
}

void rtl8309_power_on(Rtl8309 *s)
{
    memset(s, 0, sizeof(*s));
    s->released = true;
}

void rtl8309_reset(Rtl8309 *s)
{
    rtl8309_reset_registers(s);
    s->released = true;
}

void rtl8309_set_reset_line(Rtl8309 *s, bool high)
{
    if (s->released && !high) {
        rtl8309_reset_registers(s);
        s->count[RTL8309_COUNT_RESETS]++;
    }
    s->released = high;
}

/* The register an access reaches now, or NULL where the model holds none. */
static uint16_t *rtl8309_cell(Rtl8309 *s, unsigned address, unsigned reg)
{
    unsigned page;

    if (s->select & RTL8309_SELECT_PHY) {
        if (address >= RTL8309_PORTS) {
            return NULL;
        }
        page = s->phy_page[address] & RTL8309_PAGE_MASK;
        return page < RTL8309_PAGES ? &s->phy[page][address][reg] : NULL;
    }
    page = s->select & RTL8309_PAGE_MASK;
    if (page >= RTL8309_PAGES) {
        /* no page the switch has: a port shows its PHY page 0 (rtl8309.h) */
        return address < RTL8309_PORTS ? &s->phy[0][address][reg] : NULL;
    }
    return &s->mac[page][address][reg];
}

/* Whether the access reaches a port's status register. */
/* Whether a port's PHY page 0 is what an access to it reaches: through the PHY pages with
 * its page 0 chosen, or with the select showing no page the switch has (rtl8309.h). */
static bool rtl8309_phy_page0(const Rtl8309 *s, unsigned address)
{
    if (address >= RTL8309_PORTS) {
        return false;
    }
    if (s->select & RTL8309_SELECT_PHY) {
        return (s->phy_page[address] & RTL8309_PAGE_MASK) == 0;
    }
    return (s->select & RTL8309_PAGE_MASK) >= RTL8309_PAGES;
}

/* The registers of PHY page 0 a write does not change: the status and the identity. */
static bool rtl8309_is_status(const Rtl8309 *s, unsigned address, unsigned reg)
{
    return rtl8309_phy_page0(s, address) && (reg == RTL8309_STATUS_REGISTER || reg == 2 || reg == 3);
}

/* Whether the switch answers the access at all. */
static bool rtl8309_answers(Rtl8309 *s, unsigned address)
{
    if (address >= RTL8309_ADDRESSES) {
        s->count[RTL8309_COUNT_OTHER_ADDRESS]++;
        return false;
    }
    if (!s->released) {
        s->count[RTL8309_COUNT_IN_RESET]++;
        return false;
    }
    return true;
}

uint16_t rtl8309_read(Rtl8309 *s, unsigned address, unsigned reg)
{
    uint16_t *cell;

    reg %= RTL8309_REGISTERS;
    if (!rtl8309_answers(s, address)) {
        return RTL8309_NO_ANSWER;
    }
    s->count[RTL8309_COUNT_READS]++;
    if (reg == RTL8309_PAGE_REGISTER) {
        return address == RTL8309_SELECT_ADDRESS ? s->select : s->phy_page[address];
    }
    if (rtl8309_is_status(s, address, reg)) {
        if (reg == 2) {
            return RTL8309_ID1;
        }
        if (reg == 3) {
            return RTL8309_ID2;
        }
        return RTL8309_STATUS_BASE | (s->link[address] ? RTL8309_STATUS_LINK : 0);
    }
    cell = rtl8309_cell(s, address, reg);
    if (!cell) {
        s->count[RTL8309_COUNT_NO_PAGE]++;
        return 0;
    }
    return *cell;
}

void rtl8309_write(Rtl8309 *s, unsigned address, unsigned reg, uint16_t value)
{
    uint16_t *cell;

    reg %= RTL8309_REGISTERS;
    if (!rtl8309_answers(s, address)) {
        return;
    }
    s->count[RTL8309_COUNT_WRITES]++;
    if (reg == RTL8309_PAGE_REGISTER) {
        if (address == RTL8309_SELECT_ADDRESS) {
            s->select = value;
        } else {
            s->phy_page[address] = value;
        }
        return;
    }
    if (rtl8309_is_status(s, address, reg)) {
        s->count[RTL8309_COUNT_STATUS_WRITES]++;
        return;
    }
    cell = rtl8309_cell(s, address, reg);
    if (!cell) {
        s->count[RTL8309_COUNT_NO_PAGE]++;
        return;
    }
    *cell = value;
}

uint16_t rtl8309_ext0_mode(const Rtl8309 *s)
{
    return s->mac[RTL8309_EXT0_MODE_PAGE][RTL8309_EXT0_MODE_ADDRESS][RTL8309_EXT0_REGISTER];
}

uint16_t rtl8309_ext0_ability(const Rtl8309 *s)
{
    return s->mac[RTL8309_EXT0_ABILITY_PAGE][RTL8309_EXT0_ABILITY_ADDRESS][RTL8309_EXT0_REGISTER];
}
