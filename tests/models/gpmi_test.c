/*
 * Host test of the NAND controller model (../gpmi.c) with the DMA engine in front of it
 * and the chip behind it: the three clients' own chains, as their drivers build them
 * (docs/components/emulator/reference/nand/linux-clients.md and uboot-client.md), end to
 * end from a register write to the chip's cells.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>
#include <stdlib.h>

#include "gpmi.h"
#include "check.h"
#include "ram.h"

static Apbh dma;
static Gpmi gpmi;
static Bch bch;
static Nand chip;
static uint8_t *image;

/* the clock the controller is given, and what it was last told to wait for */
static uint64_t clock_ns;
static uint64_t wait_when;
static int waits;

static uint64_t host_now(void *opaque)
{
    (void)opaque;
    return clock_ns;
}

static void host_wait_until(void *opaque, uint64_t when)
{
    (void)opaque;
    wait_when = when;
    waits++;
}

/* how often the controller said an interrupt line may have changed */
static int line_changes;

static void host_lines(void *opaque)
{
    (void)opaque;
    line_changes++;
}

/* how often the controller said the chip's power was gone */
static int power_losses;

static void host_power_lost(void *opaque)
{
    (void)opaque;
    power_losses++;
}

static const GpmiHost host = { host_now, host_wait_until, host_lines, host_power_lost };

#define SET 0x4
#define CLR 0x8
#define CH0(reg) (APBH_CH0 + (reg))

static uint8_t *cell(uint32_t row, uint32_t column)
{
    return image + (size_t)row * NAND_PAGE_RAW + column;
}

static uint32_t gpmi_counted_all(void)
{
    uint32_t total = 0;

    for (int i = 0; i < GPMI_COUNT_KINDS; i++) {
        total += gpmi.count[i];
    }
    return total;
}

static uint32_t chip_counted_all(void)
{
    uint32_t total = 0;

    for (int i = 0; i < NAND_COUNT_KINDS; i++) {
        total += chip.count[i];
    }
    return total;
}

static uint32_t dma_counted_all(void)
{
    uint32_t total = 0;

    for (int i = 0; i < APBH_COUNT_KINDS; i++) {
        total += dma.count[i];
    }
    return total;
}

/* Everything wired up and brought out of reset the way every driver does it. */
static void start_with(const NandConfig *config)
{
    memset(ram, 0, sizeof(ram));
    memset(image, 0xff, nand_image_size(config));
    clock_ns = 0;
    wait_when = 0;
    waits = 0;
    nand_power_on(&chip, config, image);
    gpmi_init(&gpmi, &host, NULL);
    gpmi_attach(&gpmi, 0, &chip);
    bch_init(&bch, &memory, NULL);
    gpmi_attach_bch(&gpmi, &bch);
    line_changes = 0;
    apbh_init(&dma, &memory, NULL);
    apbh_attach(&dma, 0, &gpmi_apbh_device, &gpmi);

    apbh_write(&dma, APBH_CTRL0 + CLR, APBH_CTRL0_SFTRST);
    apbh_write(&dma, APBH_CTRL0 + CLR, APBH_CTRL0_CLKGATE);
    gpmi_write(&gpmi, GPMI_CTRL0 + CLR, GPMI_CTRL0_SFTRST);
    gpmi_write(&gpmi, GPMI_CTRL0 + CLR, GPMI_CTRL0_CLKGATE);
    /* NAND mode, ready is high, write-protect released, BCH mode */
    gpmi_write(&gpmi, GPMI_CTRL1 + CLR, 1u << 0);
    gpmi_write(&gpmi, GPMI_CTRL1 + SET, (1u << 2) | GPMI_CTRL1_DEV_RESET | (1u << 18));
    /* the BCH block out of reset, with the layout every client gives the deck's chip */
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_SFTRST);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_CLKGATE);
    bch_write(&bch, BCH_FLASH0LAYOUT0, 0x030a2080);
    bch_write(&bch, BCH_FLASH0LAYOUT1, 0x08402080);
    bch_write(&bch, BCH_LAYOUTSELECT, 0);
}

static void start(void)
{
    start_with(&nand_mx30lf2g18ac);
}

/* ---- building and running chains ---- */

static int links;
static uint32_t stash_at;

/* Bytes a chain sends, kept in memory until it has run. */
static uint32_t stash(const uint8_t *bytes, uint32_t length)
{
    uint32_t address = BUF + 0x10000 + stash_at;

    memcpy(at(address), bytes, length);
    stash_at += (length + 3) & ~3u;
    return address;
}

static void link(uint16_t bits, uint16_t bytes, uint32_t buffer, int pio, const uint32_t *words)
{
    ccw(links++, bits, bytes, buffer, pio, words);
}

/* Start the chain built so far, as the kernels do, and say whether it completed. */
static bool go(void)
{
    bool done;

    apbh_write(&dma, CH0(APBH_CH_NXTCMDAR), CCW);
    apbh_write(&dma, CH0(APBH_CH_SEMA), 1);
    done = apbh_read(&dma, APBH_CTRL1) & 1;
    apbh_write(&dma, APBH_CTRL1 + CLR, 1);
    links = 0;
    stash_at = 0;
    return done;
}

#define BYTES(...) (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ })

/* ---- the stock kernel's chains: one per step ---- */

static bool stock_cmd(const uint8_t *bytes, uint32_t n)
{
    const uint32_t words[3] = { 0x00830000 | n, 0, 0 };

    link(0x3304, 0, 0, 3, words);
    link(0x03ca, (uint16_t)n, stash(bytes, n), 0, NULL);
    return go();
}

static bool stock_in(uint32_t address, uint32_t length)
{
    const uint32_t words[2] = { 0x01800000 | length, 0 };

    link(0x2304, 0, 0, 2, words);
    link(0x03c9, (uint16_t)length, address, 0, NULL);
    return go();
}

static bool stock_out(const uint8_t *bytes, uint32_t length)
{
    const uint32_t words[2] = { 0x00800000 | length, 0 };

    link(0x2304, 0, 0, 2, words);
    link(0x03ca, (uint16_t)length, stash(bytes, length), 0, NULL);
    return go();
}

/* ---- mainline's building blocks: one chain per whole operation ---- */

static uint32_t m_cs;

static void m_cmd(bool last, const uint8_t *bytes, uint32_t n)
{
    const uint32_t words[3] = { 0x00830000 | (m_cs << 20) | n, 0, 0 };

    link(0x3304, 0, 0, 3, words);
    link(last ? 0x03ca : 0x0386, (uint16_t)n, stash(bytes, n), 0, NULL);
}

static void m_wait(bool last)
{
    const uint32_t words[2] = { 0x03800000 | (m_cs << 20), 0 };

    link(last ? 0x23e8 : 0x23a4, 0, 0, 2, words);
}

static void m_in(bool last, uint32_t address, uint32_t length)
{
    const uint32_t words[6] = { 0x01800000 | (m_cs << 20) | length, 0, 0, 0, 0, 0 };

    link(0x6304, 0, 0, 6, words);
    link(last ? 0x03c9 : 0x0385, (uint16_t)length, address, 0, NULL);
}

static void m_out(bool last, const uint8_t *bytes, uint32_t length)
{
    const uint32_t words[6] = { 0x00800000 | (m_cs << 20) | length, 0, 0, 0, 0, 0 };

    link(0x6304, 0, 0, 6, words);
    link(last ? 0x03ca : 0x0386, (uint16_t)length, stash(bytes, length), 0, NULL);
}

/* mainline's controller setup on the i.MX6: any chip select from channel 0, one ready line */
static void mainline_setup(void)
{
    gpmi_write(&gpmi, GPMI_CTRL1 + SET, GPMI_CTRL1_DECOUPLE_CS | GPMI_CTRL1_GANGED_RDYBUSY);
    m_cs = 0;
}

/* ---- the stock boot loader: one command structure per step, its own start and end ---- */

static bool uboot_go(uint16_t bits, uint16_t bytes, uint32_t buffer, int pio, const uint32_t *words)
{
    uint32_t only = ccw(0, bits, bytes, buffer, pio, words);
    bool done;

    /* its last structure's successor is itself */
    put32(only, only);
    apbh_write(&dma, APBH_CTRL1 + SET, 1u << 16);
    (void)apbh_read(&dma, CH0(APBH_CH_SEMA));
    apbh_write(&dma, CH0(APBH_CH_NXTCMDAR), only);
    apbh_write(&dma, CH0(APBH_CH_SEMA), 1);
    apbh_write(&dma, APBH_CTRL0 + CLR, 1);
    /* completion is the status bit, read by polling */
    done = apbh_read(&dma, APBH_CTRL1) & 1;
    done = done && (apbh_read(&dma, CH0(APBH_CH_SEMA)) >> 16) == 0;
    apbh_write(&dma, APBH_CTRL1 + CLR, 1);
    apbh_write(&dma, APBH_CTRL2 + CLR, 1);
    apbh_write(&dma, APBH_CHANNEL_CTRL + SET, 1u << 16);
    apbh_write(&dma, APBH_CTRL1 + CLR, 1u << 16);
    stash_at = 0;
    return done;
}

static bool uboot_cmd(const uint8_t *bytes, uint32_t n)
{
    const uint32_t words[3] = { 0x00830000 | n, 0, 0 };

    return uboot_go(0x31ca, (uint16_t)n, stash(bytes, n), 3, words);
}

static bool uboot_in(uint32_t address, uint32_t length)
{
    const uint32_t words[1] = { 0x01800000 | length };

    return uboot_go(0x11c9, (uint16_t)length, address, 1, words);
}

static bool uboot_ready(void)
{
    return gpmi_read(&gpmi, GPMI_STAT) & (1u << 24);
}

/* ---- tests ---- */

static void test_reset_values_and_reset_sequence(void)
{
    gpmi_init(&gpmi, &host, NULL);
    CHECK(gpmi_read(&gpmi, GPMI_CTRL0) == 0xc0000000);
    CHECK(gpmi_read(&gpmi, GPMI_CTRL1) == 0x00040004);
    CHECK(gpmi_read(&gpmi, GPMI_TIMING0) == 0x00010203);
    CHECK(gpmi_read(&gpmi, GPMI_TIMING2) == 0x03023336);
    CHECK(gpmi_read(&gpmi, GPMI_VERSION) == 0x05010000);
    CHECK(gpmi_read(&gpmi, GPMI_DEBUG2) == 0x0000f100);
    CHECK(gpmi_read(&gpmi, GPMI_READ_DDR_DLL_CTRL) == 0x38);
    /* present, FIFO empty, and four ready lines: empty chip selects are pulled up */
    CHECK(gpmi_read(&gpmi, GPMI_STAT) == 0x0f000005);

    /* the drivers' reset: clear both, set reset, see the gate come up, clear both */
    gpmi_write(&gpmi, GPMI_CTRL0 + CLR, GPMI_CTRL0_SFTRST);
    gpmi_write(&gpmi, GPMI_CTRL0 + CLR, GPMI_CTRL0_CLKGATE);
    CHECK(gpmi_read(&gpmi, GPMI_CTRL0) == 0);
    gpmi_write(&gpmi, GPMI_TIMING1, 0x05000000);
    gpmi_write(&gpmi, GPMI_CTRL0 + SET, GPMI_CTRL0_SFTRST);
    CHECK(gpmi_read(&gpmi, GPMI_CTRL0) & GPMI_CTRL0_CLKGATE);
    CHECK(gpmi_read(&gpmi, GPMI_TIMING1) == 0);
    gpmi_write(&gpmi, GPMI_CTRL0 + CLR, GPMI_CTRL0_SFTRST);
    gpmi_write(&gpmi, GPMI_CTRL0 + CLR, GPMI_CTRL0_CLKGATE);
    CHECK(gpmi_read(&gpmi, GPMI_CTRL0) == 0);

    /* set, clear and plain writes; the timing registers take what they are given */
    gpmi_write(&gpmi, GPMI_CTRL1 + SET, 0x00001000);
    gpmi_write(&gpmi, GPMI_CTRL1 + CLR, 0x00000004);
    CHECK(gpmi_read(&gpmi, GPMI_CTRL1) == 0x00041000);
    gpmi_write(&gpmi, GPMI_TIMING0, 0x00000101);
    gpmi_write(&gpmi, GPMI_TIMING1 + 0, 0x90000000);
    CHECK(gpmi_read(&gpmi, GPMI_TIMING0) == 0x00000101);
    CHECK(gpmi_read(&gpmi, GPMI_TIMING1) == 0x90000000);
    CHECK(gpmi_counted_all() == 0 && !gpmi_irq(&gpmi));
}

static void test_stock_kernel_identifies_the_chip(void)
{
    static const uint8_t id[5] = { 0xc2, 0xda, 0x90, 0x95, 0x06 };

    start();
    CHECK(stock_cmd(BYTES(0xff)));
    /* the ONFI probe first, a byte per chain */
    CHECK(stock_cmd(BYTES(0x90, 0x20)));
    for (int i = 0; i < 4; i++) {
        CHECK(stock_in(BUF + (uint32_t)i, 1));
    }
    CHECK(memcmp(at(BUF), "ONFI", 4) == 0);
    CHECK(stock_cmd(BYTES(0xec, 0x00)));
    CHECK(stock_in(BUF + 0x100, 256));
    CHECK(memcmp(at(BUF + 0x100), nand_mx30lf2g18ac.param, 256) == 0);
    CHECK(nand_onfi_crc(at(BUF + 0x100)) == (at(BUF + 0x100)[254] | (at(BUF + 0x100)[255] << 8)));
    /* then the ID */
    CHECK(stock_cmd(BYTES(0x90, 0x00)));
    for (int i = 0; i < 5; i++) {
        CHECK(stock_in(BUF + 0x200 + (uint32_t)i, 1));
    }
    CHECK(memcmp(at(BUF + 0x200), id, 5) == 0);
    /* ready is the status register's bit, read by the processor */
    CHECK(gpmi_read(&gpmi, GPMI_STAT) & (1u << 24));
    CHECK(gpmi_counted_all() == 0 && chip_counted_all() == 0 && dma_counted_all() == 0);
    CHECK(!(gpmi_read(&gpmi, GPMI_CTRL0) & GPMI_CTRL0_RUN));
}

static void test_stock_kernel_reads_a_raw_page(void)
{
    uint32_t row = 5 * 64 + 3;

    start();
    for (int i = 0; i < NAND_PAGE_RAW; i++) {
        *cell(row, i) = (uint8_t)(i * 5 + 1);
    }
    CHECK(stock_cmd(BYTES(0xff)));
    /* the read command and all five address bytes in one chain, the confirm in another */
    CHECK(stock_cmd(BYTES(0x00, 0x00, 0x00, row & 0xff, row >> 8, 0x00)));
    CHECK(stock_cmd(BYTES(0x30)));
    /* 2048 bytes, then the 64 spare bytes, as stored */
    CHECK(stock_in(BUF, 2048));
    CHECK(stock_in(BUF + 2048, 64));
    for (int i = 0; i < NAND_PAGE_RAW; i++) {
        CHECK(at(BUF)[i] == (uint8_t)(i * 5 + 1));
    }
    /* the spare area alone: column 2048 */
    CHECK(stock_cmd(BYTES(0x00, 0x00, 0x08, row & 0xff, row >> 8, 0x00)));
    CHECK(stock_cmd(BYTES(0x30)));
    CHECK(stock_in(BUF + 0x1000, 64));
    CHECK(at(BUF + 0x1000)[0] == (uint8_t)(2048 * 5 + 1));
    CHECK(gpmi_counted_all() == 0 && chip_counted_all() == 0 && dma_counted_all() == 0);
}

static void test_mainline_whole_operations(void)
{
    uint32_t row = 9 * 64;

    start();
    mainline_setup();
    for (int i = 0; i < NAND_PAGE_RAW; i++) {
        *cell(row, i) = (uint8_t)(i ^ 0x5a);
    }
    /* reset: command, wait for ready */
    m_cmd(false, BYTES(0xff));
    m_wait(true);
    CHECK(go());
    /* the ID in one read of eight bytes: the datasheet gives five */
    m_cmd(false, BYTES(0x90, 0x00));
    m_in(true, BUF, 8);
    CHECK(go());
    CHECK(at(BUF)[0] == 0xc2 && at(BUF)[1] == 0xda && at(BUF)[4] == 0x06 && at(BUF)[5] == 0xff);
    CHECK(chip.count[NAND_COUNT_READ_PAST_END] == 3);
    /* the parameter page */
    m_cmd(false, BYTES(0xec, 0x00));
    m_wait(false);
    m_in(true, BUF, 256);
    CHECK(go());
    CHECK(memcmp(at(BUF), nand_mx30lf2g18ac.param, 256) == 0);
    /* a raw page: both commands, the wait and all 2112 bytes in one chain */
    m_cmd(false, BYTES(0x00, 0x00, 0x00, row & 0xff, row >> 8, 0x00));
    m_cmd(false, BYTES(0x30));
    m_wait(false);
    m_in(true, BUF, 2112);
    CHECK(go());
    for (int i = 0; i < NAND_PAGE_RAW; i++) {
        CHECK(at(BUF)[i] == (uint8_t)(i ^ 0x5a));
    }
    /* status */
    m_cmd(false, BYTES(0x70));
    m_in(true, BUF, 1);
    CHECK(go());
    CHECK(at(BUF)[0] == 0xe0);
    CHECK(gpmi_counted_all() == 0 && dma_counted_all() == 0);
    CHECK(chip_counted_all() == 3);
    CHECK(waits == 0);
}

static void test_mainline_probes_a_second_chip_select(void)
{
    start();
    mainline_setup();
    m_cs = 1;
    m_cmd(false, BYTES(0xff));
    m_wait(true);
    CHECK(go());
    m_cmd(false, BYTES(0x90, 0x00));
    m_in(true, BUF, 2);
    CHECK(go());
    /* nothing answers: not the first chip's ID, so no second chip is registered */
    CHECK(at(BUF)[0] == 0xff && at(BUF)[1] == 0xff);
    /* noted once per command the controller ran there: two commands, a wait, a read */
    CHECK(gpmi.count[GPMI_COUNT_EMPTY_CHIP_SELECT] == 4);
    CHECK(gpmi_counted_all() == 4 && dma_counted_all() == 0);
    /* and the chip that is there saw none of it */
    CHECK(chip_counted_all() == 0 && !chip.seen_command);

    /* without the decoupling, channel 0 is chip select 0 whatever the field says */
    start();
    m_cs = 1;
    m_cmd(false, BYTES(0x90, 0x00));
    m_in(true, BUF, 2);
    CHECK(go());
    CHECK(at(BUF)[0] == 0xc2 && gpmi.count[GPMI_COUNT_EMPTY_CHIP_SELECT] == 0);
    m_cs = 0;
}

static void test_boot_loader_cache_read(void)
{
    uint32_t row = 40 * 64 + 62;

    start();
    for (uint32_t i = 0; i < 3; i++) {
        memset(cell(row + i, 0), (int)(0xa0 + i), NAND_PAGE_DATA);
    }
    apbh_write(&dma, APBH_CTRL0 + SET, 1); /* it starts with the channel's clock gated */
    CHECK(uboot_cmd(BYTES(0xff)));
    CHECK(uboot_ready());
    CHECK(uboot_cmd(BYTES(0x90, 0x00)));
    for (int i = 0; i < 8; i++) {
        CHECK(uboot_in(BUF + (uint32_t)i, 1));
    }
    CHECK(at(BUF)[0] == 0xc2 && at(BUF)[1] == 0xda && at(BUF)[4] == 0x06);
    /* the multi-page read it uses for the environment and the kernel */
    CHECK(uboot_cmd(BYTES(0x00, 0x00, 0x00, row & 0xff, row >> 8, 0x00)));
    CHECK(uboot_cmd(BYTES(0x30)));
    CHECK(uboot_ready());
    CHECK(uboot_cmd(BYTES(0x31, 0x00, 0x00)));
    CHECK(uboot_in(BUF, 2048));
    CHECK(at(BUF)[0] == 0xa0 && at(BUF)[2047] == 0xa0);
    CHECK(uboot_cmd(BYTES(0x31, 0x00, 0x00)));
    CHECK(uboot_in(BUF, 2048));
    CHECK(at(BUF)[0] == 0xa1);
    CHECK(uboot_cmd(BYTES(0x3f, 0x00, 0x00)));
    CHECK(uboot_in(BUF, 2048));
    CHECK(at(BUF)[0] == 0xa2 && at(BUF)[2047] == 0xa2);
    /* the block mark of a block: one byte at column 2048 of its first page */
    CHECK(uboot_cmd(BYTES(0x00, 0x00, 0x08, 0x00, 0x0a, 0x00)));
    CHECK(uboot_cmd(BYTES(0x30)));
    CHECK(uboot_in(BUF, 1));
    CHECK(at(BUF)[0] == 0xff);
    /* what the chip noted: the address bytes after each cache command, the ID past five */
    CHECK(chip.count[NAND_COUNT_STRAY_ADDRESS] == 6);
    CHECK(chip.count[NAND_COUNT_READ_PAST_END] == 3 && chip_counted_all() == 9);
    CHECK(gpmi_counted_all() == 0 && dma_counted_all() == 0);
}

static void test_program_and_erase(void)
{
    uint32_t row = 77 * 64;
    uint8_t page[NAND_PAGE_RAW];

    for (int i = 0; i < NAND_PAGE_RAW; i++) {
        page[i] = (uint8_t)(i * 3);
    }
    start();
    mainline_setup();
    m_cmd(false, BYTES(0xff));
    m_wait(true);
    CHECK(go());
    /* a raw page program: command and address, the data, the confirm, the wait */
    m_cmd(false, BYTES(0x80, 0x00, 0x00, row & 0xff, row >> 8, 0x00));
    m_out(false, page, NAND_PAGE_RAW);
    m_cmd(false, BYTES(0x10));
    m_wait(true);
    CHECK(go());
    CHECK(memcmp(cell(row, 0), page, NAND_PAGE_RAW) == 0);
    m_cmd(false, BYTES(0x70));
    m_in(true, BUF, 1);
    CHECK(go());
    CHECK(at(BUF)[0] == 0xe0);
    /* one byte at a column: how a block is marked bad */
    m_cmd(false, BYTES(0x80, 0x00, 0x08, (row + 1) & 0xff, (row + 1) >> 8, 0x00));
    m_out(false, BYTES(0x00));
    m_cmd(false, BYTES(0x10));
    m_wait(true);
    CHECK(go());
    CHECK(*cell(row + 1, 2048) == 0x00 && *cell(row + 1, 2047) == 0xff);
    /* erase */
    m_cmd(false, BYTES(0x60, row & 0xff, row >> 8, 0x00));
    m_cmd(false, BYTES(0xd0));
    m_wait(true);
    CHECK(go());
    CHECK(*cell(row, 0) == 0xff && *cell(row, 100) == 0xff && *cell(row + 1, 2048) == 0xff);
    CHECK(gpmi_counted_all() == 0 && chip_counted_all() == 0 && dma_counted_all() == 0);

    /* the stock kernel's way: a chain per step */
    CHECK(stock_cmd(BYTES(0x80, 0x00, 0x00, row & 0xff, row >> 8, 0x00)));
    CHECK(stock_out(page, 2048));
    CHECK(stock_out(page + 2048, 64));
    CHECK(stock_cmd(BYTES(0x10)));
    CHECK(memcmp(cell(row, 0), page, NAND_PAGE_RAW) == 0);
    CHECK(gpmi_counted_all() == 0 && chip_counted_all() == 0);
}

static void test_write_protect_follows_the_controller(void)
{
    start();
    /* out of reset the controller holds the chip's write-protect pin asserted */
    gpmi_write(&gpmi, GPMI_CTRL1 + CLR, GPMI_CTRL1_DEV_RESET);
    CHECK(stock_cmd(BYTES(0x70)));
    CHECK(stock_in(BUF, 1));
    CHECK(at(BUF)[0] == 0x60);
    CHECK(stock_cmd(BYTES(0x60, 0x00, 0x00, 0x00)));
    CHECK(chip.count[NAND_COUNT_WRITE_PROTECTED] == 1);
    gpmi_write(&gpmi, GPMI_CTRL1 + SET, GPMI_CTRL1_DEV_RESET);
    CHECK(stock_cmd(BYTES(0x70)));
    CHECK(stock_in(BUF, 1));
    CHECK(at(BUF)[0] == 0xe0);
    /* a soft reset of the controller asserts it again */
    gpmi_write(&gpmi, GPMI_CTRL0 + SET, GPMI_CTRL0_SFTRST);
    CHECK(chip.write_protected);
}

static void test_waiting_for_a_busy_chip(void)
{
    uint32_t row = 3 * 64;

    start_with(&nand_mx30lf2g18ac_timed);
    mainline_setup();
    clock_ns = 1000000;
    m_cmd(false, BYTES(0xff));
    m_wait(true);
    /* the chain reaches the wait while the chip resets: it stops there */
    CHECK(!go());
    CHECK((apbh_read(&dma, CH0(APBH_CH_DEBUG1)) & 0x1f) == 0x1f);
    CHECK(!(gpmi_read(&gpmi, GPMI_STAT) & (1u << 24)));
    /* a poke before the chip is ready changes nothing */
    apbh_poke(&dma, 0);
    CHECK(!(apbh_read(&dma, APBH_CTRL1) & 1));
    clock_ns += 500000;
    apbh_poke(&dma, 0);
    CHECK(apbh_read(&dma, APBH_CTRL1) & 1);
    apbh_write(&dma, APBH_CTRL1 + CLR, 1);
    CHECK(gpmi_read(&gpmi, GPMI_STAT) & (1u << 24));

    /* an erase: the wait is after the confirm, and the controller says until when */
    m_cmd(false, BYTES(0x60, row & 0xff, row >> 8, 0x00));
    m_cmd(false, BYTES(0xd0));
    m_wait(true);
    CHECK(!go());
    clock_ns += 3500000;
    apbh_poke(&dma, 0);
    CHECK(apbh_read(&dma, APBH_CTRL1) & 1);
    apbh_write(&dma, APBH_CTRL1 + CLR, 1);

    /* the boot loader's wait is a structure with both flags and the wait command: the
     * engine holds it, then the controller's wait ends at once */
    {
        const uint32_t words[1] = { 0x03800000 };

        m_cmd(false, BYTES(0xff));
        link(0x10e8, 0, 0, 1, words);
        CHECK(!go());
        clock_ns += 500000;
        apbh_poke(&dma, 0);
        CHECK(apbh_read(&dma, APBH_CTRL1) & 1);
        apbh_write(&dma, APBH_CTRL1 + CLR, 1);
    }

    /* the wait command without the engine's flag (the stock kernel's read chain): the
     * controller itself waits, and asks to be called when the chip is ready */
    {
        const uint32_t words[2] = { 0x03800000, 0 };
        int before = waits;

        CHECK(stock_cmd(BYTES(0xff)));
        link(0x23c8, 0, 0, 2, words); /* IRQ, DEC_SEM, WAIT4END, HALT; two PIO words */
        CHECK(!go());
        CHECK(waits == before + 1 && wait_when == clock_ns + 500000);
        CHECK((apbh_read(&dma, CH0(APBH_CH_DEBUG1)) & 0x1f) == 0x15);
        clock_ns = wait_when;
        apbh_poke(&dma, 0);
        CHECK(apbh_read(&dma, APBH_CTRL1) & 1);
    }
    CHECK(gpmi_counted_all() == 0 && dma_counted_all() == 0);
}

static NandFaults faults;

static void test_faults_reach_each_client(void)
{
    uint32_t row = 40 * 64;
    uint8_t page[NAND_PAGE_RAW];
    NandFault fail = { NAND_FAULT_FAIL, NAND_BUSY_ERASE, row, row + 63, 0, 1, 0, 0 };
    NandFault stuck = { NAND_FAULT_STUCK, NAND_BUSY_PROGRAM, row, row, 0, 1, NAND_KEEP_ALL, 0 };
    NandFault cut = { NAND_FAULT_POWER_CUT, NAND_BUSY_PROGRAM, row + 1, row + 1, 0, 1, 100, 0 };
    int waits_before;

    memset(page, 0x3c, sizeof(page));
    memset(&faults, 0, sizeof(faults));
    start();
    nand_attach_faults(&chip, &faults);
    power_losses = 0;
    mainline_setup();
    m_cmd(false, BYTES(0xff));
    m_wait(true);
    CHECK(go());

    /* an erase that fails: the chain completes and the status read after it has FAIL */
    CHECK(nand_fault_arm(&faults, &fail));
    m_cmd(false, BYTES(0x60, row & 0xff, row >> 8, 0x00));
    m_cmd(false, BYTES(0xd0));
    m_wait(true);
    CHECK(go());
    m_cmd(false, BYTES(0x70));
    m_in(true, BUF, 1);
    CHECK(go());
    CHECK(at(BUF)[0] == 0xe1);

    /* a program the chip never comes back from: the chain stops at its wait, the ready bit
     * stays low, the controller asks for no call, and a poke changes nothing */
    CHECK(nand_fault_arm(&faults, &stuck));
    waits_before = waits;
    m_cmd(false, BYTES(0x80, 0x00, 0x00, row & 0xff, row >> 8, 0x00));
    m_out(false, page, NAND_PAGE_RAW);
    m_cmd(false, BYTES(0x10));
    m_wait(true);
    CHECK(!go());
    clock_ns += 2000000000;
    apbh_poke(&dma, 0);
    CHECK(!(apbh_read(&dma, APBH_CTRL1) & 1));
    CHECK(!(gpmi_read(&gpmi, GPMI_STAT) & (1u << 24)));
    CHECK(waits == waits_before);
    CHECK(*cell(row, 0) == 0x3c);
    /* the stock kernel's wait, which the controller does itself, is counted as endless */
    {
        const uint32_t words[2] = { 0x03800000, 0 };

        /* what mainline does after its second without an interrupt: the channel reset */
        apbh_write(&dma, APBH_CHANNEL_CTRL + SET, 1u << 16);
        link(0x23c8, 0, 0, 2, words);
        CHECK(!go());
        CHECK(gpmi.count[GPMI_COUNT_WAIT_WITHOUT_END] == 1 && waits == waits_before);
        apbh_write(&dma, APBH_CHANNEL_CTRL + SET, 1u << 16);
    }
    /* a reset of the chip ends it */
    m_cmd(false, BYTES(0xff));
    m_wait(true);
    CHECK(go());
    CHECK(gpmi_read(&gpmi, GPMI_STAT) & (1u << 24));

    /* power cut in a program: the host is told once, at the confirm */
    CHECK(nand_fault_arm(&faults, &cut));
    m_cmd(false, BYTES(0x80, 0x00, 0x00, (row + 1) & 0xff, (row + 1) >> 8, 0x00));
    m_out(true, page, NAND_PAGE_RAW);
    CHECK(go());
    CHECK(power_losses == 0);
    m_cmd(false, BYTES(0x10));
    m_wait(false);
    m_cmd(false, BYTES(0x70));
    m_in(true, BUF, 1);
    (void)go();
    CHECK(power_losses == 1);
    CHECK(*cell(row + 1, 99) == 0x3c && *cell(row + 1, 100) == 0xff);
    /* a machine reset later: the controller can report the next loss */
    gpmi_reset(&gpmi);
    CHECK(!gpmi.power_reported);
}

/* ---- error-corrected pages ---- */

enum {
    /* where the tests keep a page's data and metadata, and where reads put them */
    PAY = BUF + 0x2000,
    AUXB = BUF + 0x3000,
    PAY_OUT = BUF + 0x4000,
    AUX_OUT = BUF + 0x5000,
    ECC_META = 10,
    ECC_CHUNK = 512,
    ECC_PARITY = 13,
};

static void fill_page(uint32_t seed)
{
    for (int i = 0; i < NAND_PAGE_DATA; i++) {
        seed = seed * 1103515245u + 12345u;
        at(PAY)[i] = (uint8_t)(seed >> 16);
    }
    for (int i = 0; i < ECC_META; i++) {
        at(AUXB)[i] = (uint8_t)(0xc0 + i);
    }
    memset(at(PAY_OUT), 0x55, 0x1000);
    memset(at(AUX_OUT), 0x55, 0x100);
}

static bool page_out_matches(void)
{
    return memcmp(at(PAY_OUT), at(PAY), NAND_PAGE_DATA) == 0 && memcmp(at(AUX_OUT), at(AUXB), ECC_META) == 0;
}

/* The page as the layout puts it on the chip: where each part of it is. */
static bool cells_hold_the_page(uint32_t row, uint8_t tail)
{
    bool ok = memcmp(cell(row, 0), at(AUXB), ECC_META) == 0;

    for (int k = 0; k < 4; k++) {
        ok = ok && memcmp(cell(row, (uint32_t)(ECC_META + k * (ECC_CHUNK + ECC_PARITY))),
                          at(PAY) + k * ECC_CHUNK, ECC_CHUNK) == 0;
    }
    /* the two bytes after the last parity: zeros when the layout says the page is 2112
     * bytes (the stock clients), never programmed when it says 2110 (mainline) */
    return ok && *cell(row, 2110) == tail && *cell(row, 2111) == tail;
}

static void flip_cell_bits(uint32_t row, uint32_t first_bit, int bits)
{
    for (int i = 0; i < bits; i++) {
        uint32_t bit = first_bit + 61u * (uint32_t)i;

        *cell(row, bit / 8) ^= (uint8_t)(1u << (bit % 8));
    }
}

static void test_boot_loader_error_corrected_pages(void)
{
    const uint32_t ecc_write[6] = { 0x00800000, 0, 0x000031ff, 2112, PAY, AUXB };
    const uint32_t wait[1] = { 0x03800000 };
    const uint32_t ecc_read[6] = { 0x01800840, 0, 0x000011ff, 2112, PAY_OUT, AUX_OUT };
    const uint32_t ecc_off[3] = { 0x03800840, 0, 0 };
    uint32_t row = 33 * 64 + 7;

    start();
    fill_page(1);
    CHECK(uboot_cmd(BYTES(0xff)));
    /* program: command and address, the one-structure encoded write, the confirm */
    CHECK(uboot_cmd(BYTES(0x80, 0x00, 0x00, row & 0xff, row >> 8, 0x00)));
    CHECK(uboot_go(0x60c8, 0, 0, 6, ecc_write));
    /* it then polls the BCH block's completion bit and clears it */
    CHECK(bch_read(&bch, BCH_CTRL) & BCH_CTRL_COMPLETE_IRQ);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    CHECK(uboot_cmd(BYTES(0x10)));
    CHECK(uboot_ready() && cells_hold_the_page(row, 0x00));

    /* read: the set-up, then its four-structure chain */
    CHECK(uboot_cmd(BYTES(0x00, 0x00, 0x00, row & 0xff, row >> 8, 0x00)));
    CHECK(uboot_cmd(BYTES(0x30)));
    link(0x10a4, 0, 0, 1, wait);
    link(0x6084, 0, 0, 6, ecc_read);
    link(0x30a4, 0, 0, 3, ecc_off);
    link(0x0048, 0, 0, 0, NULL);
    CHECK(go());
    CHECK(bch_read(&bch, BCH_CTRL) & BCH_CTRL_COMPLETE_IRQ);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    CHECK(page_out_matches());
    /* the status bytes it reads at 12 to 15 of the auxiliary buffer */
    CHECK(at(AUX_OUT)[12] == 0 && at(AUX_OUT)[13] == 0 && at(AUX_OUT)[14] == 0 && at(AUX_OUT)[15] == 0);
    CHECK(!(gpmi_read(&gpmi, GPMI_ECCCTRL) & GPMI_ECCCTRL_ENABLE_ECC));
    CHECK(line_changes == 2);
    CHECK(gpmi_counted_all() == 0 && chip_counted_all() == 0 && dma_counted_all() == 0);

    /* an erased page: every block's status says so, and the data is all ones */
    CHECK(uboot_cmd(BYTES(0x00, 0x00, 0x00, (row + 1) & 0xff, (row + 1) >> 8, 0x00)));
    CHECK(uboot_cmd(BYTES(0x30)));
    link(0x10a4, 0, 0, 1, wait);
    link(0x6084, 0, 0, 6, ecc_read);
    link(0x30a4, 0, 0, 3, ecc_off);
    link(0x0048, 0, 0, 0, NULL);
    CHECK(go());
    CHECK(at(AUX_OUT)[12] == 0xff && at(AUX_OUT)[15] == 0xff && at(PAY_OUT)[0] == 0xff && at(AUX_OUT)[0] == 0xff);
}

static void test_stock_kernel_error_corrected_pages(void)
{
    const uint32_t ecc_write[6] = { 0x00800000, 0, 0x000031ff, 2112, PAY, AUXB };
    const uint32_t wait[2] = { 0x03800000, 0 };
    /* a handle on the read: it comes back in the BCH block's status with the chip select */
    const uint32_t ecc_read[6] = { 0x01800840, 0, 0x0abc11ff, 2112, PAY_OUT, AUX_OUT };
    const uint32_t ecc_off[3] = { 0x03800840, 0, 0 };
    uint32_t row = 50 * 64;

    start();
    fill_page(2);
    /* it enables the BCH interrupt once and waits for it after writes as after reads */
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_COMPLETE_IRQ_EN);
    CHECK(stock_cmd(BYTES(0xff)));
    CHECK(stock_cmd(BYTES(0x80, 0x00, 0x00, row & 0xff, row >> 8, 0x00)));
    link(0x63c8, 0, 0, 6, ecc_write);
    CHECK(go());
    CHECK(bch_irq(&bch));
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    CHECK(!bch_irq(&bch));
    CHECK(stock_cmd(BYTES(0x10)));
    CHECK(cells_hold_the_page(row, 0x00));

    /* three wrong bits in the second block, one in the first block's parity */
    flip_cell_bits(row, (ECC_META + ECC_CHUNK + ECC_PARITY) * 8 + 100, 3);
    flip_cell_bits(row, (ECC_META + ECC_CHUNK) * 8 + 5, 1);
    CHECK(stock_cmd(BYTES(0x00, 0x00, 0x00, row & 0xff, row >> 8, 0x00)));
    CHECK(stock_cmd(BYTES(0x30)));
    link(0x2304, 0, 0, 2, wait);
    link(0x6384, 0, 0, 6, ecc_read);
    link(0x33c8, 0, 0, 3, ecc_off);
    CHECK(go());
    CHECK(bch_irq(&bch) && page_out_matches());
    CHECK(at(AUX_OUT)[12] == 1 && at(AUX_OUT)[13] == 3 && at(AUX_OUT)[14] == 0 && at(AUX_OUT)[15] == 0);
    CHECK(bch.stat[BCH_STAT_BITS_CORRECTED] == 4);
    /* handle, chip select 0, the first block's status, "corrected" */
    CHECK(bch_read(&bch, BCH_STATUS0) == 0xabc00108);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);

    /* nine in one block: the chain still completes; the block's status says uncorrectable */
    flip_cell_bits(row, (ECC_META + 3 * (ECC_CHUNK + ECC_PARITY)) * 8 + 9, 9);
    CHECK(stock_cmd(BYTES(0x00, 0x00, 0x00, row & 0xff, row >> 8, 0x00)));
    CHECK(stock_cmd(BYTES(0x30)));
    link(0x2304, 0, 0, 2, wait);
    link(0x6384, 0, 0, 6, ecc_read);
    link(0x33c8, 0, 0, 3, ecc_off);
    CHECK(go());
    CHECK(at(AUX_OUT)[15] == 0xfe && at(AUX_OUT)[13] == 3);
    CHECK(memcmp(at(PAY_OUT), at(PAY), 3 * ECC_CHUNK) == 0);
    CHECK(gpmi_counted_all() == 0 && dma_counted_all() == 0);
}

static void test_mainline_error_corrected_pages(void)
{
    const uint32_t ecc_write[6] = { 0x0080083e, 0, 0x000031ff, 2110, PAY, AUXB };
    const uint32_t ecc_read[6] = { 0x0180083e, 0, 0x000011ff, 2110, PAY_OUT, AUX_OUT };
    /* two blocks from the third on: 1050 bytes of the page, a layout of their own */
    const uint32_t part_read[6] = { 0x0180041a, 0, 0x000011ff, 1050, PAY_OUT, AUX_OUT };
    uint32_t row = 90 * 64 + 1;
    uint32_t column = ECC_META + 2 * (ECC_CHUNK + ECC_PARITY);

    start();
    mainline_setup();
    fill_page(3);
    /* it writes the layout before every operation, with its own page size of 2110 */
    bch_write(&bch, BCH_FLASH0LAYOUT0, 0x030a2080);
    bch_write(&bch, BCH_FLASH0LAYOUT1, 0x083e2080);
    m_cmd(false, BYTES(0xff));
    m_wait(true);
    CHECK(go());
    /* program: the whole operation in one chain, the encoded write in the middle of it */
    m_cmd(false, BYTES(0x80, 0x00, 0x00, row & 0xff, row >> 8, 0x00));
    link(0x6384, 0, 0, 6, ecc_write);
    m_cmd(false, BYTES(0x10));
    m_wait(true);
    CHECK(go());
    /* after every operation: the enable and the status are cleared */
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ_EN);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    CHECK(cells_hold_the_page(row, 0xff));

    /* read: the enable set first; the decoding structure is the chain's last, and the
     * engine does not wait for the controller on it */
    flip_cell_bits(row, 200, 2);
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_COMPLETE_IRQ_EN);
    m_cmd(false, BYTES(0x00, 0x00, 0x00, row & 0xff, row >> 8, 0x00));
    m_cmd(false, BYTES(0x30));
    m_wait(false);
    link(0x6348, 0, 0, 6, ecc_read);
    CHECK(go());
    CHECK(bch_irq(&bch) && page_out_matches());
    CHECK(at(AUX_OUT)[12] == 2 && at(AUX_OUT)[13] == 0);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ_EN);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);

    /* part of the page: change the read column to the third block, give the block a
     * layout with no metadata and one block after the first, and decode from there */
    memset(at(PAY_OUT), 0x55, 0x1000);
    memset(at(AUX_OUT), 0x55, 0x100);
    bch_write(&bch, BCH_FLASH0LAYOUT0, 0x01002080);
    bch_write(&bch, BCH_FLASH0LAYOUT1, 0x041a2080);
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_COMPLETE_IRQ_EN);
    m_cmd(false, BYTES(0x00, column & 0xff, column >> 8, row & 0xff, row >> 8, 0x00));
    m_cmd(false, BYTES(0x30));
    m_wait(false);
    link(0x6348, 0, 0, 6, part_read);
    CHECK(go());
    CHECK(memcmp(at(PAY_OUT), at(PAY) + 2 * ECC_CHUNK, 2 * ECC_CHUNK) == 0);
    CHECK(at(PAY_OUT)[2 * ECC_CHUNK] == 0x55);
    /* with no metadata the status bytes are at the start of the auxiliary buffer */
    CHECK(at(AUX_OUT)[0] == 0 && at(AUX_OUT)[1] == 0 && at(AUX_OUT)[4] == 0x55);
    CHECK(gpmi_counted_all() == 0 && chip_counted_all() == 0 && dma_counted_all() == 0);
}

static void test_error_correction_refusals(void)
{
    static const uint32_t first_block_only[6] = { 0x01800840, 0, 0x00001100, 2112, PAY_OUT, AUX_OUT };
    static const uint32_t encode_on_a_read[6] = { 0x01800840, 0, 0x000031ff, 2112, PAY_OUT, AUX_OUT };
    static const uint32_t ecc_read[6] = { 0x01800840, 0, 0x000011ff, 2112, PAY_OUT, AUX_OUT };
    static const uint32_t short_read[6] = { 0x01800400, 0, 0x000011ff, 1024, PAY_OUT, AUX_OUT };
    static const uint32_t bad_buffer[6] = { 0x01800840, 0, 0x000011ff, 2112, 0x1000, AUX_OUT };

    /* a buffer mask other than the whole page: the status register says so */
    start();
    link(0x6348, 0, 0, 6, first_block_only);
    CHECK(!go());
    CHECK(gpmi.count[GPMI_COUNT_ECC_SETUP] == 1 && apbh_read(&dma, APBH_CTRL2) == 1);
    CHECK(gpmi_read(&gpmi, GPMI_STAT) & GPMI_STAT_INVALID_BUFFER_MASK);
    /* its recovery: acknowledge, reset the channel, carry on */
    apbh_write(&dma, APBH_CTRL2 + CLR, 1);
    apbh_write(&dma, APBH_CHANNEL_CTRL + SET, 1u << 16);
    CHECK(stock_cmd(BYTES(0x70)));
    CHECK(stock_in(BUF, 1) && at(BUF)[0] == 0xe0);

    /* the encode command on a read */
    start();
    link(0x6348, 0, 0, 6, encode_on_a_read);
    CHECK(!go() && gpmi.count[GPMI_COUNT_ECC_SETUP] == 1);

    /* fewer bytes asked of the chip than the layout's page has */
    start();
    link(0x6348, 0, 0, 6, short_read);
    CHECK(!go());
    CHECK(gpmi.count[GPMI_COUNT_ECC_FAILED] == 1 && bch.count[BCH_COUNT_SHORT_PAGE] == 1);

    /* the BCH block held in reset */
    start();
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_SFTRST);
    link(0x6348, 0, 0, 6, ecc_read);
    CHECK(!go());
    CHECK(gpmi.count[GPMI_COUNT_ECC_FAILED] == 1 && bch.count[BCH_COUNT_RUN_WHILE_HELD] == 1);

    /* a payload buffer outside memory: the BCH block's bus error */
    start();
    link(0x6348, 0, 0, 6, bad_buffer);
    CHECK(!go());
    CHECK(gpmi.count[GPMI_COUNT_ECC_FAILED] == 1 && bch.count[BCH_COUNT_BUS_ERROR] == 1);

    /* no BCH block behind the controller */
    start();
    gpmi_attach_bch(&gpmi, NULL);
    link(0x6348, 0, 0, 6, ecc_read);
    CHECK(!go() && gpmi.count[GPMI_COUNT_ECC_FAILED] == 1);
}

static void test_refusals(void)
{
    static const uint32_t compare[2] = { 0x02800001, 0 };
    static const uint32_t sixteen[2] = { 0x01000001, 0 };
    static const uint32_t read_cle[2] = { 0x01820001, 0 };
    static const uint32_t seven[7] = { 0x03800000, 0, 0, 0, 0, 0, 0x1234 };
    static const uint32_t in4[2] = { 0x01800004, 0 };

    /* the processor driving the controller itself */
    start();
    gpmi_write(&gpmi, GPMI_CTRL0 + SET, GPMI_CTRL0_RUN);
    CHECK(!(gpmi_read(&gpmi, GPMI_CTRL0) & GPMI_CTRL0_RUN));
    gpmi_write(&gpmi, GPMI_DATA, 0x90);
    CHECK(gpmi.count[GPMI_COUNT_CPU_DRIVEN] == 2);

    /* registers */
    CHECK(gpmi_read(&gpmi, 0x140) == 0 && gpmi_read(&gpmi, 0x004) == 0);
    gpmi_write(&gpmi, GPMI_TIMING0 + SET, 1);
    gpmi_write(&gpmi, 0x200, 1);
    CHECK(gpmi.count[GPMI_COUNT_NO_REGISTER] == 4);
    gpmi_write(&gpmi, GPMI_STAT, 0);
    gpmi_write(&gpmi, GPMI_VERSION, 0);
    CHECK(gpmi.count[GPMI_COUNT_READ_ONLY] == 2);

    /* commands the model has none of */
    link(0x23c8, 0, 0, 2, compare);
    CHECK(!go());
    CHECK(gpmi.count[GPMI_COUNT_READ_AND_COMPARE] == 1 && apbh_read(&dma, APBH_CTRL2) == 1);
    start();
    link(0x23c8, 0, 0, 2, sixteen);
    CHECK(!go() && gpmi.count[GPMI_COUNT_WORD_LENGTH] == 1);
    start();
    link(0x23c8, 0, 0, 2, read_cle);
    CHECK(!go() && gpmi.count[GPMI_COUNT_READ_OF_LATCH] == 1);

    /* more PIO words than registers for them: the extra one is dropped */
    start();
    link(0x73c8, 0, 0, 7, seven);
    CHECK(go() && gpmi.count[GPMI_COUNT_PIO_BEYOND] == 1);
    CHECK(gpmi_read(&gpmi, GPMI_CTRL1) == 0x0004000c);

    /* data with no command to take it: the engine's transfer ends early */
    start();
    link(0x03c9, 4, BUF, 0, NULL);
    CHECK(!go());
    CHECK(gpmi.count[GPMI_COUNT_DATA_WITHOUT_COMMAND] == 1 && apbh_read(&dma, APBH_CTRL2) == 1);

    /* more data than the command asked for */
    start();
    link(0x2304, 0, 0, 2, in4);
    link(0x03c9, 8, BUF, 0, NULL);
    CHECK(!go());
    CHECK(dma.count[APBH_COUNT_TERMINATED] == 1);

    /* a command started over one that still had bytes to move */
    start();
    link(0x2304, 0, 0, 2, in4);
    link(0x23c8, 0, 0, 2, in4);
    (void)go();
    CHECK(gpmi.count[GPMI_COUNT_COMMAND_ABANDONED] == 1);

    /* a command while the controller is held in reset */
    start();
    gpmi_write(&gpmi, GPMI_CTRL0 + SET, GPMI_CTRL0_SFTRST);
    link(0x13c8, 0, 0, 1, in4);
    CHECK(!go());
    CHECK(gpmi.count[GPMI_COUNT_RUN_WHILE_HELD] == 1 && apbh_read(&dma, APBH_CTRL2) == 1);
    CHECK(gpmi_read(&gpmi, GPMI_CTRL0) >> 30 == 3);
}

int main(void)
{
    image = malloc(nand_image_size(&nand_mx30lf2g18ac));
    if (!image) {
        fprintf(stderr, "gpmi_test: no memory for the image\n");
        return 2;
    }

    RUN(test_reset_values_and_reset_sequence);
    RUN(test_stock_kernel_identifies_the_chip);
    RUN(test_stock_kernel_reads_a_raw_page);
    RUN(test_mainline_whole_operations);
    RUN(test_mainline_probes_a_second_chip_select);
    RUN(test_boot_loader_cache_read);
    RUN(test_program_and_erase);
    RUN(test_write_protect_follows_the_controller);
    RUN(test_waiting_for_a_busy_chip);
    RUN(test_faults_reach_each_client);
    RUN(test_boot_loader_error_corrected_pages);
    RUN(test_stock_kernel_error_corrected_pages);
    RUN(test_mainline_error_corrected_pages);
    RUN(test_error_correction_refusals);
    RUN(test_refusals);

    free(image);
    return check_report("gpmi");
}
