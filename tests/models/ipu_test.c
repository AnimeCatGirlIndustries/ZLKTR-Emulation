/*
 * Host tests of the image processing unit's registers (machine/ipu.c): what a loader leaves
 * is what a kernel reads; the two resets the kernel polls; the interrupt status and the two
 * lines; the frame's end on the display's channel; what is no register.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ipu.h"
#include "check.h"

static uint32_t words[IPU_WORDS];
static Ipu u;

static void power_on(void)
{
    ipu_init(&u, words);
}

static void after_power_on_no_display_runs(void)
{
    power_on();
    CHECK(ipu_read(&u, IPU_CONF) == 0 && ipu_read(&u, IPU_IDMAC_CHA_EN) == 0);
    CHECK(ipu_read(&u, IPU_DISP_GEN) == 0 && ipu_read(&u, IPU_MEM_RST) == 0);
    CHECK(!ipu_scanning(&u) && !ipu_sync_line(&u) && !ipu_error_line(&u));
}

/* What the kernel's probe reads to tell a display a loader left running. */
static void a_loaders_display_is_read_back(void)
{
    power_on();
    /* an interface without a channel, or a channel without an interface, is no display */
    ipu_write(&u, IPU_CONF, IPU_CONF_DI0_EN | 0x21);
    CHECK(!ipu_scanning(&u));
    ipu_write(&u, IPU_CONF, 0);
    ipu_write(&u, IPU_IDMAC_CHA_EN, 1u << 23);
    CHECK(!ipu_scanning(&u));
    /* another channel than the display's three is no display either */
    ipu_write(&u, IPU_CONF, IPU_CONF_DI0_EN | 0x21);
    ipu_write(&u, IPU_IDMAC_CHA_EN, 1u << 5);
    CHECK(!ipu_scanning(&u));
    ipu_write(&u, IPU_IDMAC_CHA_EN, 1u << 23);
    CHECK(ipu_scanning(&u));
    CHECK(ipu_read(&u, IPU_CONF) == (IPU_CONF_DI0_EN | 0x21) && ipu_read(&u, IPU_IDMAC_CHA_EN) == (1u << 23));
    /* the second interface, and the two other display channels */
    ipu_write(&u, IPU_CONF, IPU_CONF_DI1_EN);
    ipu_write(&u, IPU_IDMAC_CHA_EN, 1u << 28);
    CHECK(ipu_scanning(&u));
    /* every block holds what was written: the interfaces, the display controller, the
     * channel's parameters */
    ipu_write(&u, IPU_DI0 + 0x04, 0x00100000);
    ipu_write(&u, IPU_DC + 0xe8, 0x00000084);
    ipu_write(&u, IPU_DMFC + 0x08, 0x00000090);
    ipu_write(&u, IPU_CPMEM + 23 * 0x40 + 0x14, 0x4f800000 >> 3);
    ipu_write(&u, IPU_DC_TEMPLATE + 0x20, 0x12345678);
    CHECK(ipu_read(&u, IPU_DI0 + 0x04) == 0x00100000 && ipu_read(&u, IPU_DC + 0xe8) == 0x84);
    CHECK(ipu_read(&u, IPU_DMFC + 0x08) == 0x90 && ipu_read(&u, IPU_CPMEM + 23 * 0x40 + 0x14) == 0x4f800000 >> 3);
    CHECK(ipu_read(&u, IPU_DC_TEMPLATE + 0x20) == 0x12345678);
    /* a neighbour is another register */
    CHECK(ipu_read(&u, IPU_DI0 + 0x08) == 0 && ipu_read(&u, IPU_DI1 + 0x04) == 0);
}

/* The kernel's two resets, each polled with a one second limit. */
static void the_resets_are_over_when_asked(void)
{
    power_on();
    ipu_write(&u, IPU_CONF, IPU_CONF_DI0_EN);
    ipu_write(&u, IPU_IDMAC_CHA_EN, 1u << 23);
    ipu_write(&u, IPU_INT_CTRL, 0xffffffff);
    /* the memory reset: 0x807fffff written, bit 31 read clear at once; the registers stay */
    ipu_write(&u, IPU_MEM_RST, 0x807fffff);
    CHECK(ipu_read(&u, IPU_MEM_RST) == 0x007fffff && u.count[IPU_COUNT_MEM_RESETS] == 1);
    CHECK(ipu_scanning(&u));
    /* without the start bit it is a plain register */
    ipu_write(&u, IPU_MEM_RST, 0x00000003);
    CHECK(ipu_read(&u, IPU_MEM_RST) == 3 && u.count[IPU_COUNT_MEM_RESETS] == 1);
    /* the unit's reset: everything as at power on */
    ipu_reset(&u);
    CHECK(!ipu_scanning(&u) && ipu_read(&u, IPU_INT_CTRL) == 0 && ipu_read(&u, IPU_MEM_RST) == 0);
    CHECK(u.count[IPU_COUNT_RESETS] == 1);
}

/* The kernel's interrupt set-up at every probe: every control register written zero, every
 * status register written to clear it. */
static void status_bits_are_cleared_by_writing_one(void)
{
    power_on();
    words[IPU_INT_STAT / 4] = 0x00800081;
    words[IPU_INT_STAT / 4 + 14] = 0x5;
    ipu_write(&u, IPU_INT_STAT, 0x00000001);
    CHECK(ipu_read(&u, IPU_INT_STAT) == 0x00800080);
    ipu_write(&u, IPU_INT_STAT, 0);
    CHECK(ipu_read(&u, IPU_INT_STAT) == 0x00800080);
    for (int n = 0; n < IPU_INT_REGISTERS; n++) {
        ipu_write(&u, IPU_INT_CTRL + 4 * n, 0);
        ipu_write(&u, IPU_INT_STAT + 4 * n, 0xffffffff);
    }
    CHECK(ipu_read(&u, IPU_INT_STAT) == 0 && ipu_read(&u, IPU_INT_STAT + 4 * 14) == 0);
    /* the register before the first status register is a plain one */
    ipu_write(&u, IPU_INT_STAT - 4, 0x7);
    ipu_write(&u, IPU_INT_STAT - 4, 0x1);
    CHECK(ipu_read(&u, IPU_INT_STAT - 4) == 0x1);
}

/* The end of a frame on channel 23 is the kernel's vblank: once a frame while the display
 * runs, on the unit's line only while the kernel has asked for it. */
static void a_frames_end_is_the_displays_interrupt(void)
{
    power_on();
    /* nothing scanning out: a frame ends nowhere */
    ipu_frame(&u);
    CHECK(ipu_read(&u, IPU_INT_STAT) == 0 && u.count[IPU_COUNT_FRAMES] == 0);
    /* a loader's display, no interrupt asked for: the status is set, the line stays */
    ipu_write(&u, IPU_CONF, IPU_CONF_DI0_EN);
    ipu_write(&u, IPU_IDMAC_CHA_EN, 1u << 23);
    ipu_frame(&u);
    CHECK(ipu_read(&u, IPU_INT_STAT) == (1u << 23) && !ipu_sync_line(&u) && u.count[IPU_COUNT_FRAMES] == 1);
    /* the kernel asks for it: the line is up until the status is cleared, and again a frame on */
    ipu_write(&u, IPU_INT_CTRL, 1u << 23);
    CHECK(ipu_sync_line(&u) && !ipu_error_line(&u));
    ipu_write(&u, IPU_INT_STAT, 1u << 23);
    CHECK(!ipu_sync_line(&u));
    ipu_frame(&u);
    CHECK(ipu_sync_line(&u));
    /* frames that ended unseen are counted, and leave one status bit and one buffer taken */
    ipu_write(&u, IPU_INT_STAT, 1u << 23);
    ipu_write(&u, IPU_CHA_DB_MODE_SEL, 1u << 23);
    ipu_write(&u, IPU_CHA_BUF1_RDY, 1u << 23);
    ipu_frames(&u, 100);
    CHECK(u.count[IPU_COUNT_FRAMES] == 102 && u.count[IPU_COUNT_FLIPS] == 1 && ipu_sync_line(&u));
    CHECK(ipu_read(&u, IPU_CHA_CUR_BUF) == (1u << 23));
    ipu_frames(&u, 0);
    CHECK(u.count[IPU_COUNT_FRAMES] == 102);
    u.count[IPU_COUNT_FRAMES] = 2;
    /* the channel off (the display's other channels are not its frame): no more frames */
    ipu_write(&u, IPU_INT_STAT, 1u << 23);
    ipu_write(&u, IPU_IDMAC_CHA_EN, 1u << 28);
    ipu_frame(&u);
    CHECK(!ipu_sync_line(&u) && u.count[IPU_COUNT_FRAMES] == 2);
    /* the two lines: registers 5 to 10 are the errors, the others the synchronous ones */
    words[IPU_INT_STAT / 4 + 4] = 1;
    words[IPU_INT_CTRL / 4 + 4] = 1;
    CHECK(ipu_error_line(&u) && !ipu_sync_line(&u));
    words[IPU_INT_STAT / 4 + 4] = 0;
    words[IPU_INT_STAT / 4 + 10] = 2;
    words[IPU_INT_CTRL / 4 + 10] = 2;
    CHECK(ipu_sync_line(&u) && !ipu_error_line(&u));
    words[IPU_INT_STAT / 4 + 10] = 0;
    words[IPU_INT_STAT / 4 + 9] = 4;
    words[IPU_INT_CTRL / 4 + 9] = 4;
    CHECK(ipu_error_line(&u) && !ipu_sync_line(&u));
}

/* A page flip as the kernel makes it: read which buffer is scanned out, write the frame's
 * address for the other, mark that one ready; the unit takes it at the frame's end. */
static void a_ready_buffer_is_taken_at_the_frames_end(void)
{
    uint32_t bg = 1u << 23;

    power_on();
    ipu_write(&u, IPU_CONF, IPU_CONF_DI0_EN);
    ipu_write(&u, IPU_IDMAC_CHA_EN, bg);
    ipu_write(&u, IPU_CHA_DB_MODE_SEL, bg);
    /* nothing ready: frames end and the buffer stays */
    ipu_frame(&u);
    CHECK(ipu_read(&u, IPU_CHA_CUR_BUF) == 0 && u.count[IPU_COUNT_FLIPS] == 0);
    for (int flip = 0; flip < 6; flip++) {
        uint32_t current = ipu_read(&u, IPU_CHA_CUR_BUF) & bg;
        uint32_t ready = current ? IPU_CHA_BUF0_RDY : IPU_CHA_BUF1_RDY;

        CHECK((current != 0) == (flip % 2 == 1));
        ipu_write(&u, ready, bg);
        /* until the frame's end the buffer waits, ready */
        CHECK(ipu_read(&u, ready) == bg && (ipu_read(&u, IPU_CHA_CUR_BUF) & bg) == current);
        ipu_frame(&u);
        CHECK(ipu_read(&u, ready) == 0 && (ipu_read(&u, IPU_CHA_CUR_BUF) & bg) != current);
        /* the next frame's end with nothing ready changes nothing */
        ipu_frame(&u);
        CHECK((ipu_read(&u, IPU_CHA_CUR_BUF) & bg) != current);
    }
    CHECK(u.count[IPU_COUNT_FLIPS] == 6);
    /* the buffer being scanned out marked ready is not a flip */
    ipu_write(&u, IPU_CHA_BUF0_RDY, bg);
    ipu_frame(&u);
    CHECK(ipu_read(&u, IPU_CHA_CUR_BUF) == 0 && ipu_read(&u, IPU_CHA_BUF0_RDY) == bg && u.count[IPU_COUNT_FLIPS] == 6);
    /* the kernel's channel disable: ones clear the ready bits while IPU_GPR says so, and a
     * one to the current-buffer register puts the channel on buffer 0 */
    ipu_write(&u, IPU_CHA_BUF1_RDY, bg);
    ipu_frame(&u);
    CHECK(ipu_read(&u, IPU_CHA_CUR_BUF) == bg);
    ipu_write(&u, IPU_CHA_BUF1_RDY, bg | 1);
    ipu_write(&u, IPU_GPR, 0xf0300000);
    ipu_write(&u, IPU_CHA_BUF0_RDY, bg);
    ipu_write(&u, IPU_CHA_BUF1_RDY, bg);
    ipu_write(&u, IPU_GPR, 0);
    CHECK(ipu_read(&u, IPU_CHA_BUF0_RDY) == 0 && ipu_read(&u, IPU_CHA_BUF1_RDY) == 1);
    ipu_write(&u, IPU_CHA_CUR_BUF, bg);
    CHECK(ipu_read(&u, IPU_CHA_CUR_BUF) == 0);
    /* a channel that is off takes nothing */
    ipu_write(&u, IPU_IDMAC_CHA_EN, 1u << 28);
    ipu_write(&u, IPU_CHA_BUF1_RDY, bg);
    ipu_frame(&u);
    CHECK(ipu_read(&u, IPU_CHA_CUR_BUF) == 0 && (ipu_read(&u, IPU_CHA_BUF1_RDY) & bg));
    /* one buffer only: buffer 0 is taken each time it is marked ready */
    power_on();
    ipu_write(&u, IPU_CONF, IPU_CONF_DI0_EN);
    ipu_write(&u, IPU_IDMAC_CHA_EN, bg);
    ipu_write(&u, IPU_CHA_BUF0_RDY, bg);
    ipu_frame(&u);
    CHECK(ipu_read(&u, IPU_CHA_BUF0_RDY) == 0 && ipu_read(&u, IPU_CHA_CUR_BUF) == 0 && u.count[IPU_COUNT_FLIPS] == 1);
    /* nothing in flight: the channels' busy word reads zero */
    CHECK(ipu_read(&u, IPU_IDMAC + 0x100) == 0);
}

static void what_is_no_register_reads_zero_and_is_counted(void)
{
    power_on();
    /* below the control block, between blocks, and past the window */
    ipu_write(&u, 0x000000, 0x1);
    ipu_write(&u, IPU_CM - 4, 0x1);
    ipu_write(&u, 0x210000, 0x1);
    ipu_write(&u, 0x270000, 0x1);
    ipu_write(&u, IPU_CPMEM + 0x10000, 0x1);
    ipu_write(&u, IPU_REGION, 0x1);
    CHECK(u.count[IPU_COUNT_NO_REGISTER] == 6 && u.count[IPU_COUNT_WRITES] == 0);
    CHECK(ipu_read(&u, 0x210000) == 0 && ipu_read(&u, IPU_CM - 4) == 0 && ipu_read(&u, IPU_REGION + 8) == 0);
    CHECK(u.count[IPU_COUNT_NO_REGISTER] == 9 && u.count[IPU_COUNT_READS] == 0);
    /* a block's last word is a register */
    ipu_write(&u, IPU_DC_TEMPLATE + 0x20000 - 4, 0xabcd);
    CHECK(ipu_read(&u, IPU_DC_TEMPLATE + 0x20000 - 4) == 0xabcd && ipu_read(&u, IPU_REGION - 4) == 0);
    /* an address not on a word reaches the word it is in */
    ipu_write(&u, IPU_CONF, 0x40);
    CHECK(ipu_read(&u, IPU_CONF + 2) == 0x40);
}

int main(void)
{
    RUN(after_power_on_no_display_runs);
    RUN(a_loaders_display_is_read_back);
    RUN(the_resets_are_over_when_asked);
    RUN(status_bits_are_cleared_by_writing_one);
    RUN(a_frames_end_is_the_displays_interrupt);
    RUN(a_ready_buffer_is_taken_at_the_frames_end);
    RUN(what_is_no_register_reads_zero_and_is_counted);
    return check_report("ipu");
}
