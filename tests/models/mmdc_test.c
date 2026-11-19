/*
 * Host tests of the memory controller core (emulator/machine/mmdc.c): what software that
 * sets memory up waits for.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "mmdc.h"
#include "check.h"

static void power_on(Mmdc *m)
{
    memset(m, 0, sizeof(*m));
    mmdc_reset(m);
}

static void registers_keep_what_is_written(void)
{
    Mmdc m;

    power_on(&m);
    mmdc_write(&m, MMDC_MDCTL, 0x84190000);
    mmdc_write(&m, 0x80c, 0x001f0022);
    mmdc_write(&m, 0x8c0, 0x24921492);
    mmdc_write(&m, 0x040, 0x27);
    CHECK(mmdc_read(&m, MMDC_MDCTL) == 0x84190000 && mmdc_read(&m, 0x80c) == 0x001f0022);
    CHECK(mmdc_read(&m, 0x8c0) == 0x24921492 && mmdc_read(&m, 0x040) == 0x27);
    CHECK(m.count[MMDC_COUNT_NO_REGISTER] == 0);
}

static void a_configuration_request_is_acknowledged(void)
{
    Mmdc m;

    power_on(&m);
    mmdc_write(&m, MMDC_MDSCR, 0x00008000);
    CHECK(mmdc_read(&m, MMDC_MDSCR) == 0x0000c000);
    mmdc_write(&m, MMDC_MDSCR, 0x04008032);
    CHECK(mmdc_read(&m, MMDC_MDSCR) == 0x0400c032);
    mmdc_write(&m, MMDC_MDSCR, 0);
    CHECK(mmdc_read(&m, MMDC_MDSCR) == 0);
    /* the acknowledgement is the controller's to set */
    mmdc_write(&m, MMDC_MDSCR, MMDC_MDSCR_CON_ACK);
    CHECK(mmdc_read(&m, MMDC_MDSCR) == 0);
}

static void a_calibration_is_over_when_it_is_started_with_no_error(void)
{
    Mmdc m;

    power_on(&m);
    mmdc_write(&m, MMDC_MPZQHWCTRL, 0xa1390003 | MMDC_MPZQHWCTRL_ZQ_HW_FOR);
    CHECK(mmdc_read(&m, MMDC_MPZQHWCTRL) == (0xa1390003 & ~MMDC_MPZQHWCTRL_ZQ_HW_FOR));
    mmdc_write(&m, MMDC_MPWLGCR, 0x00000f01);
    CHECK(mmdc_read(&m, MMDC_MPWLGCR) == 0);
    mmdc_write(&m, MMDC_MPDGCTRL0, 0x90001000 | 0x0327);
    CHECK(mmdc_read(&m, MMDC_MPDGCTRL0) == 0x00000327);
    mmdc_write(&m, MMDC_MPRDDLHWCTL, 0x1f);
    mmdc_write(&m, MMDC_MPWRDLHWCTL, 0x10);
    CHECK(mmdc_read(&m, MMDC_MPRDDLHWCTL) == 0 && mmdc_read(&m, MMDC_MPWRDLHWCTL) == 0);
    mmdc_write(&m, MMDC_MPMUR0, 0x00000800);
    CHECK(mmdc_read(&m, MMDC_MPMUR0) == 0);
    mmdc_write(&m, MMDC_MDMISC, 0x00011740 | MMDC_MDMISC_RST);
    CHECK(mmdc_read(&m, MMDC_MDMISC) == 0x00011740);
    /* the dummy write and read the boot loader's own calibration uses */
    mmdc_write(&m, MMDC_MPSWDAR0, 1);
    CHECK(mmdc_read(&m, MMDC_MPSWDAR0) == 0);
    mmdc_write(&m, MMDC_MPSWDAR0, 2);
    CHECK(mmdc_read(&m, MMDC_MPSWDAR0) == MMDC_MPSWDAR0_EQUAL);
    CHECK(m.count[MMDC_COUNT_CALIBRATIONS] == 7);
}

static void power_saving_requests_are_acknowledged(void)
{
    Mmdc m;

    power_on(&m);
    mmdc_write(&m, MMDC_MAPSR, 0x00011007 | (1u << 21));
    CHECK(mmdc_read(&m, MMDC_MAPSR) == (0x00011007 | (1u << 21) | (1u << 25)));
    mmdc_write(&m, MMDC_MAPSR, 0x00011007);
    CHECK(mmdc_read(&m, MMDC_MAPSR) == 0x00011007);
}

static void what_is_no_register(void)
{
    Mmdc m;

    power_on(&m);
    CHECK(mmdc_read(&m, 0x044) == 0 && mmdc_read(&m, 0x414) == 0 && mmdc_read(&m, 0x8c4) == 0);
    mmdc_write(&m, 0x7fc, 1);
    mmdc_write(&m, 0x002, 1);
    CHECK(m.count[MMDC_COUNT_NO_REGISTER] == 5);
}

int main(void)
{
    RUN(registers_keep_what_is_written);
    RUN(a_configuration_request_is_acknowledged);
    RUN(a_calibration_is_over_when_it_is_started_with_no_error);
    RUN(power_saving_requests_are_acknowledged);
    RUN(what_is_no_register);
    return check_report("mmdc");
}
