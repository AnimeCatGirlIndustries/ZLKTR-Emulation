/*
 * Host test of the NAND chip model (../nand.c): the chip driven one bus cycle at a time.
 *   cc -std=c11 -Wall -Wextra -Werror -DXZ_HOST_TEST -I emulator/machine \
 *      emulator/machine/nand.c tests/unit/emulator_models/nand_test.c -o nand_test && ./nand_test
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>

#include "nand.h"
#include "check.h"

static Nand chip;
static uint8_t *image;
static uint64_t now;

static void power(const NandConfig *config)
{
    nand_power_on(&chip, config, image);
}

static void blank(void)
{
    memset(image, 0xff, nand_image_size(&nand_mx30lf2g18ac));
}

static void cmd(uint8_t opcode)
{
    nand_command(&chip, opcode, now);
}

static void addr(uint8_t value)
{
    nand_address(&chip, value, now);
}

static uint8_t rd(void)
{
    return nand_data_out(&chip, now);
}

static void wr(uint8_t value)
{
    nand_data_in(&chip, value, now);
}

static void addr5(uint32_t column, uint32_t row)
{
    addr(column & 0xff);
    addr(column >> 8);
    addr(row & 0xff);
    addr((row >> 8) & 0xff);
    addr(row >> 16);
}

static void addr3(uint32_t row)
{
    addr(row & 0xff);
    addr((row >> 8) & 0xff);
    addr(row >> 16);
}

static void read_page(uint32_t column, uint32_t row)
{
    cmd(NAND_CMD_READ);
    addr5(column, row);
    cmd(NAND_CMD_READ_CONFIRM);
}

static uint8_t *cell(uint32_t row, uint32_t column)
{
    return image + (size_t)row * NAND_PAGE_RAW + column;
}

static uint32_t counted(NandCount what)
{
    return chip.count[what];
}

static uint32_t counted_all(void)
{
    uint32_t total = 0;

    for (int i = 0; i < NAND_COUNT_KINDS; i++) {
        total += chip.count[i];
    }
    return total;
}

/* A fresh chip that has been reset, as every host does first. */
static void start(void)
{
    now = 0;
    power(&nand_mx30lf2g18ac);
    cmd(NAND_CMD_RESET);
}

static void test_identity(void)
{
    static const uint8_t id[5] = { 0xc2, 0xda, 0x90, 0x95, 0x06 };
    const uint8_t *p = nand_mx30lf2g18ac.param;

    CHECK(nand_image_size(&nand_mx30lf2g18ac) == 276824064u);
    /* the page's stored checksum is the one a host computes */
    CHECK(nand_onfi_crc(p) == (p[254] | (p[255] << 8)));
    CHECK(memcmp(p + 44, "MX30LF2G18AC        ", 20) == 0);
    CHECK(memcmp(p + 32, "MACRONIX    ", 12) == 0);
    CHECK((p[80] | (p[81] << 8)) == 2048 && p[84] == 64 && p[92] == 64);
    CHECK((p[96] | (p[97] << 8)) == 2048 && p[101] == 0x23 && p[112] == 4);

    start();
    cmd(NAND_CMD_READ_ID);
    addr(0x00);
    for (int i = 0; i < 5; i++) {
        CHECK(rd() == id[i]);
    }
    CHECK(counted_all() == 0);
    /* the datasheet says nothing of a sixth byte */
    CHECK(rd() == 0xff && counted(NAND_COUNT_READ_PAST_END) == 1);

    cmd(NAND_CMD_READ_ID);
    addr(0x20);
    CHECK(rd() == 'O' && rd() == 'N' && rd() == 'F' && rd() == 'I');
    CHECK(rd() == 0xff && counted(NAND_COUNT_READ_PAST_END) == 2);

    /* only 00h and 20h are addresses of the ID */
    cmd(NAND_CMD_READ_ID);
    addr(0x40);
    CHECK(counted(NAND_COUNT_ADDRESS_OUT_OF_RANGE) == 1);
    CHECK(rd() == 0xff && counted(NAND_COUNT_STRAY_READ) == 1);
}

static void test_id_byte_by_byte_and_whole(void)
{
    /* one client reads the ID a byte per transfer, another all at once: the chip sees
     * the same cycles either way, and other commands' absence between them */
    start();
    cmd(NAND_CMD_READ_ID);
    addr(0x00);
    CHECK(rd() == 0xc2);
    CHECK(rd() == 0xda);
    cmd(NAND_CMD_READ_ID);
    addr(0x00);
    CHECK(rd() == 0xc2);
    CHECK(counted_all() == 0);
}

static void test_parameter_page(void)
{
    const uint8_t *p = nand_mx30lf2g18ac.param;

    start();
    cmd(NAND_CMD_PARAM_PAGE);
    addr(0x00);
    for (int copy = 0; copy < 3; copy++) {
        for (int i = 0; i < 256; i++) {
            CHECK(rd() == p[i]);
        }
    }
    CHECK(counted_all() == 0);
    CHECK(rd() == 0xff && counted(NAND_COUNT_READ_PAST_END) == 1);

    /* change the read position inside the copies */
    cmd(NAND_CMD_RANDOM_OUT);
    addr(44);
    addr(1); /* 256 + 44: the model string of the second copy */
    cmd(NAND_CMD_RANDOM_OUT_CONFIRM);
    CHECK(rd() == 'M' && rd() == 'X' && rd() == '3');
}

static void test_page_read(void)
{
    uint32_t row = 5 * 64 + 7;

    blank();
    for (int i = 0; i < NAND_PAGE_RAW; i++) {
        *cell(row, i) = (uint8_t)(i * 7 + 3);
    }
    start();
    read_page(0, row);
    for (int i = 0; i < NAND_PAGE_RAW; i++) {
        CHECK(rd() == (uint8_t)(i * 7 + 3));
    }
    CHECK(counted_all() == 0);
    CHECK(rd() == 0xff && counted(NAND_COUNT_READ_PAST_END) == 1);

    /* from a column: the first spare byte, where a bad-block mark lives */
    *cell(row, 2048) = 0x00;
    read_page(2048, row);
    CHECK(rd() == 0x00);
    CHECK(rd() == (uint8_t)(2049 * 7 + 3));

    /* the neighbours were not read */
    read_page(0, row + 1);
    CHECK(rd() == 0xff);

    /* change column within the page in the register */
    read_page(0, row);
    cmd(NAND_CMD_RANDOM_OUT);
    addr(100);
    addr(0);
    cmd(NAND_CMD_RANDOM_OUT_CONFIRM);
    CHECK(rd() == (uint8_t)(100 * 7 + 3));
}

static void test_status_poll_then_back_to_data(void)
{
    uint32_t row = 9;

    blank();
    *cell(row, 0) = 0x11;
    *cell(row, 1) = 0x22;
    start();
    read_page(0, row);
    cmd(NAND_CMD_STATUS);
    CHECK(rd() == 0xe0);
    CHECK(rd() == 0xe0);
    /* a bare read command returns to the data */
    cmd(NAND_CMD_READ);
    CHECK(rd() == 0x11);
    CHECK(rd() == 0x22);
    /* and again from where it had got to */
    cmd(NAND_CMD_STATUS);
    CHECK(rd() == 0xe0);
    cmd(NAND_CMD_READ);
    CHECK(rd() == 0xff);
    CHECK(counted_all() == 0);
}

static void program_page(uint32_t column, uint32_t row, const uint8_t *data, int length)
{
    cmd(NAND_CMD_PROGRAM);
    addr5(column, row);
    for (int i = 0; i < length; i++) {
        wr(data[i]);
    }
    cmd(NAND_CMD_PROGRAM_CONFIRM);
}

static void test_program(void)
{
    static const uint8_t a[4] = { 0xf0, 0x0f, 0xaa, 0xff };
    static const uint8_t b[4] = { 0x3c, 0xff, 0x55, 0x0f };
    uint32_t row = 3 * 64;

    blank();
    start();
    program_page(0, row, a, 4);
    cmd(NAND_CMD_STATUS);
    CHECK(rd() == 0xe0);
    CHECK(*cell(row, 0) == 0xf0 && *cell(row, 1) == 0x0f && *cell(row, 2) == 0xaa);
    /* bytes not given stay as they were */
    CHECK(*cell(row, 3) == 0xff && *cell(row, 4) == 0xff && *cell(row, 2111) == 0xff);

    /* a second program can only clear bits */
    program_page(0, row, b, 4);
    CHECK(*cell(row, 0) == 0x30 && *cell(row, 1) == 0x0f);
    CHECK(*cell(row, 2) == 0x00 && *cell(row, 3) == 0x0f);

    /* data at a column, then more at another: a mark in the spare area */
    cmd(NAND_CMD_PROGRAM);
    addr5(10, row + 1);
    wr(0x12);
    cmd(NAND_CMD_RANDOM_IN);
    addr(0x00);
    addr(0x08); /* column 2048 */
    wr(0x00);
    cmd(NAND_CMD_PROGRAM_CONFIRM);
    CHECK(*cell(row + 1, 10) == 0x12 && *cell(row + 1, 2048) == 0x00);
    CHECK(*cell(row + 1, 11) == 0xff && *cell(row + 1, 2049) == 0xff);
    CHECK(counted_all() == 0);

    /* read it back through the chip */
    read_page(0, row);
    CHECK(rd() == 0x30 && rd() == 0x0f && rd() == 0x00 && rd() == 0x0f);

    /* what that read left in the page register is not programmed into another page */
    program_page(8, row + 3, a, 1);
    CHECK(*cell(row + 3, 8) == 0xf0);
    CHECK(*cell(row + 3, 0) == 0xff && *cell(row + 3, 1) == 0xff && *cell(row + 3, 2) == 0xff);
    CHECK(counted_all() == 0);

    /* a byte past the page buffer is dropped */
    cmd(NAND_CMD_PROGRAM);
    addr5(2111, row + 4);
    wr(0x7f);
    wr(0x00);
    cmd(NAND_CMD_PROGRAM_CONFIRM);
    CHECK(*cell(row + 4, 2111) == 0x7f && counted(NAND_COUNT_WRITE_PAST_END) == 1);
}

static void test_program_rules_are_noted(void)
{
    static const uint8_t d[1] = { 0xfe };
    uint32_t row = 20 * 64;

    blank();
    start();
    /* four programs of a page are allowed; the fifth is done and noted */
    for (int i = 0; i < 4; i++) {
        program_page(i, row + 5, d, 1);
    }
    CHECK(counted_all() == 0);
    program_page(4, row + 5, d, 1);
    CHECK(counted(NAND_COUNT_PROGRAM_OVER_LIMIT) == 1 && *cell(row + 5, 4) == 0xfe);

    /* a page below one already programmed in the block: done and noted */
    program_page(0, row + 2, d, 1);
    CHECK(counted(NAND_COUNT_PROGRAM_OUT_OF_ORDER) == 1 && *cell(row + 2, 0) == 0xfe);
    /* above is in order */
    program_page(0, row + 6, d, 1);
    CHECK(counted(NAND_COUNT_PROGRAM_OUT_OF_ORDER) == 1);

    /* an erase starts both counts over */
    cmd(NAND_CMD_ERASE);
    addr3(row);
    cmd(NAND_CMD_ERASE_CONFIRM);
    program_page(0, row, d, 1);
    program_page(0, row + 5, d, 1);
    CHECK(counted(NAND_COUNT_PROGRAM_OUT_OF_ORDER) == 1);
    CHECK(counted(NAND_COUNT_PROGRAM_OVER_LIMIT) == 1);
}

static void test_erase(void)
{
    uint32_t block = 100;
    uint32_t first = block * 64;

    memset(image, 0x00, nand_image_size(&nand_mx30lf2g18ac));
    start();
    cmd(NAND_CMD_ERASE);
    addr3(first + 17); /* the page bits are sent and do not matter */
    cmd(NAND_CMD_ERASE_CONFIRM);
    cmd(NAND_CMD_STATUS);
    CHECK(rd() == 0xe0);
    CHECK(*cell(first, 0) == 0xff && *cell(first + 63, 2111) == 0xff);
    for (uint32_t row = first; row < first + 64; row++) {
        for (int i = 0; i < NAND_PAGE_RAW; i += 97) {
            CHECK(*cell(row, i) == 0xff);
        }
    }
    /* the blocks either side are untouched */
    CHECK(*cell(first - 1, 2111) == 0x00 && *cell(first + 64, 0) == 0x00);
    CHECK(counted_all() == 0);
}

static void test_cache_read_as_the_boot_loader_does(void)
{
    /* pages 62 and 63 of block 4 and page 0 of block 5: across a block boundary */
    uint32_t row = 4 * 64 + 62;

    blank();
    for (uint32_t i = 0; i < 4; i++) {
        *cell(row + i, 0) = (uint8_t)(0xa0 + i);
        *cell(row + i, 2047) = (uint8_t)(0xb0 + i);
    }
    start();
    read_page(0, row);
    /* each cache read command comes with two address bytes the chip has no use for */
    cmd(NAND_CMD_CACHE_READ);
    addr(0x00);
    addr(0x00);
    CHECK(rd() == 0xa0); /* the page the read addressed */
    cmd(NAND_CMD_CACHE_READ);
    addr(0x00);
    addr(0x00);
    CHECK(rd() == 0xa1);
    for (int i = 1; i < 2047; i++) {
        (void)rd();
    }
    CHECK(rd() == 0xb1);
    cmd(NAND_CMD_CACHE_READ_END);
    addr(0x00);
    addr(0x00);
    CHECK(rd() == 0xa2); /* block 5, page 0 */
    CHECK(counted(NAND_COUNT_STRAY_ADDRESS) == 6);
    CHECK(counted_all() == 6);

    /* the end command ended it */
    cmd(NAND_CMD_CACHE_READ);
    CHECK(counted(NAND_COUNT_OUT_OF_SEQUENCE) == 1);

    /* nor is there a cache read without a read first */
    start();
    cmd(NAND_CMD_CACHE_READ);
    CHECK(counted(NAND_COUNT_OUT_OF_SEQUENCE) == 1);

    /* not past the last page of the chip */
    read_page(0, NAND_PAGES_MAX - 1);
    cmd(NAND_CMD_CACHE_READ);
    CHECK(counted_all() == 1);
    cmd(NAND_CMD_CACHE_READ);
    CHECK(counted(NAND_COUNT_ADDRESS_OUT_OF_RANGE) == 1);
}

static void test_busy(void)
{
    static const uint8_t d[1] = { 0x00 };

    blank();
    now = 1000;
    power(&nand_mx30lf2g18ac_timed);
    cmd(NAND_CMD_RESET);
    CHECK(!nand_ready(&chip, now) && nand_ready_at(&chip) == 1000 + 500000);
    cmd(NAND_CMD_STATUS);
    CHECK(rd() == 0x80); /* busy: only write-protect is valid */
    now += 500000;
    CHECK(nand_ready(&chip, now) && rd() == 0xe0);

    /* a read: busy for the page transfer, data after it */
    *cell(3, 0) = 0x5a;
    read_page(0, 3);
    CHECK(!nand_ready(&chip, now));
    CHECK(rd() == 0xff && counted(NAND_COUNT_STRAY_READ) == 1);
    now += 25000;
    CHECK(rd() == 0x5a);

    /* a program: every command but status and reset is refused until it ends */
    program_page(0, 64, d, 1);
    CHECK(!nand_ready(&chip, now) && nand_ready_at(&chip) == now + 600000);
    cmd(NAND_CMD_READ_ID);
    CHECK(counted(NAND_COUNT_COMMAND_WHILE_BUSY) == 1);
    addr(0x00);
    CHECK(counted(NAND_COUNT_STRAY_ADDRESS) == 1);
    cmd(NAND_CMD_STATUS);
    CHECK(rd() == 0x80);
    now += 600000;
    CHECK(rd() == 0xe0);
    CHECK(*cell(64, 0) == 0x00);

    /* an erase, cut short by a reset */
    cmd(NAND_CMD_ERASE);
    addr3(64);
    cmd(NAND_CMD_ERASE_CONFIRM);
    CHECK(nand_ready_at(&chip) == now + 3500000);
    cmd(NAND_CMD_RESET);
    CHECK(nand_ready_at(&chip) == now + 500000);
}

static void test_refusals(void)
{
    blank();
    start();
    cmd(0x42);
    CHECK(counted(NAND_COUNT_UNKNOWN_COMMAND) == 1);
    cmd(0x15);
    cmd(0x78);
    cmd(0xed);
    CHECK(counted(NAND_COUNT_UNIMPLEMENTED_COMMAND) == 3);

    /* confirms with nothing to confirm */
    cmd(NAND_CMD_READ_CONFIRM);
    cmd(NAND_CMD_PROGRAM_CONFIRM);
    cmd(NAND_CMD_ERASE_CONFIRM);
    cmd(NAND_CMD_RANDOM_OUT_CONFIRM);
    cmd(NAND_CMD_RANDOM_IN);
    cmd(NAND_CMD_RANDOM_OUT);
    CHECK(counted(NAND_COUNT_OUT_OF_SEQUENCE) == 6);

    /* a read whose address was cut short does not confirm */
    cmd(NAND_CMD_READ);
    addr(0);
    addr(0);
    cmd(NAND_CMD_READ_CONFIRM);
    CHECK(counted(NAND_COUNT_OUT_OF_SEQUENCE) == 7);

    /* a column beyond the page; a page beyond the chip cannot be written in 17 bits */
    cmd(NAND_CMD_READ);
    addr5(2112, 0);
    CHECK(counted(NAND_COUNT_ADDRESS_OUT_OF_RANGE) == 1);
    cmd(NAND_CMD_READ_CONFIRM);
    CHECK(counted(NAND_COUNT_OUT_OF_SEQUENCE) == 8);

    /* bits that must be low are noted and masked */
    *cell(NAND_PAGES_MAX - 1, 0) = 0x77;
    cmd(NAND_CMD_READ);
    addr(0x00);
    addr(0x10); /* column bit 12 */
    addr(0xff);
    addr(0xff);
    addr(0xff); /* row bits above 16 */
    cmd(NAND_CMD_READ_CONFIRM);
    CHECK(counted(NAND_COUNT_ADDRESS_RESERVED_BITS) == 2);
    CHECK(rd() == 0x77);

    /* cycles nobody asked for */
    addr(0x00);
    wr(0x00);
    CHECK(counted(NAND_COUNT_STRAY_ADDRESS) == 1 && counted(NAND_COUNT_STRAY_WRITE) == 1);
    cmd(NAND_CMD_RESET);
    CHECK(rd() == 0xff && counted(NAND_COUNT_STRAY_READ) == 1);
    CHECK(*cell(0, 0) == 0xff);
}

static void test_features(void)
{
    blank();
    start();
    /* array operation mode: normal, and may be set to normal */
    cmd(NAND_CMD_GET_FEATURE);
    addr(0x90);
    CHECK(rd() == 0x00 && rd() == 0x00 && rd() == 0x00 && rd() == 0x00);
    cmd(NAND_CMD_SET_FEATURE);
    addr(0x90);
    wr(0x00);
    wr(0x00);
    wr(0x00);
    wr(0x00);
    CHECK(counted_all() == 0);
    CHECK(rd() == 0xff && counted(NAND_COUNT_STRAY_READ) == 1);

    /* block protection, as mainline asks at probe: with the protection pin low the
     * datasheet calls the address not valid. Zeros: not the "all locked" it looks for */
    cmd(NAND_CMD_GET_FEATURE);
    addr(0xa0);
    CHECK(rd() == 0x00 && rd() == 0x00 && rd() == 0x00 && rd() == 0x00);
    CHECK(counted(NAND_COUNT_FEATURE_UNDEFINED) == 1);
    CHECK(rd() == 0xff && counted(NAND_COUNT_READ_PAST_END) == 1);
    /* a reserved address; the timing mode ONFI defines is one */
    cmd(NAND_CMD_GET_FEATURE);
    addr(0x01);
    CHECK(rd() == 0x00 && counted(NAND_COUNT_FEATURE_UNDEFINED) == 2);
    /* the OTP modes are not here; setting one changes nothing */
    cmd(NAND_CMD_SET_FEATURE);
    addr(0x90);
    wr(0x01);
    wr(0x00);
    wr(0x00);
    wr(0x00);
    CHECK(counted(NAND_COUNT_FEATURE_UNDEFINED) == 3);
    cmd(NAND_CMD_GET_FEATURE);
    addr(0x90);
    CHECK(rd() == 0x00);
    /* a set feature is busy for its time, then the chip is as before */
    now = 5000;
    power(&nand_mx30lf2g18ac_timed);
    cmd(NAND_CMD_RESET);
    now += 500000;
    cmd(NAND_CMD_GET_FEATURE);
    addr(0x90);
    CHECK(!nand_ready(&chip, now) && nand_ready_at(&chip) == now + 1000);
}

static void test_write_protect(void)
{
    static const uint8_t d[1] = { 0x00 };

    blank();
    start();
    chip.write_protected = true;
    cmd(NAND_CMD_STATUS);
    CHECK(rd() == 0x60);
    program_page(0, 0, d, 1);
    cmd(NAND_CMD_ERASE);
    addr3(0);
    cmd(NAND_CMD_ERASE_CONFIRM);
    CHECK(counted(NAND_COUNT_WRITE_PROTECTED) == 2);
    CHECK(*cell(0, 0) == 0xff);
}

static void test_power_cycle_keeps_the_cells(void)
{
    static const uint8_t d[3] = { 0x01, 0x02, 0x03 };

    blank();
    start();
    program_page(0, 1000, d, 3);
    /* power off and on: a command without a reset first is noted */
    power(&nand_mx30lf2g18ac);
    read_page(0, 1000);
    CHECK(counted(NAND_COUNT_NO_RESET_AFTER_POWER_ON) == 1);
    CHECK(rd() == 0x01 && rd() == 0x02 && rd() == 0x03 && rd() == 0xff);
}

/* ---- faults ---- */

static NandFaults faults;

static void start_with_faults(void)
{
    memset(&faults, 0, sizeof(faults));
    start();
    nand_attach_faults(&chip, &faults);
}

static void erase_block(uint32_t row)
{
    cmd(NAND_CMD_ERASE);
    addr3(row);
    cmd(NAND_CMD_ERASE_CONFIRM);
}

static uint8_t status(void)
{
    cmd(NAND_CMD_STATUS);
    return rd();
}

static void test_fault_table(void)
{
    NandFault f = { NAND_FAULT_FAIL, NAND_BUSY_PROGRAM, 10, 20, 0, 1, 0, 0 };

    memset(&faults, 0, sizeof(faults));
    /* what the model has not: a failed or cut read, a fault on a reset, an empty range,
     * no firings, no kind */
    f.op = NAND_BUSY_READ;
    CHECK(!nand_fault_arm(&faults, &f));
    f.kind = NAND_FAULT_POWER_CUT;
    CHECK(!nand_fault_arm(&faults, &f));
    f.kind = NAND_FAULT_STUCK;
    CHECK(nand_fault_arm(&faults, &f));
    f.op = NAND_BUSY_RESET;
    CHECK(!nand_fault_arm(&faults, &f));
    f.op = NAND_BUSY_ERASE;
    f.first_row = 21;
    CHECK(!nand_fault_arm(&faults, &f));
    f.first_row = 10;
    f.times = 0;
    CHECK(!nand_fault_arm(&faults, &f));
    f.times = 1;
    f.kind = NAND_FAULT_NONE;
    CHECK(!nand_fault_arm(&faults, &f));
    /* eight slots */
    f.kind = NAND_FAULT_FAIL;
    for (int i = 1; i < NAND_FAULT_SLOTS; i++) {
        CHECK(nand_fault_arm(&faults, &f));
    }
    CHECK(!nand_fault_arm(&faults, &f));
    nand_fault_clear(&faults);
    CHECK(nand_fault_arm(&faults, &f));
}

static void test_fault_program_fails(void)
{
    static const uint8_t d[4] = { 0x11, 0x22, 0x33, 0x44 };
    /* the second and third program in block 5 fail with two bytes written */
    NandFault f = { NAND_FAULT_FAIL, NAND_BUSY_PROGRAM, 5 * 64, 5 * 64 + 63, 1, 2, 2, 0 };

    blank();
    start_with_faults();
    CHECK(nand_fault_arm(&faults, &f));
    /* another block: not this fault's */
    program_page(0, 4 * 64 + 63, d, 4);
    CHECK(status() == 0xe0);
    program_page(0, 5 * 64, d, 4);
    CHECK(status() == 0xe0 && *cell(5 * 64, 3) == 0x44);
    program_page(0, 5 * 64 + 1, d, 4);
    CHECK(status() == 0xe1);
    CHECK(*cell(5 * 64 + 1, 0) == 0x11 && *cell(5 * 64 + 1, 1) == 0x22);
    CHECK(*cell(5 * 64 + 1, 2) == 0xff && *cell(5 * 64 + 1, 3) == 0xff);
    program_page(0, 5 * 64 + 2, d, 4);
    CHECK(status() == 0xe1 && faults.fired[NAND_FAULT_FAIL] == 2);
    /* spent: the next goes through, and the status is good again */
    program_page(0, 5 * 64 + 3, d, 4);
    CHECK(status() == 0xe0 && *cell(5 * 64 + 3, 3) == 0x44);
    CHECK(faults.fired[NAND_FAULT_FAIL] == 2 && faults.slot[0].kind == NAND_FAULT_NONE);
    CHECK(counted_all() == 0);
}

static void test_fault_erase_fails_for_good(void)
{
    uint32_t first = 9 * 64;
    NandFault f = { NAND_FAULT_FAIL, NAND_BUSY_ERASE, first + 7, first + 7, 0, NAND_FAULT_ALWAYS, 0, 0 };

    memset(image, 0x00, nand_image_size(&nand_mx30lf2g18ac));
    start_with_faults();
    CHECK(nand_fault_arm(&faults, &f));
    for (int i = 0; i < 3; i++) {
        erase_block(first);
        CHECK(status() == 0xe1);
        CHECK(*cell(first, 0) == 0x00 && *cell(first + 63, 2111) == 0x00);
    }
    CHECK(faults.fired[NAND_FAULT_FAIL] == 3);
    /* its neighbours erase */
    erase_block(first + 64);
    CHECK(status() == 0xe0 && *cell(first + 64, 0) == 0xff);
    erase_block(first - 64);
    CHECK(status() == 0xe0 && *cell(first - 1, 2111) == 0xff);
    CHECK(counted_all() == 0);
}

static void test_fault_stuck_chip(void)
{
    static const uint8_t d[2] = { 0x5a, 0xa5 };
    NandFault read = { NAND_FAULT_STUCK, NAND_BUSY_READ, 300, 300, 0, 1, 0, 0 };
    NandFault erase_ = { NAND_FAULT_STUCK, NAND_BUSY_ERASE, 640, 640, 0, 1, NAND_KEEP_ALL, 0 };
    NandFault cached = { NAND_FAULT_STUCK, NAND_BUSY_READ, 302, 302, 0, 1, 0, 0 };
    NandFault slow = { NAND_FAULT_STUCK, NAND_BUSY_READ, 300, 300, 0, 1, 0, 0 };

    blank();
    start_with_faults();
    program_page(0, 300, d, 2);
    CHECK(nand_fault_arm(&faults, &read));
    read_page(0, 299);
    CHECK(nand_ready(&chip, now));
    read_page(0, 300);
    now += 1000000000;
    CHECK(!nand_ready(&chip, now) && nand_ready_at(&chip) == NAND_NEVER);
    /* busy: the status says so, data reads are strays, commands are refused */
    CHECK(status() == 0x80);
    cmd(NAND_CMD_READ_ID);
    CHECK(counted(NAND_COUNT_COMMAND_WHILE_BUSY) == 1);
    /* a reset gets it back, and the page reads */
    cmd(NAND_CMD_RESET);
    CHECK(nand_ready(&chip, now));
    read_page(0, 300);
    CHECK(rd() == 0x5a && rd() == 0xa5);
    CHECK(faults.fired[NAND_FAULT_STUCK] == 1);

    /* an erase that is done but never says so */
    CHECK(nand_fault_arm(&faults, &erase_));
    program_page(0, 640, d, 2);
    erase_block(640);
    CHECK(!nand_ready(&chip, now) && *cell(640, 0) == 0xff);
    cmd(NAND_CMD_RESET);

    /* a cache read counts as a read of the page it offers: 300, 301, then 302 */
    CHECK(nand_fault_arm(&faults, &cached));
    read_page(0, 300);
    cmd(NAND_CMD_CACHE_READ);
    cmd(NAND_CMD_CACHE_READ);
    CHECK(nand_ready(&chip, now));
    cmd(NAND_CMD_CACHE_READ);
    CHECK(!nand_ready(&chip, now));
    CHECK(faults.fired[NAND_FAULT_STUCK] == 3);
    cmd(NAND_CMD_RESET);

    /* stuck for a time: ready by itself after it, with the page there */
    slow.release_ns = 3000000000u;
    CHECK(nand_fault_arm(&faults, &slow));
    read_page(0, 300);
    CHECK(!nand_ready(&chip, now) && nand_ready_at(&chip) == now + 3000000000u);
    now += 2999999999u;
    CHECK(!nand_ready(&chip, now));
    now += 1;
    CHECK(nand_ready(&chip, now) && rd() == 0x5a);
}

static void test_fault_power_cut_in_a_program(void)
{
    uint8_t page[NAND_PAGE_RAW];
    uint32_t row = 20 * 64 + 3;
    NandFault f = { NAND_FAULT_POWER_CUT, NAND_BUSY_PROGRAM, row, row, 0, 1, 700, 0 };

    for (int i = 0; i < NAND_PAGE_RAW; i++) {
        page[i] = (uint8_t)(i * 5 + 1);
    }
    page[699] = 0x12;
    page[700] = 0x34;
    blank();
    start_with_faults();
    CHECK(nand_fault_arm(&faults, &f));
    program_page(0, row - 1, page, NAND_PAGE_RAW);
    CHECK(nand_powered(&chip) && *cell(row - 1, 2111) == page[2111]);
    program_page(0, row, page, NAND_PAGE_RAW);
    CHECK(!nand_powered(&chip) && faults.fired[NAND_FAULT_POWER_CUT] == 1);
    /* the first 700 bytes reached the cells; the rest never did */
    CHECK(memcmp(cell(row, 0), page, 700) == 0);
    CHECK(*cell(row, 700) == 0xff && *cell(row, 2111) == 0xff);
    /* with no supply every cycle is ignored */
    CHECK(counted_all() == 0);
    cmd(NAND_CMD_STATUS);
    CHECK(rd() == 0xff);
    program_page(0, row + 1, page, 4);
    CHECK(*cell(row + 1, 0) == 0xff);
    CHECK(counted(NAND_COUNT_POWERED_OFF) == counted_all() && counted_all() > 0);
    CHECK(nand_ready(&chip, now));
    /* power comes back: the torn page is what the chip holds, and the fault is spent */
    power(&nand_mx30lf2g18ac);
    nand_attach_faults(&chip, &faults);
    cmd(NAND_CMD_RESET);
    read_page(698, row);
    CHECK(rd() == page[698] && rd() == 0x12 && rd() == 0xff);
    program_page(700, row, page + 700, 4);
    CHECK(nand_powered(&chip) && *cell(row, 700) == 0x34);
    CHECK(counted_all() == 0);
}

static void test_fault_power_cut_in_an_erase(void)
{
    uint32_t first = 30 * 64;
    NandFault f = { NAND_FAULT_POWER_CUT, NAND_BUSY_ERASE, first, first + 63, 1, 1, 10, 0 };

    memset(image, 0x00, nand_image_size(&nand_mx30lf2g18ac));
    start_with_faults();
    CHECK(nand_fault_arm(&faults, &f));
    /* the first erase of the block is skipped by the fault */
    erase_block(first);
    CHECK(nand_powered(&chip) && *cell(first + 63, 0) == 0xff);
    memset(cell(first, 0), 0x00, 64 * NAND_PAGE_RAW);
    erase_block(first);
    CHECK(!nand_powered(&chip));
    /* ten pages erased, the rest as they were */
    CHECK(*cell(first, 0) == 0xff && *cell(first + 9, 2111) == 0xff);
    CHECK(*cell(first + 10, 0) == 0x00 && *cell(first + 63, 2111) == 0x00);
    CHECK(*cell(first + 64, 0) == 0x00);
}

static void test_fault_details(void)
{
    static const uint8_t d[1] = { 0x00 };
    uint32_t first = 50 * 64;
    NandFault part = { NAND_FAULT_FAIL, NAND_BUSY_ERASE, first, first, 0, 1, 10, 0 };
    NandFault cut = { NAND_FAULT_POWER_CUT, NAND_BUSY_PROGRAM, first + 70, first + 70, 0, 1, 5, 0 };

    /* an erase that did not finish leaves the block's programming order as it was: a page
     * below the highest programmed is still out of order */
    blank();
    start_with_faults();
    program_page(0, first + 20, d, 1);
    CHECK(nand_fault_arm(&faults, &part));
    erase_block(first);
    program_page(0, first + 15, d, 1);
    CHECK(counted(NAND_COUNT_PROGRAM_OUT_OF_ORDER) == 1);
    /* a whole erase starts the order over */
    erase_block(first);
    program_page(0, first + 15, d, 1);
    CHECK(counted(NAND_COUNT_PROGRAM_OUT_OF_ORDER) == 1);

    /* a chip with no supply does not hold its ready line low, however busy it was */
    memset(&faults, 0, sizeof(faults));
    now = 0;
    power(&nand_mx30lf2g18ac_timed);
    nand_attach_faults(&chip, &faults);
    cmd(NAND_CMD_RESET);
    now += 1000000;
    CHECK(nand_fault_arm(&faults, &cut));
    program_page(0, first + 70, d, 1);
    CHECK(!nand_powered(&chip) && nand_ready(&chip, now));
}

static void test_no_fault_table_no_faults(void)
{
    static const uint8_t d[1] = { 0x00 };
    NandFault f = { NAND_FAULT_FAIL, NAND_BUSY_PROGRAM, 0, NAND_PAGES_MAX - 1, 0, NAND_FAULT_ALWAYS, 0, 0 };

    memset(&faults, 0, sizeof(faults));
    CHECK(nand_fault_arm(&faults, &f));
    blank();
    /* a table that is not attached does nothing */
    start();
    program_page(0, 0, d, 1);
    CHECK(status() == 0xe0 && *cell(0, 0) == 0x00 && faults.fired[NAND_FAULT_FAIL] == 0);
}

int main(void)
{
    image = malloc(nand_image_size(&nand_mx30lf2g18ac));
    if (!image) {
        fprintf(stderr, "nand_test: no memory for the image\n");
        return 2;
    }
    blank();

    RUN(test_identity);
    RUN(test_id_byte_by_byte_and_whole);
    RUN(test_parameter_page);
    RUN(test_page_read);
    RUN(test_status_poll_then_back_to_data);
    RUN(test_program);
    RUN(test_program_rules_are_noted);
    RUN(test_erase);
    RUN(test_cache_read_as_the_boot_loader_does);
    RUN(test_busy);
    RUN(test_refusals);
    RUN(test_features);
    RUN(test_write_protect);
    RUN(test_power_cycle_keeps_the_cells);
    RUN(test_fault_table);
    RUN(test_fault_program_fails);
    RUN(test_fault_erase_fails_for_good);
    RUN(test_fault_stuck_chip);
    RUN(test_fault_power_cut_in_a_program);
    RUN(test_fault_power_cut_in_an_erase);
    RUN(test_fault_details);
    RUN(test_no_fault_table_no_faults);

    free(image);
    return check_report("nand");
}
