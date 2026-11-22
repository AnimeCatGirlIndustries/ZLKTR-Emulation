/*
 * Host tests of the links' frame check (machine/mcu_check.c): the CRC's standard check value,
 * and the power controller's two replies that the kernel's driver was seen to take (zlktr-xz,
 * kernel 02a7a410, QEMU 9428c0655582: "the power switch is on", "... is off"), against what
 * fails.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <string.h>
#include "mcu_check.h"
#include "check.h"

static void reply(uint8_t out[36], uint8_t power_switch)
{
    memset(out, 0, 36);
    out[27] = power_switch;
}

static void the_standard_check_value(void)
{
    CHECK(mcu_check_crc((const uint8_t *)"123456789", 9) == 0x906e);
    CHECK(mcu_check_crc((const uint8_t *)"", 0) == 0x0000);
}

/* The two replies the driver took: the switch on, ending c6 34 00 00; off, ending cd 70 00 00 */
static void the_replies_the_driver_took(void)
{
    uint8_t r[36];

    reply(r, 1);
    r[32] = 0xc6, r[33] = 0x34;
    CHECK(mcu_check_frame(r, 36));
    reply(r, 0);
    r[32] = 0xcd, r[33] = 0x70;
    CHECK(mcu_check_frame(r, 36));
}

/* What a machine with no peer stands: all zeros, which fails, as the driver finds */
static void what_fails(void)
{
    uint8_t r[36];

    memset(r, 0, sizeof(r));
    CHECK(!mcu_check_frame(r, 36));
    /* the on reply's check with the switch off */
    reply(r, 0);
    r[32] = 0xc6, r[33] = 0x34;
    CHECK(!mcu_check_frame(r, 36));
    /* any one bit turned in the good off reply */
    for (int byte = 0; byte < 34; byte++) {
        for (int bit = 0; bit < 8; bit++) {
            reply(r, 0);
            r[32] = 0xcd, r[33] = 0x70;
            r[byte] ^= (uint8_t)(1 << bit);
            CHECK(!mcu_check_frame(r, 36));
        }
    }
    CHECK(!mcu_check_frame(r, 3));
}

int main(void)
{
    RUN(the_standard_check_value);
    RUN(the_replies_the_driver_took);
    RUN(what_fails);
    return check_report("mcu_check");
}
