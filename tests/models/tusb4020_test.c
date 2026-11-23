/*
 * Host tests of the USB-A hub's SMBus side (machine/tusb4020.c): held off its upstream port
 * from reset, released by the kernel driver's one write, the registers' reset values and
 * fixed bits, the SMBus reset, what is a guess.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "tusb4020.h"
#include "check.h"

static Tusb4020 t;

static void power_on(void)
{
    memset(&t, 0, sizeof(t));
    tusb4020_reset(&t);
}

static void write_reg(uint8_t offset, uint8_t value)
{
    tusb4020_write_begins(&t);
    tusb4020_write(&t, offset);
    tusb4020_write(&t, value);
}

static uint8_t read_reg(uint8_t offset)
{
    tusb4020_write_begins(&t);
    tusb4020_write(&t, offset);
    return tusb4020_read(&t);
}

static void from_reset_it_waits(void)
{
    power_on();
    CHECK(!tusb4020_released(&t));
    CHECK(read_reg(TUSB4020_STATUS) == TUSB4020_CFG_ACTIVE);
    CHECK(tusb4020_vendor(&t) == 0x0451 && tusb4020_product(&t) == 0x8027);
    CHECK(read_reg(TUSB4020_DEVICE_CONFIG) == 0x10);
}

/* drivers/usb/misc/tusb4020-smbus.c: i2c_smbus_write_byte_data(client, 0xf8, 1) */
static void the_drivers_write_releases_it(void)
{
    power_on();
    write_reg(TUSB4020_STATUS, TUSB4020_CFG_ACTIVE);
    CHECK(tusb4020_released(&t) && read_reg(TUSB4020_STATUS) == 0);
    CHECK(t.count[TUSB4020_COUNT_RELEASES] == 1);
    /* again, on resume: nothing more happens */
    write_reg(TUSB4020_STATUS, TUSB4020_CFG_ACTIVE);
    CHECK(tusb4020_released(&t) && t.count[TUSB4020_COUNT_RELEASES] == 1);
    /* a write of 0 does nothing; the reserved bits read 0 */
    power_on();
    write_reg(TUSB4020_STATUS, 0xfc);
    CHECK(!tusb4020_released(&t) && read_reg(TUSB4020_STATUS) == TUSB4020_CFG_ACTIVE);
}

static void the_smbus_reset_reloads_and_waits_again(void)
{
    power_on();
    write_reg(TUSB4020_PID_LSB, 0x99);
    write_reg(TUSB4020_STATUS, TUSB4020_CFG_ACTIVE);
    CHECK(tusb4020_released(&t) && tusb4020_product(&t) == 0x8099);
    write_reg(TUSB4020_STATUS, TUSB4020_SMBUS_RST);
    CHECK(!tusb4020_released(&t) && tusb4020_product(&t) == 0x8027);
    CHECK(read_reg(TUSB4020_STATUS) == TUSB4020_CFG_ACTIVE);
}

static void writes_run_on_and_fixed_bits_hold(void)
{
    power_on();
    /* the IDs in one write, offset then four bytes */
    tusb4020_write_begins(&t);
    tusb4020_write(&t, TUSB4020_VID_LSB);
    tusb4020_write(&t, 0x34);
    tusb4020_write(&t, 0x12);
    tusb4020_write(&t, 0x78);
    tusb4020_write(&t, 0x56);
    CHECK(tusb4020_vendor(&t) == 0x1234 && tusb4020_product(&t) == 0x5678);
    /* reads run on from the offset */
    tusb4020_write_begins(&t);
    tusb4020_write(&t, TUSB4020_VID_LSB);
    CHECK(tusb4020_read(&t) == 0x34 && tusb4020_read(&t) == 0x12 && tusb4020_read(&t) == 0x78);
    /* Device Configuration: bit 4 reads 1, bit 0 reads 0, whatever is written */
    write_reg(TUSB4020_DEVICE_CONFIG, 0x00);
    CHECK(read_reg(TUSB4020_DEVICE_CONFIG) == 0x10);
    write_reg(TUSB4020_DEVICE_CONFIG, 0xff);
    CHECK(read_reg(TUSB4020_DEVICE_CONFIG) == 0xfe);
}

/* a register whose page was not read: held as written, counted */
static void the_unread_registers_are_counted(void)
{
    power_on();
    write_reg(0x06, 0x03);
    CHECK(read_reg(0x06) == 0x03);
    CHECK(t.count[TUSB4020_COUNT_UNREAD] == 2);
    CHECK(read_reg(TUSB4020_VID_LSB) == 0x51 && t.count[TUSB4020_COUNT_UNREAD] == 2);
}

int main(void)
{
    RUN(from_reset_it_waits);
    RUN(the_drivers_write_releases_it);
    RUN(the_smbus_reset_reloads_and_waits_again);
    RUN(writes_run_on_and_fixed_bits_hold);
    RUN(the_unread_registers_are_counted);
    return check_report("tusb4020");
}
