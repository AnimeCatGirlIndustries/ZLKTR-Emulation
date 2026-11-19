/*
 * Host test of the APBH DMA engine model (../apbh.c): a fake memory, a stub peripheral
 * behind channel 0, and the chains the three NAND clients build
 * (docs/components/emulator/reference/nand/linux-clients.md and uboot-client.md).
 *   cc -std=c11 -Wall -Wextra -Werror -DXZ_HOST_TEST -I emulator/machine \
 *      emulator/machine/apbh.c tests/unit/emulator_models/apbh_test.c -o apbh_test && ./apbh_test
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <stdio.h>

#include "apbh.h"
#include "check.h"
#include "ram.h"

/* ---- the stub peripheral ---- */

static struct {
    /* every PIO word loaded, in order: the word's index in the top byte's place */
    uint32_t pio_word[64];
    uint32_t pio_value[64];
    int pio_count;
    int kicks;
    bool ready;
    ApbhDeviceState state;
    bool sense;
    /* bytes it will still take or give before ending a transfer early */
    uint32_t budget;
    /* data it gives: a counter */
    uint8_t next_out;
    /* data it was given */
    uint8_t in[70000];
    uint32_t in_count;
} stub;

static void stub_reset(void)
{
    memset(&stub, 0, sizeof(stub));
    stub.ready = true;
    stub.state = APBH_DEVICE_DONE;
    stub.budget = 0xffffffff;
}

static void stub_pio(void *opaque, unsigned word, uint32_t value)
{
    (void)opaque;
    /* the first 64 are kept; all are counted */
    if (stub.pio_count < 64) {
        stub.pio_word[stub.pio_count] = word;
        stub.pio_value[stub.pio_count] = value;
    }
    stub.pio_count++;
}

static void stub_kick(void *opaque)
{
    (void)opaque;
    stub.kicks++;
}

static bool stub_ready(void *opaque)
{
    (void)opaque;
    return stub.ready;
}

static uint32_t stub_to_memory(void *opaque, uint8_t *buffer, uint32_t length)
{
    (void)opaque;
    if (length > stub.budget) {
        length = stub.budget;
    }
    for (uint32_t i = 0; i < length; i++) {
        buffer[i] = stub.next_out++;
    }
    stub.budget -= length;
    return length;
}

static uint32_t stub_from_memory(void *opaque, const uint8_t *buffer, uint32_t length)
{
    (void)opaque;
    if (length > stub.budget) {
        length = stub.budget;
    }
    memcpy(stub.in + stub.in_count, buffer, length);
    stub.in_count += length;
    stub.budget -= length;
    return length;
}

static ApbhDeviceState stub_state(void *opaque)
{
    (void)opaque;
    return stub.state;
}

static bool stub_sense(void *opaque)
{
    (void)opaque;
    return stub.sense;
}

static const ApbhDevice stub_device = {
    stub_pio, stub_kick, stub_ready, stub_to_memory, stub_from_memory, stub_state, stub_sense,
};

/* ---- the engine under test ---- */

static Apbh dma;

#define CH(n, reg) (APBH_CH0 + (n) * APBH_CH_STRIDE + (reg))
#define SET 0x4
#define CLR 0x8
#define TOG 0xc

static uint32_t counted_all(void)
{
    uint32_t total = 0;

    for (int i = 0; i < APBH_COUNT_KINDS; i++) {
        total += dma.count[i];
    }
    return total;
}

/* The block out of reset with its clocks on, as every driver leaves it. */
static void start(void)
{
    memset(ram, 0, sizeof(ram));
    stub_reset();
    apbh_init(&dma, &memory, NULL);
    apbh_attach(&dma, 0, &stub_device, NULL);
    apbh_write(&dma, APBH_CTRL0 + CLR, APBH_CTRL0_SFTRST);
    apbh_write(&dma, APBH_CTRL0 + CLR, APBH_CTRL0_CLKGATE);
}

static void go(unsigned channel, uint32_t first)
{
    apbh_write(&dma, CH(channel, APBH_CH_NXTCMDAR), first);
    apbh_write(&dma, CH(channel, APBH_CH_SEMA), 1);
}

static uint32_t state_of(unsigned channel)
{
    return apbh_read(&dma, CH(channel, APBH_CH_DEBUG1)) & 0x1f;
}

static void test_reset_values_and_reset_sequence(void)
{
    apbh_init(&dma, &memory, NULL);
    CHECK(apbh_read(&dma, APBH_CTRL0) == 0xe0000000);
    CHECK(apbh_read(&dma, APBH_CTRL1) == 0 && apbh_read(&dma, APBH_CTRL2) == 0);
    CHECK(apbh_read(&dma, APBH_DMA_BURST_SIZE) == 0x00555555);
    CHECK(apbh_read(&dma, APBH_VERSION) == 0x03010000);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_DEBUG1)) == 0x00a00000);
    CHECK(apbh_read(&dma, CH(15, APBH_CH_DEBUG1)) == 0x00a00000);
    /* the stock kernel takes the major version to choose its register offsets */
    CHECK(apbh_read(&dma, APBH_VERSION) >> 24 >= 3);

    /* the reset the drivers do, through the aliases: clear both, set reset, see the gate
     * come up by itself, clear both again */
    apbh_write(&dma, APBH_CTRL0 + CLR, APBH_CTRL0_SFTRST);
    CHECK(!(apbh_read(&dma, APBH_CTRL0) & APBH_CTRL0_SFTRST));
    apbh_write(&dma, APBH_CTRL0 + CLR, APBH_CTRL0_CLKGATE);
    CHECK(apbh_read(&dma, APBH_CTRL0) == 0x20000000);
    apbh_write(&dma, APBH_CTRL1 + SET, 0x00010000);
    apbh_write(&dma, APBH_CTRL0 + SET, APBH_CTRL0_SFTRST);
    CHECK(apbh_read(&dma, APBH_CTRL0) & APBH_CTRL0_CLKGATE);
    /* and it took the block back to its defaults */
    CHECK(apbh_read(&dma, APBH_CTRL1) == 0);
    apbh_write(&dma, APBH_CTRL0 + CLR, APBH_CTRL0_SFTRST);
    apbh_write(&dma, APBH_CTRL0 + CLR, APBH_CTRL0_CLKGATE);
    CHECK(apbh_read(&dma, APBH_CTRL0) == 0x20000000);

    /* the stock kernel does the same with plain writes of the register */
    apbh_write(&dma, APBH_CTRL0, apbh_read(&dma, APBH_CTRL0) | APBH_CTRL0_SFTRST);
    CHECK((apbh_read(&dma, APBH_CTRL0) >> 30) == 3);
    apbh_write(&dma, APBH_CTRL0, apbh_read(&dma, APBH_CTRL0) & ~APBH_CTRL0_SFTRST);
    apbh_write(&dma, APBH_CTRL0, apbh_read(&dma, APBH_CTRL0) & ~APBH_CTRL0_CLKGATE);
    CHECK(apbh_read(&dma, APBH_CTRL0) == 0x20000000);

    /* burst enables, toggle, reserved bits */
    apbh_write(&dma, APBH_CTRL0 + SET, 0x10000000);
    apbh_write(&dma, APBH_CTRL0 + TOG, 0x20000000);
    CHECK(apbh_read(&dma, APBH_CTRL0) == 0x10000000);
    apbh_write(&dma, APBH_CTRL0 + SET, 0x0fff0000);
    CHECK(apbh_read(&dma, APBH_CTRL0) == 0x10000000);
    CHECK(counted_all() == 0);
}

static void test_command_chain(void)
{
    /* "send command": three PIO words, then the command and address bytes out */
    static const uint32_t words[3] = { 0x00830006, 0, 0 };
    static const uint8_t bytes[6] = { 0x00, 0x00, 0x08, 0x40, 0x01, 0x00 };
    uint32_t first;

    start();
    memcpy(at(BUF), bytes, sizeof(bytes));
    first = ccw(0, 0x3304, 0, 0, 3, words);
    ccw(1, 0x03ca, 6, BUF, 0, NULL);
    go(0, first);

    CHECK(stub.pio_count == 3 && stub.kicks == 1);
    CHECK(stub.pio_word[0] == 0 && stub.pio_value[0] == 0x00830006);
    CHECK(stub.pio_word[1] == 1 && stub.pio_word[2] == 2);
    CHECK(stub.in_count == 6 && memcmp(stub.in, bytes, 6) == 0);
    /* completion: the status bit, no interrupt until it is enabled */
    CHECK(apbh_read(&dma, APBH_CTRL1) == 0x00000001);
    CHECK(!apbh_irq(&dma));
    apbh_write(&dma, APBH_CTRL1 + SET, 0x00010000);
    CHECK(apbh_irq(&dma));
    /* the semaphore ran out; the chain ended on its last structure */
    CHECK(apbh_read(&dma, CH(0, APBH_CH_SEMA)) == 0);
    CHECK(state_of(0) == 0x1e);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_CURCMDAR)) == first + CCW_SIZE);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_CMD)) == (0x03ca | (6u << 16)));
    CHECK(apbh_read(&dma, CH(0, APBH_CH_BAR)) == BUF);
    /* acknowledge as mainline does: its own bit only */
    apbh_write(&dma, APBH_CTRL1 + CLR, 1);
    CHECK(!apbh_irq(&dma) && apbh_read(&dma, APBH_CTRL1) == 0x00010000);
    CHECK(counted_all() == 0);
}

static void test_data_in_chain(void)
{
    /* "read data": two PIO words, then 2112 bytes from the peripheral into memory */
    static const uint32_t words[2] = { 0x01800840, 0 };

    start();
    ccw(0, 0x2304, 0, 0, 2, words);
    ccw(1, 0x03c9, 2112, BUF, 0, NULL);
    at(BUF - 1)[0] = 0xee;
    at(BUF + 2112)[0] = 0xee;
    go(0, CCW);
    CHECK(stub.pio_count == 2 && stub.kicks == 1);
    for (int i = 0; i < 2112; i++) {
        CHECK(at(BUF)[i] == (uint8_t)i);
    }
    CHECK(at(BUF - 1)[0] == 0xee && at(BUF + 2112)[0] == 0xee);
    CHECK(apbh_read(&dma, APBH_CTRL1) == 1 && counted_all() == 0);
}

static void test_one_byte_reads_continue_the_stream(void)
{
    /* the stock kernel reads an ID a byte per chain: each chain picks up where the
     * peripheral's output had got to */
    static const uint32_t words[2] = { 0x01800001, 0 };

    start();
    for (int i = 0; i < 5; i++) {
        ccw(0, 0x2304, 0, 0, 2, words);
        ccw(1, 0x03c9, 1, BUF + (uint32_t)i, 0, NULL);
        go(0, CCW);
        apbh_write(&dma, APBH_CTRL1 + CLR, 1);
    }
    CHECK(at(BUF)[0] == 0 && at(BUF)[1] == 1 && at(BUF)[4] == 4);
    CHECK(stub.kicks == 5 && counted_all() == 0);
}

static void test_mainline_whole_operation_waits_for_ready(void)
{
    /* a page read as mainline builds it, one chain: command and addresses, the confirm,
     * wait for ready, then the data in */
    static const uint32_t cmd_words[3] = { 0x00830006, 0, 0 };
    static const uint32_t confirm_words[3] = { 0x00830001, 0, 0 };
    static const uint32_t wait_words[2] = { 0x03800000, 0 };
    static const uint32_t data_words[6] = { 0x01800040, 0, 0, 0, 0, 0 };

    start();
    apbh_write(&dma, APBH_CTRL1 + SET, 0x00010000);
    ccw(0, 0x3304, 0, 0, 3, cmd_words);
    ccw(1, 0x0386, 6, BUF, 0, NULL);
    ccw(2, 0x3304, 0, 0, 3, confirm_words);
    ccw(3, 0x0386, 1, BUF + 16, 0, NULL);
    ccw(4, 0x23a4, 0, 0, 2, wait_words);
    ccw(5, 0x6304, 0, 0, 6, data_words);
    ccw(6, 0x03c9, 64, BUF + 32, 0, NULL);

    /* the chip is busy when the chain reaches the wait */
    stub.ready = false;
    go(0, CCW);
    CHECK(state_of(0) == 0x1f);
    CHECK(stub.kicks == 2 && stub.in_count == 7);
    CHECK(!apbh_irq(&dma) && apbh_read(&dma, CH(0, APBH_CH_SEMA)) == 0x00010000);
    /* nothing moves it but the chip coming ready */
    apbh_poke(&dma, 0);
    CHECK(state_of(0) == 0x1f);
    stub.ready = true;
    apbh_poke(&dma, 0);
    CHECK(state_of(0) == 0x1e && apbh_irq(&dma));
    CHECK(stub.kicks == 4 && stub.pio_count == 14);
    CHECK(at(BUF + 32)[0] == 0 && at(BUF + 32)[63] == 63);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_SEMA)) == 0);
    CHECK(counted_all() == 0);
}

static void test_wait_for_end_of_command(void)
{
    static const uint32_t words[6] = { 0x01800840, 0, 0x11ff, 2112, BUF, BUF + 0x1000 };

    /* with the flag, the engine waits for the peripheral to finish */
    start();
    ccw(0, 0x63c8, 0, 0, 6, words);
    stub.state = APBH_DEVICE_BUSY;
    go(0, CCW);
    CHECK(state_of(0) == 0x15 && apbh_read(&dma, APBH_CTRL1) == 0);
    CHECK(stub.kicks == 1 && stub.pio_value[5] == BUF + 0x1000);
    stub.state = APBH_DEVICE_DONE;
    apbh_poke(&dma, 0);
    CHECK(state_of(0) == 0x1e && apbh_read(&dma, APBH_CTRL1) == 1);

    /* without it (mainline's error-corrected read), it does not */
    start();
    ccw(0, 0x6348, 0, 0, 6, words);
    stub.state = APBH_DEVICE_BUSY;
    go(0, CCW);
    CHECK(state_of(0) == 0x1e && apbh_read(&dma, APBH_CTRL1) == 1);
    CHECK(counted_all() == 0);
}

static void test_boot_loader_start_and_channel_reset(void)
{
    /* the boot loader writes the pointer and the semaphore with the channel's clock
     * gated, then opens the gate; and resets the channel after every chain */
    static const uint32_t words[1] = { 0x00830001 };
    uint32_t last;

    start();
    apbh_write(&dma, APBH_CTRL0 + SET, 1);
    last = ccw(0, 0x13c8, 0, 0, 1, words);
    /* its last structure's successor is itself; it is not to be followed */
    put32(last, last);
    go(0, CCW);
    CHECK(stub.kicks == 0 && apbh_read(&dma, APBH_CTRL1) == 0);
    apbh_write(&dma, APBH_CTRL0 + CLR, 1);
    CHECK(stub.kicks == 1 && apbh_read(&dma, APBH_CTRL1) == 1);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_SEMA)) == 0);

    apbh_write(&dma, APBH_CTRL1 + CLR, 1);
    apbh_write(&dma, APBH_CHANNEL_CTRL + SET, 1u << 16);
    /* the reset bit clears itself; the channel is as new and usable */
    CHECK(apbh_read(&dma, APBH_CHANNEL_CTRL) == 0);
    CHECK(state_of(0) == 0 && apbh_read(&dma, CH(0, APBH_CH_NXTCMDAR)) == 0);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_CURCMDAR)) == 0);
    go(0, CCW);
    CHECK(stub.kicks == 2 && apbh_read(&dma, APBH_CTRL1) == 1);

    /* resets of channels that are not there are accepted (it resets eight at start) */
    apbh_write(&dma, APBH_CHANNEL_CTRL + SET, 0x00ff0000);
    CHECK(apbh_read(&dma, APBH_CHANNEL_CTRL) == 0 && counted_all() == 0);
}

static void test_next_chain_without_a_reset(void)
{
    /* the kernels start chain after chain with only the pointer and the semaphore */
    static const uint32_t words[1] = { 0x00830001 };

    start();
    ccw(0, 0x13c8, 0, 0, 1, words);
    ccw(4, 0x13c8, 0, 0, 1, words);
    go(0, CCW);
    go(0, CCW + 4 * CCW_SIZE);
    go(0, CCW);
    CHECK(stub.kicks == 3 && counted_all() == 0);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_CURCMDAR)) == CCW);
}

static void test_semaphore_counts_structures(void)
{
    /* every structure decrements: the semaphore says how many may run */
    static const uint32_t words[1] = { 0 };

    start();
    for (int i = 0; i < 5; i++) {
        ccw(i, 0x1044, 0, 0, 1, words); /* CHAIN, DEC_SEM, one PIO word */
    }
    apbh_write(&dma, CH(0, APBH_CH_NXTCMDAR), CCW);
    apbh_write(&dma, CH(0, APBH_CH_SEMA), 2);
    CHECK(stub.kicks == 2 && state_of(0) == 0);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_SEMA)) == 0);
    /* more are let through from where it stopped */
    apbh_write(&dma, CH(0, APBH_CH_SEMA), 1);
    CHECK(stub.kicks == 3);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_CURCMDAR)) == CCW + 2 * CCW_SIZE);
    /* writing nothing adds nothing */
    apbh_write(&dma, CH(0, APBH_CH_SEMA), 0);
    CHECK(stub.kicks == 3 && counted_all() == 0);
}

static void test_peripheral_ends_a_transfer_early(void)
{
    static const uint32_t words[2] = { 0x01800040, 0 };

    /* with halt-on-terminate, as every client sets it: error interrupt, channel stopped */
    start();
    ccw(0, 0x2304, 0, 0, 2, words);
    ccw(1, 0x03c9, 64, BUF, 0, NULL);
    stub.budget = 10;
    go(0, CCW);
    CHECK(apbh_read(&dma, APBH_CTRL2) == 0x00000001); /* error, cause: termination */
    CHECK(apbh_read(&dma, APBH_CTRL1) == 0 && state_of(0) == 0x1d);
    CHECK(apbh_irq(&dma)); /* with no enable of its own */
    CHECK(dma.count[APBH_COUNT_TERMINATED] == 1);
    CHECK(at(BUF)[9] == 9 && at(BUF)[10] == 0);
    /* only a channel reset restarts it */
    stub.budget = 0xffffffff;
    go(0, CCW);
    CHECK(stub.kicks == 1);
    apbh_write(&dma, APBH_CTRL2 + CLR, 1);
    CHECK(!apbh_irq(&dma));
    apbh_write(&dma, APBH_CHANNEL_CTRL + SET, 1u << 16);
    go(0, CCW);
    CHECK(stub.kicks == 2 && apbh_read(&dma, APBH_CTRL1) == 1);

    /* without the flag the structure completes as if its count had run out */
    start();
    ccw(0, 0x2304, 0, 0, 2, words);
    ccw(1, 0x02c9, 64, BUF, 0, NULL);
    stub.budget = 10;
    go(0, CCW);
    CHECK(apbh_read(&dma, APBH_CTRL2) == 1 && apbh_read(&dma, APBH_CTRL1) == 1);
    CHECK(state_of(0) == 0x1e);

    /* the peripheral reporting a failed command after the transfer */
    start();
    ccw(0, 0x23c8, 0, 0, 2, words);
    stub.state = APBH_DEVICE_TERMINATED;
    go(0, CCW);
    CHECK(apbh_read(&dma, APBH_CTRL2) == 1 && state_of(0) == 0x1d);
    CHECK(dma.count[APBH_COUNT_TERMINATED] == 1);
}

static void test_bus_errors(void)
{
    static const uint32_t words[2] = { 0x01800040, 0 };

    /* a command structure outside memory */
    start();
    go(0, 0x00001000);
    CHECK(apbh_read(&dma, APBH_CTRL2) == 0x00010001); /* error, cause: bus */
    CHECK(state_of(0) == 0x1d && dma.count[APBH_COUNT_BUS_ERROR] == 1);
    /* clearing the interrupt takes its cause with it, as stock and mainline each do */
    apbh_write(&dma, APBH_CTRL2 + CLR, apbh_read(&dma, APBH_CTRL2));
    CHECK(apbh_read(&dma, APBH_CTRL2) == 0);

    /* a buffer outside memory */
    start();
    ccw(0, 0x2304, 0, 0, 2, words);
    ccw(1, 0x03c9, 64, 0x00001000, 0, NULL);
    go(0, CCW);
    CHECK(apbh_read(&dma, APBH_CTRL2) == 0x00010001);
    apbh_write(&dma, APBH_CTRL2 + CLR, 1);
    CHECK(apbh_read(&dma, APBH_CTRL2) == 0);

    /* a buffer that runs off the end of memory, out of the peripheral */
    start();
    ccw(0, 0x2304, 0, 0, 2, words);
    ccw(1, 0x03ca, 64, RAM_BASE + RAM_SIZE - 10, 0, NULL);
    go(0, CCW);
    CHECK(apbh_read(&dma, APBH_CTRL2) == 0x00010001 && stub.in_count == 0);
}

static void test_a_chain_that_never_ends_is_stopped(void)
{
    static const uint32_t words[1] = { 0 };
    uint32_t only;

    start();
    only = ccw(0, 0x1004, 0, 0, 1, words);
    put32(only, only);
    go(0, only);
    CHECK(stub.kicks == APBH_CHAIN_MAX);
    CHECK(dma.count[APBH_COUNT_CHAIN_TOO_LONG] == 1 && state_of(0) == 0x1d);
    CHECK(apbh_irq(&dma));

    /* the longest chain a client can build is within the bound */
    start();
    for (int i = 0; i < 215; i++) {
        ccw(i, i == 214 ? 0x1048 : 0x1004, 0, 0, 1, words);
    }
    go(0, CCW);
    CHECK(stub.kicks == 215 && counted_all() == 0 && apbh_read(&dma, APBH_CTRL1) == 1);
}

/* The sense command, as the boot ROM's NAND chains use it: a branch on the peripheral's
 * sense line, to the next structure when it is false and to the one the buffer address
 * points at when it is true, whatever the structure's CHAIN bit says. */
static void test_sense_branches(void)
{
    static const uint32_t words[1] = { 0 };
    const uint32_t error_chain = CCW + 5 * CCW_SIZE;

    start();
    ccw(0, 0x1003, 0, error_chain, 1, words);
    ccw(1, 0x1048, 0, 0, 1, words);
    ccw(5, 0x1048, 0, 0, 1, words);
    go(0, CCW);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_CURCMDAR)) == CCW + CCW_SIZE);
    CHECK(stub.kicks == 2 && counted_all() == 0 && apbh_read(&dma, APBH_CTRL1) == 1);

    start();
    stub.sense = true;
    ccw(0, 0x1007, 0, error_chain, 1, words);
    ccw(1, 0x1048, 0, 0, 1, words);
    ccw(5, 0x1048, 0, 0, 1, words);
    go(0, CCW);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_CURCMDAR)) == error_chain);
    CHECK(stub.kicks == 2 && dma.count[APBH_COUNT_SENSE] == 1 && counted_all() == 1);
    CHECK(apbh_read(&dma, APBH_CTRL1) == 1 && apbh_read(&dma, APBH_CTRL2) == 0);
}

static void test_refusals(void)
{
    static const uint32_t words[1] = { 0 };

    /* a channel with nothing behind it */
    start();
    ccw(0, 0x1048, 0, 0, 1, words);
    go(1, CCW);
    CHECK(dma.count[APBH_COUNT_NO_DEVICE] == 1);
    CHECK(apbh_read(&dma, APBH_CTRL2) == 2 && stub.kicks == 0);
    CHECK((apbh_read(&dma, CH(1, APBH_CH_DEBUG1)) & 0x1f) == 0x1d);

    /* a frozen channel holds; thawed, it runs */
    start();
    ccw(0, 0x1048, 0, 0, 1, words);
    apbh_write(&dma, APBH_CHANNEL_CTRL + SET, 1);
    go(0, CCW);
    CHECK(stub.kicks == 0 && apbh_read(&dma, APBH_CHANNEL_CTRL) == 1);
    apbh_write(&dma, APBH_CHANNEL_CTRL + CLR, 1);
    CHECK(stub.kicks == 1);

    /* offsets with no register; registers that cannot be written */
    start();
    CHECK(apbh_read(&dma, 0x070) == 0 && apbh_read(&dma, 0x004) == 0);
    CHECK(apbh_read(&dma, CH(0, 0x08)) == 0 && apbh_read(&dma, 0x900) == 0);
    apbh_write(&dma, 0x070, 1);
    CHECK(dma.count[APBH_COUNT_NO_REGISTER] == 5);
    apbh_write(&dma, APBH_VERSION, 0);
    apbh_write(&dma, CH(0, APBH_CH_CURCMDAR), 0x1234);
    apbh_write(&dma, CH(0, APBH_CH_DEBUG1), 0);
    CHECK(dma.count[APBH_COUNT_READ_ONLY] == 3);
    CHECK(apbh_read(&dma, CH(0, APBH_CH_CURCMDAR)) == 0);
    CHECK(apbh_read(&dma, APBH_VERSION) == 0x03010000);
}

static void test_a_full_length_transfer(void)
{
    /* a count of zero is 64 KiB */
    start();
    ccw(0, 0x00c9, 0, BUF, 0, NULL);
    go(0, CCW);
    CHECK(at(BUF)[0] == 0 && at(BUF)[0xffff] == 0xff && at(BUF + 0x10000)[0] == 0);
    CHECK(apbh_read(&dma, APBH_CTRL1) == 1 && counted_all() == 0);
}

static void test_stock_acknowledge(void)
{
    /* the stock kernel clears every completion bit it read, and writes back the whole
     * of the error register */
    static const uint32_t words[1] = { 0 };

    start();
    apbh_write(&dma, APBH_CTRL1 + SET, 0x00010000);
    ccw(0, 0x1048, 0, 0, 1, words);
    go(0, CCW);
    CHECK(apbh_irq(&dma));
    apbh_write(&dma, APBH_CTRL1 + CLR, apbh_read(&dma, APBH_CTRL1) & 0xffff);
    apbh_write(&dma, APBH_CTRL2 + CLR, apbh_read(&dma, APBH_CTRL2));
    CHECK(!apbh_irq(&dma) && apbh_read(&dma, APBH_CTRL1) == 0x00010000);
}

int main(void)
{
    RUN(test_reset_values_and_reset_sequence);
    RUN(test_command_chain);
    RUN(test_data_in_chain);
    RUN(test_one_byte_reads_continue_the_stream);
    RUN(test_mainline_whole_operation_waits_for_ready);
    RUN(test_wait_for_end_of_command);
    RUN(test_boot_loader_start_and_channel_reset);
    RUN(test_next_chain_without_a_reset);
    RUN(test_semaphore_counts_structures);
    RUN(test_peripheral_ends_a_transfer_early);
    RUN(test_bus_errors);
    RUN(test_a_chain_that_never_ends_is_stopped);
    RUN(test_sense_branches);
    RUN(test_refusals);
    RUN(test_a_full_length_transfer);
    RUN(test_stock_acknowledge);
    return check_report("apbh");
}
