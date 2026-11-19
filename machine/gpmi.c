/*
 * The i.MX6's NAND controller (GPMI): see gpmi.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "gpmi.h"

const char *const gpmi_count_name[GPMI_COUNT_KINDS] = {
    [GPMI_COUNT_NO_REGISTER] = "no-register",
    [GPMI_COUNT_READ_ONLY] = "read-only",
    [GPMI_COUNT_CPU_DRIVEN] = "cpu-driven",
    [GPMI_COUNT_RUN_WHILE_HELD] = "run-while-held",
    [GPMI_COUNT_ECC_FAILED] = "ecc-failed",
    [GPMI_COUNT_ECC_SETUP] = "ecc-setup",
    [GPMI_COUNT_READ_AND_COMPARE] = "read-and-compare",
    [GPMI_COUNT_WORD_LENGTH] = "word-length",
    [GPMI_COUNT_READ_OF_LATCH] = "read-of-latch",
    [GPMI_COUNT_COMMAND_ABANDONED] = "command-abandoned",
    [GPMI_COUNT_DATA_WITHOUT_COMMAND] = "data-without-command",
    [GPMI_COUNT_PIO_BEYOND] = "pio-beyond",
    [GPMI_COUNT_EMPTY_CHIP_SELECT] = "empty-chip-select",
    [GPMI_COUNT_WAIT_WITHOUT_END] = "wait-without-end",
};

/* How software may reach a register. */
typedef enum {
    /* plain storage */
    REG_STORED,
    /* storage with set, clear and toggle aliases at +4, +8, +12 */
    REG_STORED_SCT,
    /* a fixed or computed value; writes are dropped and counted */
    REG_READ_ONLY,
} RegKind;

/* The register file, from the manual's map: one row per register, 0x10 apart. */
static const struct {
    RegKind kind;
    uint32_t reset;
} reg_table[GPMI_REGISTERS] = {
    [GPMI_CTRL0 >> 4] = { REG_STORED_SCT, 0xc0000000 },
    [GPMI_COMPARE >> 4] = { REG_STORED, 0 },
    [GPMI_ECCCTRL >> 4] = { REG_STORED_SCT, 0 },
    [GPMI_ECCCOUNT >> 4] = { REG_STORED, 0 },
    [GPMI_PAYLOAD >> 4] = { REG_STORED, 0 },
    [GPMI_AUXILIARY >> 4] = { REG_STORED, 0 },
    [GPMI_CTRL1 >> 4] = { REG_STORED_SCT, 0x00040004 },
    [GPMI_TIMING0 >> 4] = { REG_STORED, 0x00010203 },
    [GPMI_TIMING1 >> 4] = { REG_STORED, 0 },
    [GPMI_TIMING2 >> 4] = { REG_STORED, 0x03023336 },
    [GPMI_DATA >> 4] = { REG_READ_ONLY, 0 },
    [GPMI_STAT >> 4] = { REG_READ_ONLY, 0x00000005 },
    [GPMI_DEBUG >> 4] = { REG_READ_ONLY, 0 },
    [GPMI_VERSION >> 4] = { REG_READ_ONLY, 0x05010000 },
    [GPMI_DEBUG2 >> 4] = { REG_STORED, 0x0000f100 },
    [GPMI_DEBUG3 >> 4] = { REG_READ_ONLY, 0 },
    [GPMI_READ_DDR_DLL_CTRL >> 4] = { REG_STORED, 0x00000038 },
    [GPMI_WRITE_DDR_DLL_CTRL >> 4] = { REG_STORED, 0x00000038 },
    [GPMI_READ_DDR_DLL_STS >> 4] = { REG_READ_ONLY, 0 },
    [GPMI_WRITE_DDR_DLL_STS >> 4] = { REG_READ_ONLY, 0 },
};

static void count(Gpmi *g, GpmiCount what)
{
    g->count[what]++;
}

static uint32_t *reg(Gpmi *g, uint32_t offset)
{
    return &g->reg[offset >> 4];
}

static uint32_t reg_value(const Gpmi *g, uint32_t offset)
{
    return g->reg[offset >> 4];
}

static uint64_t now(const Gpmi *g)
{
    return g->host->now(g->host_opaque);
}

/* The write-protect pin follows CTRL1: the reset value holds it asserted. */
static void drive_write_protect(Gpmi *g)
{
    bool protect = !(reg_value(g, GPMI_CTRL1) & GPMI_CTRL1_DEV_RESET);

    for (int i = 0; i < GPMI_CHIP_SELECTS; i++) {
        if (g->chip[i]) {
            g->chip[i]->write_protected = protect;
        }
    }
}

void gpmi_reset(Gpmi *g)
{
    for (int i = 0; i < GPMI_REGISTERS; i++) {
        g->reg[i] = reg_table[i].reset;
    }
    g->phase = GPMI_IDLE;
    g->cs = 0;
    g->remaining = 0;
    g->first = false;
    g->failed = false;
    g->invalid_buffer_mask = false;
    g->power_reported = false;
    drive_write_protect(g);
}

void gpmi_init(Gpmi *g, const GpmiHost *host, void *host_opaque)
{
    memset(g, 0, sizeof(*g));
    g->host = host;
    g->host_opaque = host_opaque;
    gpmi_reset(g);
}

void gpmi_attach_bch(Gpmi *g, Bch *bch)
{
    g->bch = bch;
}

void gpmi_attach(Gpmi *g, unsigned chip_select, Nand *chip)
{
    g->chip[chip_select] = chip;
    drive_write_protect(g);
}

bool gpmi_irq(const Gpmi *g)
{
    uint32_t ctrl1 = reg_value(g, GPMI_CTRL1);

    return ((ctrl1 & GPMI_CTRL1_TIMEOUT_IRQ) && (ctrl1 & GPMI_CTRL1_TIMEOUT_IRQ_EN)) ||
           ((ctrl1 & GPMI_CTRL1_DEV_IRQ) && (reg_value(g, GPMI_CTRL0) & GPMI_CTRL0_DEV_IRQ_EN));
}

/* The chip whose ready line a chip select sees: with the lines ganged, always the first. */
static const Nand *ready_source(const Gpmi *g, unsigned cs)
{
    if (reg_value(g, GPMI_CTRL1) & GPMI_CTRL1_GANGED_RDYBUSY) {
        cs = 0;
    }
    return cs < GPMI_CHIP_SELECTS ? g->chip[cs] : NULL;
}

/* The ready line of a chip select: an empty one is pulled up, so it reads ready. */
static bool chip_ready(const Gpmi *g, unsigned cs)
{
    const Nand *chip = ready_source(g, cs);

    return !chip || nand_ready(chip, now(g));
}

static Nand *selected(Gpmi *g)
{
    return g->cs < GPMI_CHIP_SELECTS ? g->chip[g->cs] : NULL;
}

static void end_command(Gpmi *g)
{
    g->phase = GPMI_IDLE;
    g->remaining = 0;
    *reg(g, GPMI_CTRL0) &= ~GPMI_CTRL0_RUN;
}

static void refuse(Gpmi *g, GpmiCount why)
{
    count(g, why);
    g->failed = true;
    end_command(g);
}

/*
 * A transfer with error correction: the whole of it happens here, between the chip and the
 * BCH block, which reads and writes memory itself. The DMA engine moves no data for it.
 */
static void ecc_transfer(Gpmi *g, unsigned mode, uint32_t length)
{
    uint32_t eccctrl = reg_value(g, GPMI_ECCCTRL);
    unsigned command = (eccctrl & GPMI_ECCCTRL_CMD_MASK) >> GPMI_ECCCTRL_CMD_SHIFT;
    uint32_t handle = eccctrl >> GPMI_ECCCTRL_HANDLE_SHIFT;
    uint32_t payload = reg_value(g, GPMI_PAYLOAD);
    uint32_t auxiliary = reg_value(g, GPMI_AUXILIARY);
    Nand *chip = selected(g);
    uint64_t t = now(g);
    bool ok;

    g->invalid_buffer_mask = (eccctrl & GPMI_ECCCTRL_BUFFER_MASK) != GPMI_ECCCTRL_BUFFER_PAGE;
    if (g->invalid_buffer_mask ||
        command != (mode == GPMI_MODE_READ ? GPMI_ECCCTRL_CMD_DECODE : GPMI_ECCCTRL_CMD_ENCODE)) {
        refuse(g, GPMI_COUNT_ECC_SETUP);
        return;
    }
    if (!g->bch) {
        refuse(g, GPMI_COUNT_ECC_FAILED);
        return;
    }
    if (mode == GPMI_MODE_READ) {
        /* every byte asked for comes off the chip; the block takes what its layout covers */
        for (uint32_t i = 0; i < length; i++) {
            uint8_t byte = chip ? nand_data_out(chip, t) : 0xff;

            if (i < sizeof(g->page)) {
                g->page[i] = byte;
            }
        }
        ok = bch_decode(g->bch, g->cs, handle, g->page, length < sizeof(g->page) ? length : sizeof(g->page),
                        payload, auxiliary);
    } else {
        uint32_t bytes = 0;

        /* the page is as long as the layout makes it, whatever count the command gave */
        ok = bch_encode(g->bch, g->cs, handle, g->page, &bytes, payload, auxiliary);
        for (uint32_t i = 0; ok && chip && i < bytes; i++) {
            nand_data_in(chip, g->page[i], t);
        }
    }
    if (!ok) {
        refuse(g, GPMI_COUNT_ECC_FAILED);
    }
    g->host->lines(g->host_opaque);
}

/* ---- the peripheral end of the DMA channel ---- */

static void pio(void *opaque, unsigned word, uint32_t value)
{
    Gpmi *g = opaque;

    if (word >= GPMI_PIO_WORDS) {
        count(g, GPMI_COUNT_PIO_BEYOND);
        return;
    }
    /* the engine writes whole registers, in register order from CTRL0; the reset and
     * clock-gate bits are not its to change */
    if (word == 0) {
        uint32_t held = GPMI_CTRL0_SFTRST | GPMI_CTRL0_CLKGATE;

        value = (value & ~held) | (g->reg[0] & held);
    }
    g->reg[word] = value;
}

/* The PIO words are loaded: start the command CTRL0 describes. */
static void kick(void *opaque)
{
    Gpmi *g = opaque;
    uint32_t ctrl0 = reg_value(g, GPMI_CTRL0);
    uint32_t length = ctrl0 & GPMI_CTRL0_COUNT_MASK;

    if (g->phase == GPMI_WRITING || g->phase == GPMI_READING) {
        count(g, GPMI_COUNT_COMMAND_ABANDONED);
    }
    g->failed = false;
    g->phase = GPMI_IDLE;
    g->remaining = 0;
    g->cs = (reg_value(g, GPMI_CTRL1) & GPMI_CTRL1_DECOUPLE_CS)
                ? (ctrl0 & GPMI_CTRL0_CS_MASK) >> GPMI_CTRL0_CS_SHIFT
                : 0;

    if (ctrl0 & (GPMI_CTRL0_SFTRST | GPMI_CTRL0_CLKGATE)) {
        refuse(g, GPMI_COUNT_RUN_WHILE_HELD);
        return;
    }
    if (!(ctrl0 & GPMI_CTRL0_WORD_8BIT)) {
        refuse(g, GPMI_COUNT_WORD_LENGTH);
        return;
    }
    if (!selected(g)) {
        count(g, GPMI_COUNT_EMPTY_CHIP_SELECT);
    }

    switch ((ctrl0 & GPMI_CTRL0_MODE_MASK) >> GPMI_CTRL0_MODE_SHIFT) {
    case GPMI_MODE_WAIT_FOR_READY:
        if (chip_ready(g, g->cs)) {
            return;
        }
        g->phase = GPMI_WAITING;
        if (nand_ready_at(ready_source(g, g->cs)) == NAND_NEVER) {
            count(g, GPMI_COUNT_WAIT_WITHOUT_END);
            return;
        }
        g->host->wait_until(g->host_opaque, nand_ready_at(ready_source(g, g->cs)));
        return;

    case GPMI_MODE_READ_AND_COMPARE:
        refuse(g, GPMI_COUNT_READ_AND_COMPARE);
        return;

    case GPMI_MODE_WRITE:
    case GPMI_MODE_READ:
        if (reg_value(g, GPMI_ECCCTRL) & GPMI_ECCCTRL_ENABLE_ECC) {
            ecc_transfer(g, (ctrl0 & GPMI_CTRL0_MODE_MASK) >> GPMI_CTRL0_MODE_SHIFT,
                         length ? length : 0x10000);
            return;
        }
        if ((ctrl0 & GPMI_CTRL0_MODE_MASK) >> GPMI_CTRL0_MODE_SHIFT == GPMI_MODE_READ) {
            if ((ctrl0 & GPMI_CTRL0_ADDRESS_MASK) >> GPMI_CTRL0_ADDRESS_SHIFT != GPMI_ADDRESS_DATA) {
                refuse(g, GPMI_COUNT_READ_OF_LATCH);
                return;
            }
            g->phase = GPMI_READING;
        } else {
            g->phase = GPMI_WRITING;
        }
        g->remaining = length ? length : 0x10000;
        g->first = true;
        *reg(g, GPMI_CTRL0) |= GPMI_CTRL0_RUN;
        return;

    default:
        return;
    }
}

static bool ready(void *opaque)
{
    Gpmi *g = opaque;

    return chip_ready(g, g->cs);
}

/* Bytes from the chip for the engine to put in memory. */
static uint32_t to_memory(void *opaque, uint8_t *buffer, uint32_t length)
{
    Gpmi *g = opaque;
    Nand *chip = selected(g);
    uint64_t t = now(g);

    if (g->phase != GPMI_READING) {
        count(g, GPMI_COUNT_DATA_WITHOUT_COMMAND);
        return 0;
    }
    if (length > g->remaining) {
        length = g->remaining;
    }
    for (uint32_t i = 0; i < length; i++) {
        buffer[i] = chip ? nand_data_out(chip, t) : 0xff;
    }
    g->remaining -= length;
    if (g->remaining == 0) {
        end_command(g);
    }
    return length;
}

/* Bytes the engine took from memory, for the chip's command, address or data latch. */
static uint32_t from_memory(void *opaque, const uint8_t *buffer, uint32_t length)
{
    Gpmi *g = opaque;
    Nand *chip = selected(g);
    uint32_t ctrl0 = reg_value(g, GPMI_CTRL0);
    unsigned latch = (ctrl0 & GPMI_CTRL0_ADDRESS_MASK) >> GPMI_CTRL0_ADDRESS_SHIFT;
    uint64_t t = now(g);

    if (g->phase != GPMI_WRITING) {
        count(g, GPMI_COUNT_DATA_WITHOUT_COMMAND);
        return 0;
    }
    if (length > g->remaining) {
        length = g->remaining;
    }
    for (uint32_t i = 0; chip && i < length; i++) {
        unsigned to = latch;

        /* with the increment, the first byte is a command and the rest are addresses */
        if (latch == GPMI_ADDRESS_CLE && (ctrl0 & GPMI_CTRL0_ADDRESS_INCREMENT) && !g->first) {
            to = GPMI_ADDRESS_ALE;
        }
        g->first = false;
        switch (to) {
        case GPMI_ADDRESS_CLE:
            nand_command(chip, buffer[i], t);
            break;
        case GPMI_ADDRESS_ALE:
            nand_address(chip, buffer[i], t);
            break;
        default:
            nand_data_in(chip, buffer[i], t);
            break;
        }
    }
    g->remaining -= length;
    if (g->remaining == 0) {
        end_command(g);
    }
    if (chip && !nand_powered(chip) && !g->power_reported) {
        g->power_reported = true;
        g->host->power_lost(g->host_opaque);
    }
    return length;
}

static ApbhDeviceState state(void *opaque)
{
    Gpmi *g = opaque;

    if (g->failed) {
        return APBH_DEVICE_TERMINATED;
    }
    switch (g->phase) {
    case GPMI_WAITING:
        if (!chip_ready(g, g->cs)) {
            return APBH_DEVICE_BUSY;
        }
        g->phase = GPMI_IDLE;
        return APBH_DEVICE_DONE;
    case GPMI_WRITING:
    case GPMI_READING:
        return APBH_DEVICE_BUSY;
    default:
        return APBH_DEVICE_DONE;
    }
}

/* The sense line. What would set it is not in the model: a read-and-compare is refused,
 * and a wait for ready has no time-out (emulator.gpmi-busy-timeout). */
static bool sense(void *opaque)
{
    (void)opaque;
    return false;
}

const ApbhDevice gpmi_apbh_device = {
    .pio = pio,
    .kick = kick,
    .ready = ready,
    .to_memory = to_memory,
    .from_memory = from_memory,
    .state = state,
    .sense = sense,
};

/* ---- the register window ---- */

static uint32_t stat_value(const Gpmi *g)
{
    uint32_t value = GPMI_STAT_PRESENT | GPMI_STAT_FIFO_EMPTY;

    if (g->invalid_buffer_mask) {
        value |= GPMI_STAT_INVALID_BUFFER_MASK;
    }
    for (unsigned cs = 0; cs < GPMI_CHIP_SELECTS; cs++) {
        if (chip_ready(g, cs)) {
            value |= 1u << (GPMI_STAT_READY_SHIFT + cs);
        }
    }
    return value;
}

uint32_t gpmi_read(Gpmi *g, uint32_t offset)
{
    if (offset >= GPMI_REGISTERS * 0x10 || (offset & 0xf)) {
        count(g, GPMI_COUNT_NO_REGISTER);
        return 0;
    }
    if (offset == GPMI_STAT) {
        return stat_value(g);
    }
    return reg_value(g, offset);
}

void gpmi_write(Gpmi *g, uint32_t offset, uint32_t value)
{
    uint32_t base = offset & ~0xfu;
    unsigned alias = offset & 0xf;
    uint32_t next;

    if (base >= GPMI_REGISTERS * 0x10 || (alias & 3)) {
        count(g, GPMI_COUNT_NO_REGISTER);
        return;
    }
    switch (reg_table[base >> 4].kind) {
    case REG_READ_ONLY:
        /* the data register is the engine's to use */
        count(g, base == GPMI_DATA ? GPMI_COUNT_CPU_DRIVEN : GPMI_COUNT_READ_ONLY);
        return;
    case REG_STORED:
        if (alias) {
            count(g, GPMI_COUNT_NO_REGISTER);
            return;
        }
        next = value;
        break;
    case REG_STORED_SCT:
        switch (alias) {
        case 0x4:
            next = reg_value(g, base) | value;
            break;
        case 0x8:
            next = reg_value(g, base) & ~value;
            break;
        case 0xc:
            next = reg_value(g, base) ^ value;
            break;
        default:
            next = value;
            break;
        }
        break;
    default:
        return;
    }

    switch (base) {
    case GPMI_CTRL0:
        if (next & GPMI_CTRL0_SFTRST) {
            /* held in reset: every register back to its default, and the clock gated */
            gpmi_reset(g);
            return;
        }
        if ((next & GPMI_CTRL0_RUN) && !(reg_value(g, GPMI_CTRL0) & GPMI_CTRL0_RUN)) {
            count(g, GPMI_COUNT_CPU_DRIVEN);
            next &= ~GPMI_CTRL0_RUN;
        }
        *reg(g, base) = next;
        return;
    case GPMI_CTRL1:
        *reg(g, base) = next;
        drive_write_protect(g);
        return;
    default:
        *reg(g, base) = next;
        return;
    }
}
