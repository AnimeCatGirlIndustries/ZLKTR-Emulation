/*
 * Host tests of the pad controller's registers (machine/iomuxc.c): the table's shape, the
 * reset values from the reference manual, storage, the counts, and what a reset restores.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "iomuxc.h"
#include "check.h"

static uint32_t rd(Iomuxc *m, uint32_t offset)
{
    uint32_t value = 0xdeadbeef;

    CHECK(iomuxc_read(m, offset, &value));
    return value;
}

/* 590 registers in the manual's order: offsets rising, in the window, the kinds counted */
static void table(void)
{
    int gpr = 0, mux = 0, pad = 0, select = 0;

    for (int i = 0; i < IOMUXC_REGISTERS; i++) {
        const IomuxcRegister *r = &iomuxc_registers[i];

        CHECK(r->offset % 4 == 0 && r->offset < IOMUXC_WINDOW);
        if (i) {
            CHECK(r->offset > iomuxc_registers[i - 1].offset);
        }
        gpr += !strncmp(r->name, "GPR", 3);
        mux += !strncmp(r->name, "SW_MUX_CTL_PAD_", 15);
        pad += !strncmp(r->name, "SW_PAD_CTL_", 11);
        select += strstr(r->name, "_SELECT_INPUT") != NULL;
    }
    CHECK(gpr == 14 && mux == 197 && pad == 276 && select == 103);
    CHECK(iomuxc_registers[0].offset == 0x000 && iomuxc_registers[IOMUXC_REGISTERS - 1].offset == 0x94c);
}

/* reset values as the manual's table has them */
static void reset_values(void)
{
    Iomuxc m;

    iomuxc_init(&m);
    CHECK(rd(&m, 0x000) == 0x00000000);   /* GPR0 */
    CHECK(rd(&m, 0x004) == 0x48400005);   /* GPR1 */
    CHECK(rd(&m, 0x018) == 0x22222222);   /* GPR6 */
    CHECK(rd(&m, 0x034) == 0x059124c4);   /* GPR13 */
    CHECK(rd(&m, 0x04c) == 0x00000005);   /* SW_MUX_CTL_PAD_SD2_DATA1: ALT5, its GPIO */
    CHECK(rd(&m, 0x280) == 0x00000005);   /* SW_MUX_CTL_PAD_CSI0_DATA10 */
    CHECK(rd(&m, 0x650) == 0x0001b0b0);   /* SW_PAD_CTL_PAD_CSI0_DATA10 */
    CHECK(rd(&m, 0x510) == 0x00008030);   /* SW_PAD_CTL_PAD_DRAM_DQM5 */
    CHECK(rd(&m, 0x920) == 0x00000000);   /* UART1_UART_RX_DATA_SELECT_INPUT */
    CHECK(m.count[IOMUXC_COUNT_NO_REGISTER] == 0);
}

/* storage as written, a write count per register and overall; no register: 0 and counted */
static void storage(void)
{
    Iomuxc m;
    uint32_t value = 1;

    iomuxc_init(&m);
    CHECK(iomuxc_write(&m, 0x280, 0x00000003));
    CHECK(iomuxc_write(&m, 0x650, 0x0001b0b1));
    CHECK(iomuxc_write(&m, 0x650, 0x000100b1));
    CHECK(rd(&m, 0x280) == 0x00000003 && rd(&m, 0x650) == 0x000100b1);
    CHECK(m.writes[iomuxc_find(&m, 0x650)] == 2 && m.writes[iomuxc_find(&m, 0x280)] == 1);
    CHECK(m.count[IOMUXC_COUNT_WRITES] == 3);
    /* the gap after GPR13, past the last select input, the window's end */
    CHECK(!iomuxc_read(&m, 0x038, &value) && value == 0);
    CHECK(!iomuxc_write(&m, 0x950, 5));
    CHECK(!iomuxc_read(&m, 0x3ffc, &value) && value == 0);
    CHECK(iomuxc_find(&m, 0x282) < 0 && iomuxc_find(&m, 0x4000) < 0);
    CHECK(m.count[IOMUXC_COUNT_NO_REGISTER] == 3 && m.count[IOMUXC_COUNT_WRITES] == 3);
}

/* a reset with the supply kept: every register stays as written; the counts kept */
static void warm_reset(void)
{
    Iomuxc m;

    iomuxc_init(&m);
    CHECK(iomuxc_write(&m, 0x268, 4));            /* SW_MUX_CTL_PAD_CSI0_DATA04: AUD3_TXC's function */
    CHECK(iomuxc_write(&m, 0x638, 0x0001b080));
    iomuxc_reset(&m, false);
    CHECK(rd(&m, 0x268) == 4 && rd(&m, 0x638) == 0x0001b080);
    CHECK(m.count[IOMUXC_COUNT_WRITES] == 2);
}

/* a power-on reset: every register its reset value again; the counts kept */
static void power_on_reset(void)
{
    Iomuxc m;

    iomuxc_init(&m);
    CHECK(iomuxc_write(&m, 0x004, 0));
    CHECK(iomuxc_write(&m, 0x2d4, 0));
    iomuxc_reset(&m, true);
    CHECK(rd(&m, 0x004) == 0x48400005 && rd(&m, 0x2d4) == 0x00000005);
    CHECK(m.count[IOMUXC_COUNT_WRITES] == 2 && m.writes[iomuxc_find(&m, 0x2d4)] == 1);
}

int main(void)
{
    RUN(table);
    RUN(reset_values);
    RUN(storage);
    RUN(warm_reset);
    RUN(power_on_reset);
    return check_report("iomuxc");
}
