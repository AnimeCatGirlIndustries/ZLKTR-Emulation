/*
 * Host test of the BCH block model (../bch.c): its register window, the code against
 * parities from an implementation that is not ours (bch_vectors.h), and whole pages in the
 * layouts the NAND clients program.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>

#include "bch.h"
#include "check.h"
#include "ram.h"
#include "bch_vectors.h"

#define SET 0x4
#define CLR 0x8
#define TOG 0xc

/* the layout every client gives the deck's chip, with the stock page size and mainline's */
#define LAYOUT0_DECK 0x030a2080
#define LAYOUT1_DECK 0x08402080
#define LAYOUT1_MAINLINE 0x083e2080

enum {
    PAYLOAD = BUF,
    AUX = BUF + 0x2000,
    PAYLOAD_OUT = BUF + 0x4000,
    AUX_OUT = BUF + 0x6000,
    META = 10,
    CHUNK = 512,
    PARITY = 13,
    PAGE = 2110,
};

static Bch bch;
static uint8_t stream[BCH_STREAM_MAX];
static uint32_t stream_bytes;

static uint32_t lcg_state;

static uint8_t lcg_byte(void)
{
    lcg_state = lcg_state * 1103515245u + 12345u;
    return (uint8_t)(lcg_state >> 16);
}

static uint32_t counted_all(void)
{
    uint32_t total = 0;

    for (int i = 0; i < BCH_COUNT_KINDS; i++) {
        total += bch.count[i];
    }
    return total;
}

/* The block out of reset with a layout, and a page's data and metadata in memory. */
static void start(uint32_t layout0, uint32_t layout1)
{
    memset(ram, 0, sizeof(ram));
    bch_init(&bch, &memory, NULL);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_SFTRST);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_CLKGATE);
    bch_write(&bch, BCH_FLASH0LAYOUT0, layout0);
    bch_write(&bch, BCH_FLASH0LAYOUT1, layout1);
    bch_write(&bch, BCH_LAYOUTSELECT, 0);
    lcg_state = 0xbeef;
    for (int i = 0; i < 4 * CHUNK; i++) {
        at(PAYLOAD)[i] = lcg_byte();
    }
    for (int i = 0; i < META; i++) {
        at(AUX)[i] = (uint8_t)(0xa0 + i);
    }
}

static void flip(uint32_t bit)
{
    stream[bit / 8] ^= (uint8_t)(1u << (bit % 8));
}

static bool encode(void)
{
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    return bch_encode(&bch, 0, 0x123, stream, &stream_bytes, PAYLOAD, AUX);
}

static bool decode(void)
{
    memset(at(PAYLOAD_OUT), 0x55, 0x1000);
    memset(at(AUX_OUT), 0x55, 0x40);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    return bch_decode(&bch, 0, 0x123, stream, stream_bytes, PAYLOAD_OUT, AUX_OUT);
}

static void test_reset_values_and_reset_sequence(void)
{
    bch_init(&bch, &memory, NULL);
    CHECK(bch_read(&bch, BCH_CTRL) == 0xc0000000);
    CHECK(bch_read(&bch, BCH_STATUS0) == 0x00000010);
    CHECK(bch_read(&bch, BCH_LAYOUTSELECT) == 0xe4e4e4e4);
    CHECK(bch_read(&bch, BCH_FLASH0LAYOUT0) == 0x070a4080);
    CHECK(bch_read(&bch, BCH_FLASH0LAYOUT1) == 0x10da4080);
    CHECK(bch_read(&bch, 0x0f0) == 0x10da4080);
    CHECK(bch_read(&bch, BCH_BLOCKNAME) == 0x20484342);
    CHECK(bch_read(&bch, BCH_VERSION) == 0x01000000);

    /* the drivers' reset: clear both, set reset, see the gate come up, clear both */
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_SFTRST);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_CLKGATE);
    CHECK(bch_read(&bch, BCH_CTRL) == 0);
    bch_write(&bch, BCH_FLASH0LAYOUT0, 0x030a2080);
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_SFTRST);
    CHECK(bch_read(&bch, BCH_CTRL) & BCH_CTRL_CLKGATE);
    CHECK(bch_read(&bch, BCH_FLASH0LAYOUT0) == 0x070a4080);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_SFTRST);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_CLKGATE);
    CHECK(bch_read(&bch, BCH_CTRL) == 0);
    CHECK(counted_all() == 0);
}

static void test_layout_and_interrupt_enable(void)
{
    BchLayout layout;

    start(LAYOUT0_DECK, LAYOUT1_DECK);
    CHECK(bch_read(&bch, BCH_FLASH0LAYOUT0) == 0x030a2080);
    CHECK(bch_read(&bch, BCH_FLASH0LAYOUT1) == 0x08402080);
    CHECK(bch_layout(&bch, 0, &layout));
    CHECK(layout.nblocks == 3 && layout.meta == 10 && layout.data0 == 512 && layout.datan == 512);
    CHECK(layout.strength0 == 8 && layout.strengthn == 8 && layout.page_size == 2112);
    CHECK(bch_stream_bytes(&layout) == 2110);
    /* the reset layout: 4 KiB pages, strength 16, eight blocks */
    bch_write(&bch, BCH_LAYOUTSELECT, 1);
    CHECK(bch_layout(&bch, 0, &layout));
    CHECK(layout.nblocks == 7 && layout.strength0 == 16 && bch_stream_bytes(&layout) == 4314);

    /* the enable is set and cleared around operations; clearing a clear status is routine */
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_COMPLETE_IRQ_EN);
    CHECK(bch_read(&bch, BCH_CTRL) == BCH_CTRL_COMPLETE_IRQ_EN && !bch_irq(&bch));
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ_EN);
    CHECK(bch_read(&bch, BCH_CTRL) == 0);
    bch_write(&bch, BCH_MODE + TOG, 0x3);
    CHECK(bch_read(&bch, BCH_MODE) == 3);
    CHECK(counted_all() == 0);
}

static void test_register_refusals(void)
{
    bch_init(&bch, &memory, NULL);
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_SFTRST | BCH_CTRL_CLKGATE);
    CHECK(bch_read(&bch, 0x060) == 0 && bch_read(&bch, 0x170) == 0 && bch_read(&bch, 0x004) == 0);
    bch_write(&bch, 0x060, 1);
    CHECK(bch.count[BCH_COUNT_NO_REGISTER] == 4);
    bch_write(&bch, BCH_STATUS0, 0);
    bch_write(&bch, BCH_VERSION + SET, 1);
    CHECK(bch.count[BCH_COUNT_READ_ONLY] == 2 && bch_read(&bch, BCH_STATUS0) == 0x10);
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_M2M_ENABLE);
    CHECK(bch.count[BCH_COUNT_MEMORY_TO_MEMORY] == 1 && bch_read(&bch, BCH_CTRL) == 0);
}

static void test_parity_is_the_reference_implementations(void)
{
    static uint8_t data[BCH_BLOCK_BYTES_MAX];
    static uint8_t too_long[1024];
    uint8_t parity[65];

    bch_init(&bch, &memory, NULL);
    for (size_t v = 0; v < sizeof(bch_vectors) / sizeof(bch_vectors[0]); v++) {
        lcg_state = bch_vectors[v].seed;
        for (int i = 0; i < bch_vectors[v].length; i++) {
            data[i] = lcg_byte();
        }
        memset(parity, 0xee, sizeof(parity));
        bch_parity(&bch, data, bch_vectors[v].length, bch_vectors[v].strength, parity);
        CHECK(bch_vectors[v].parity_bytes == (13 * bch_vectors[v].strength + 7) / 8);
        CHECK(memcmp(parity, bch_vectors[v].parity, bch_vectors[v].parity_bytes) == 0);
    }
    /* a block longer than the field's codeword has no parity */
    memset(parity, 0xee, sizeof(parity));
    bch_parity(&bch, too_long, sizeof(too_long), 8, parity);
    CHECK(parity[0] == 0 && parity[12] == 0 && parity[13] == 0xee);
}

static uint8_t first_stream[PAGE];

static void test_a_page_there_and_back(void)
{
    uint8_t first[META + CHUNK];
    uint8_t parity[PARITY];

    /* mainline's layout register says the page is the 2110 bytes the blocks take */
    start(LAYOUT0_DECK, LAYOUT1_MAINLINE);
    CHECK(encode() && stream_bytes == PAGE);
    /* the stock clients' says 2112: the page is that long, its last two bytes zeros, as
     * the unit's pages are; the rest is the same */
    memcpy(first_stream, stream, PAGE);
    start(LAYOUT0_DECK, LAYOUT1_DECK);
    CHECK(encode() && stream_bytes == PAGE + 2);
    CHECK(memcmp(first_stream, stream, PAGE) == 0 && stream[PAGE] == 0 && stream[PAGE + 1] == 0);
    /* on the chip: the metadata, then each block of data followed by its parity */
    CHECK(memcmp(stream, at(AUX), META) == 0);
    for (int k = 0; k < 4; k++) {
        CHECK(memcmp(stream + META + k * (CHUNK + PARITY), at(PAYLOAD) + k * CHUNK, CHUNK) == 0);
    }
    /* the first parity covers the metadata and the first block together */
    memcpy(first, at(AUX), META);
    memcpy(first + META, at(PAYLOAD), CHUNK);
    bch_parity(&bch, first, sizeof(first), 8, parity);
    CHECK(memcmp(stream + META + CHUNK, parity, PARITY) == 0);
    bch_parity(&bch, at(PAYLOAD) + 3 * CHUNK, CHUNK, 8, parity);
    CHECK(memcmp(stream + PAGE - PARITY, parity, PARITY) == 0);
    /* encoding raises the completion status too: one client waits for it */
    CHECK(bch_read(&bch, BCH_CTRL) & BCH_CTRL_COMPLETE_IRQ);
    CHECK(bch_read(&bch, BCH_STATUS0) == 0x12300000);

    CHECK(decode());
    CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD), 4 * CHUNK) == 0);
    CHECK(at(PAYLOAD_OUT)[4 * CHUNK] == 0x55);
    CHECK(memcmp(at(AUX_OUT), at(AUX), META) == 0);
    /* the metadata padded to a word, then a status byte per block, padded to a word */
    CHECK(at(AUX_OUT)[10] == 0 && at(AUX_OUT)[11] == 0);
    CHECK(at(AUX_OUT)[12] == 0 && at(AUX_OUT)[13] == 0 && at(AUX_OUT)[14] == 0 && at(AUX_OUT)[15] == 0);
    CHECK(at(AUX_OUT)[16] == 0x55);
    CHECK(bch_read(&bch, BCH_STATUS0) == 0x12300000);
    CHECK(bch_read(&bch, BCH_CTRL) == BCH_CTRL_COMPLETE_IRQ && !bch_irq(&bch));
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_COMPLETE_IRQ_EN);
    CHECK(bch_irq(&bch));
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    CHECK(!bch_irq(&bch));
    CHECK(bch.stat[BCH_STAT_PAGES_ENCODED] == 1 && bch.stat[BCH_STAT_PAGES_DECODED] == 1);
    CHECK(bch.stat[BCH_STAT_BLOCKS_CLEAN] == 4 && counted_all() == 0);

    /* mainline's page size field: the same page without the two bytes after the parity */
    start(LAYOUT0_DECK, LAYOUT1_MAINLINE);
    CHECK(encode() && stream_bytes == PAGE && decode());
    CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD), 4 * CHUNK) == 0);
}

/* The bit range of block `k` in the page stream, data and parity. */
static void block_bits(int k, uint32_t *first, uint32_t *bits)
{
    *first = k ? (uint32_t)(META + k * (CHUNK + PARITY)) * 8 : 0;
    *bits = (uint32_t)((k ? 0 : META) + CHUNK + PARITY) * 8;
}

static void test_errors_are_corrected_up_to_the_strength(void)
{
    uint32_t first, bits;

    /* one to eight wrong bits in a block, anywhere in its data or parity */
    for (unsigned errors = 1; errors <= 8; errors++) {
        for (int k = 0; k < 4; k++) {
            start(LAYOUT0_DECK, LAYOUT1_DECK);
            CHECK(encode());
            block_bits(k, &first, &bits);
            lcg_state = 77 + errors * 16 + (unsigned)k;
            for (unsigned e = 0; e < errors; e++) {
                /* spread over the block so that no two fall on one bit */
                flip(first + (bits / errors) * e + ((lcg_byte() | (lcg_byte() << 8)) % (bits / errors)));
            }
            CHECK(decode());
            CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD), 4 * CHUNK) == 0);
            CHECK(memcmp(at(AUX_OUT), at(AUX), META) == 0);
            for (int other = 0; other < 4; other++) {
                CHECK(at(AUX_OUT)[12 + other] == (other == k ? errors : 0));
            }
            CHECK(bch_read(&bch, BCH_STATUS0) == (0x12300008u | (k == 0 ? errors << 8 : 0)));
            CHECK(bch.stat[BCH_STAT_BITS_CORRECTED] == errors);
        }
    }
    /* the first and the last bit of a block; eight in a row */
    start(LAYOUT0_DECK, LAYOUT1_DECK);
    CHECK(encode());
    block_bits(2, &first, &bits);
    flip(first);
    flip(first + bits - 1);
    CHECK(decode() && at(AUX_OUT)[14] == 2);
    CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD), 4 * CHUNK) == 0);
    CHECK(encode());
    for (unsigned e = 0; e < 8; e++) {
        flip(first + 1000 + e);
    }
    CHECK(decode() && at(AUX_OUT)[14] == 8);
    CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD), 4 * CHUNK) == 0);
    /* errors in every block at once */
    CHECK(encode());
    for (int k = 0; k < 4; k++) {
        block_bits(k, &first, &bits);
        for (int e = 0; e <= k; e++) {
            flip(first + 100 + 37 * (uint32_t)e);
        }
    }
    CHECK(decode());
    CHECK(at(AUX_OUT)[12] == 1 && at(AUX_OUT)[13] == 2 && at(AUX_OUT)[14] == 3 && at(AUX_OUT)[15] == 4);
    CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD), 4 * CHUNK) == 0);
    CHECK(counted_all() == 0);
}

static void test_too_many_errors_are_reported(void)
{
    uint32_t first, bits;

    for (unsigned errors = 9; errors <= 14; errors++) {
        start(LAYOUT0_DECK, LAYOUT1_DECK);
        CHECK(encode());
        block_bits(1, &first, &bits);
        lcg_state = 4000 + errors;
        for (unsigned e = 0; e < errors; e++) {
            flip(first + (bits / errors) * e + ((lcg_byte() | (lcg_byte() << 8)) % (bits / errors)));
        }
        /* the operation completes; the block's status says it could not be corrected */
        CHECK(decode());
        CHECK(at(AUX_OUT)[13] == BCH_STATUS_UNCORRECTABLE);
        CHECK(at(AUX_OUT)[12] == 0 && at(AUX_OUT)[14] == 0 && at(AUX_OUT)[15] == 0);
        CHECK(bch_read(&bch, BCH_STATUS0) == 0x12300004);
        /* its data is as it was read; the other blocks are right */
        CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD), CHUNK) == 0);
        CHECK(memcmp(at(PAYLOAD_OUT) + 2 * CHUNK, at(PAYLOAD) + 2 * CHUNK, 2 * CHUNK) == 0);
        CHECK(memcmp(at(PAYLOAD_OUT) + CHUNK, stream + META + CHUNK + PARITY, CHUNK) == 0);
        CHECK(bch.stat[BCH_STAT_BLOCKS_UNCORRECTABLE] == 1);
    }
}

static void test_erased_pages(void)
{
    start(LAYOUT0_DECK, LAYOUT1_DECK);
    memset(stream, 0xff, sizeof(stream));
    stream_bytes = PAGE;
    CHECK(decode());
    for (int k = 0; k < 4; k++) {
        CHECK(at(AUX_OUT)[12 + k] == BCH_STATUS_ERASED);
    }
    CHECK(at(PAYLOAD_OUT)[0] == 0xff && at(PAYLOAD_OUT)[2047] == 0xff && at(AUX_OUT)[0] == 0xff);
    CHECK(bch_read(&bch, BCH_STATUS0) == 0x1230ff10);
    CHECK(bch.stat[BCH_STAT_BLOCKS_ERASED] == 4);

    /* one programmed block among erased ones */
    CHECK(encode());
    memset(stream + META + CHUNK + PARITY, 0xff, 3 * (CHUNK + PARITY));
    CHECK(decode());
    CHECK(at(AUX_OUT)[12] == 0 && at(AUX_OUT)[13] == 0xff && at(AUX_OUT)[15] == 0xff);
    CHECK(bch_read(&bch, BCH_STATUS0) == 0x12300000);

    /* a zero bit in an erased block: erased only within the threshold register */
    memset(stream, 0xff, sizeof(stream));
    flip(5000);
    CHECK(decode());
    CHECK(at(AUX_OUT)[12] == 0xff && at(AUX_OUT)[13] != 0xff);
    bch_write(&bch, BCH_MODE, 1);
    CHECK(decode());
    CHECK(at(AUX_OUT)[13] == 0xff);
    CHECK(counted_all() == 0);
}

static void test_part_page_layouts(void)
{
    BchLayout layout;

    /* mainline reads part of a page with a layout of its own: the first block alone */
    start(LAYOUT0_DECK, LAYOUT1_DECK);
    CHECK(encode());
    bch_write(&bch, BCH_FLASH0LAYOUT0, 0x000a2080);
    bch_write(&bch, BCH_FLASH0LAYOUT1, 0x02172080);
    CHECK(bch_layout(&bch, 0, &layout) && bch_stream_bytes(&layout) == 535);
    stream_bytes = 535;
    CHECK(decode());
    CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD), CHUNK) == 0 && at(PAYLOAD_OUT)[CHUNK] == 0x55);
    CHECK(memcmp(at(AUX_OUT), at(AUX), META) == 0 && at(AUX_OUT)[12] == 0 && at(AUX_OUT)[16] == 0x55);

    /* and two later blocks: no metadata, starting where the third block starts, so the
     * status bytes are at the start of the auxiliary buffer */
    bch_write(&bch, BCH_FLASH0LAYOUT0, 0x01002080);
    bch_write(&bch, BCH_FLASH0LAYOUT1, 0x041a2080);
    CHECK(bch_layout(&bch, 0, &layout) && bch_stream_bytes(&layout) == 1050);
    memmove(stream, stream + META + 2 * (CHUNK + PARITY), 1050);
    stream_bytes = 1050;
    flip(77);
    CHECK(decode());
    CHECK(memcmp(at(PAYLOAD_OUT), at(PAYLOAD) + 2 * CHUNK, 2 * CHUNK) == 0);
    CHECK(at(AUX_OUT)[0] == 1 && at(AUX_OUT)[1] == 0 && at(AUX_OUT)[4] == 0x55);
    CHECK(counted_all() == 0);

    /* a block with no code at all passes through */
    start(0x00040004, 0x00140000);
    CHECK(bch_layout(&bch, 0, &layout) && bch_stream_bytes(&layout) == 20);
    CHECK(encode() && stream_bytes == 20);
    CHECK(memcmp(stream, at(AUX), 4) == 0 && memcmp(stream + 4, at(PAYLOAD), 16) == 0);
    CHECK(decode() && at(AUX_OUT)[4] == 0 && memcmp(at(PAYLOAD_OUT), at(PAYLOAD), 16) == 0);
}

static void test_operation_refusals(void)
{
    /* the larger field */
    start(LAYOUT0_DECK | (1u << 10), LAYOUT1_DECK);
    CHECK(!encode() && bch.count[BCH_COUNT_LAYOUT_REFUSED] == 1);
    /* a block too long for the field */
    start(0x00002100, 0x08402080);
    CHECK(!encode() && bch.count[BCH_COUNT_LAYOUT_REFUSED] == 1);
    /* held in reset */
    start(LAYOUT0_DECK, LAYOUT1_DECK);
    bch_write(&bch, BCH_CTRL + SET, BCH_CTRL_CLKGATE);
    CHECK(!encode() && bch.count[BCH_COUNT_RUN_WHILE_HELD] == 1);
    CHECK(!(bch_read(&bch, BCH_CTRL) & BCH_CTRL_COMPLETE_IRQ));
    /* fewer bytes off the chip than the page has */
    start(LAYOUT0_DECK, LAYOUT1_DECK);
    CHECK(encode());
    stream_bytes = PAGE - 1;
    CHECK(!decode() && bch.count[BCH_COUNT_SHORT_PAGE] == 1);
    /* a buffer outside memory */
    stream_bytes = PAGE;
    bch_write(&bch, BCH_CTRL + CLR, BCH_CTRL_COMPLETE_IRQ);
    CHECK(!bch_decode(&bch, 0, 0, stream, stream_bytes, 0x1000, AUX_OUT));
    CHECK(bch.count[BCH_COUNT_BUS_ERROR] == 1 && (bch_read(&bch, BCH_CTRL) & BCH_CTRL_BM_ERROR_IRQ));
    CHECK(!bch_encode(&bch, 0, 0, stream, &stream_bytes, PAYLOAD, 0x1000));
    CHECK(bch.count[BCH_COUNT_BUS_ERROR] == 2);
    /* a completion while the last one's status is still set is noted */
    start(LAYOUT0_DECK, LAYOUT1_DECK);
    CHECK(encode());
    CHECK(bch_encode(&bch, 0, 0, stream, &stream_bytes, PAYLOAD, AUX));
    CHECK(bch.count[BCH_COUNT_COMPLETION_PENDING] == 1);
}

int main(void)
{
    RUN(test_reset_values_and_reset_sequence);
    RUN(test_layout_and_interrupt_enable);
    RUN(test_register_refusals);
    RUN(test_parity_is_the_reference_implementations);
    RUN(test_a_page_there_and_back);
    RUN(test_errors_are_corrected_up_to_the_strength);
    RUN(test_too_many_errors_are_reported);
    RUN(test_erased_pages);
    RUN(test_part_page_layouts);
    RUN(test_operation_refusals);
    return check_report("bch");
}
