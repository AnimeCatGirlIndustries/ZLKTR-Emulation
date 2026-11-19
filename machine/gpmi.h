/*
 * The i.MX6's NAND controller (GPMI): the block that turns a command from the DMA engine
 * into command, address and data cycles on the NAND bus.
 *
 * This is the controller alone: registers in, and the peripheral end of an APBH channel
 * (apbh.h) whose data it moves to and from the chip (nand.h) on the selected chip select.
 * It knows nothing of QEMU. State is one structure, the registers are a table, nothing is
 * allocated.
 *
 * A transfer with error correction goes through the BCH block (bch.h): a read takes the
 * page off the chip and hands it over to be decoded into memory; a write sends the chip
 * the page the block encodes from memory. What the model does not implement, or the
 * reference manual leaves undefined, is refused and counted: see GpmiCount.
 *
 * Sources: i.MX 6Dual/6Quad Reference Manual rev. 2, chapter 29, and the three drivers,
 * as digested in docs/components/emulator/reference/nand/.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_GPMI_H
#define HW_ARM_XDJ_XZ_GPMI_H

#include "apbh.h"
#include "bch.h"
#include "nand.h"

enum {
    GPMI_CHIP_SELECTS = 4,
    GPMI_REGION = 0x2000,
    /* registers are 0x10 apart; the last is at 0x130 */
    GPMI_REGISTERS = 20,
    /* the registers a command structure's PIO words load, in order */
    GPMI_PIO_WORDS = 6,
};

/* Register offsets. */
enum {
    GPMI_CTRL0 = 0x000,
    GPMI_COMPARE = 0x010,
    GPMI_ECCCTRL = 0x020,
    GPMI_ECCCOUNT = 0x030,
    GPMI_PAYLOAD = 0x040,
    GPMI_AUXILIARY = 0x050,
    GPMI_CTRL1 = 0x060,
    GPMI_TIMING0 = 0x070,
    GPMI_TIMING1 = 0x080,
    GPMI_TIMING2 = 0x090,
    GPMI_DATA = 0x0a0,
    GPMI_STAT = 0x0b0,
    GPMI_DEBUG = 0x0c0,
    GPMI_VERSION = 0x0d0,
    GPMI_DEBUG2 = 0x0e0,
    GPMI_DEBUG3 = 0x0f0,
    GPMI_READ_DDR_DLL_CTRL = 0x100,
    GPMI_WRITE_DDR_DLL_CTRL = 0x110,
    GPMI_READ_DDR_DLL_STS = 0x120,
    GPMI_WRITE_DDR_DLL_STS = 0x130,
};

#define GPMI_CTRL0_SFTRST (1u << 31)
#define GPMI_CTRL0_CLKGATE (1u << 30)
#define GPMI_CTRL0_RUN (1u << 29)
#define GPMI_CTRL0_DEV_IRQ_EN (1u << 28)
#define GPMI_CTRL0_MODE_SHIFT 24
#define GPMI_CTRL0_MODE_MASK (3u << 24)
#define GPMI_CTRL0_WORD_8BIT (1u << 23)
#define GPMI_CTRL0_CS_SHIFT 20
#define GPMI_CTRL0_CS_MASK (7u << 20)
#define GPMI_CTRL0_ADDRESS_SHIFT 17
#define GPMI_CTRL0_ADDRESS_MASK (7u << 17)
#define GPMI_CTRL0_ADDRESS_INCREMENT (1u << 16)
#define GPMI_CTRL0_COUNT_MASK 0xffffu

#define GPMI_ECCCTRL_HANDLE_SHIFT 16
#define GPMI_ECCCTRL_CMD_SHIFT 13
#define GPMI_ECCCTRL_CMD_MASK (3u << 13)
#define GPMI_ECCCTRL_CMD_DECODE 0
#define GPMI_ECCCTRL_CMD_ENCODE 1
#define GPMI_ECCCTRL_ENABLE_ECC (1u << 12)
#define GPMI_ECCCTRL_BUFFER_MASK 0x1ffu
/* the whole page: the only buffer mask a client uses */
#define GPMI_ECCCTRL_BUFFER_PAGE 0x1ffu

#define GPMI_CTRL1_DECOUPLE_CS (1u << 24)
#define GPMI_CTRL1_TIMEOUT_IRQ_EN (1u << 20)
#define GPMI_CTRL1_GANGED_RDYBUSY (1u << 19)
#define GPMI_CTRL1_DEV_IRQ (1u << 10)
#define GPMI_CTRL1_TIMEOUT_IRQ (1u << 9)
/* 1: the chip's write-protect pin is released */
#define GPMI_CTRL1_DEV_RESET (1u << 3)

#define GPMI_STAT_PRESENT (1u << 0)
#define GPMI_STAT_FIFO_EMPTY (1u << 2)
#define GPMI_STAT_INVALID_BUFFER_MASK (1u << 3)
#define GPMI_STAT_READY_SHIFT 24

/* CTRL0's command mode. */
enum {
    GPMI_MODE_WRITE = 0,
    GPMI_MODE_READ = 1,
    GPMI_MODE_READ_AND_COMPARE = 2,
    GPMI_MODE_WAIT_FOR_READY = 3,
};

/* CTRL0's address field: which of the chip's latches the bytes go to. */
enum {
    GPMI_ADDRESS_DATA = 0,
    GPMI_ADDRESS_CLE = 1,
    GPMI_ADDRESS_ALE = 2,
};

/* The command the controller has in hand. */
typedef enum {
    GPMI_IDLE,
    /* bytes still to come from the DMA engine for the chip */
    GPMI_WRITING,
    /* bytes still to go from the chip to the DMA engine */
    GPMI_READING,
    /* waiting for the chip's ready line */
    GPMI_WAITING,
} GpmiPhase;

typedef enum {
    /* read as 0, write dropped: an offset with no register */
    GPMI_COUNT_NO_REGISTER,
    /* dropped: a write to a read-only register */
    GPMI_COUNT_READ_ONLY,
    /* dropped: the processor setting RUN or using the data register itself; every client
     * drives the controller through the DMA engine */
    GPMI_COUNT_CPU_DRIVEN,
    /* command ended early: started while the block is in reset or clock-gated */
    GPMI_COUNT_RUN_WHILE_HELD,
    /* command ended early: a transfer with error correction that the BCH block refused or
     * could not finish (its own counters say why), or with no BCH block attached */
    GPMI_COUNT_ECC_FAILED,
    /* command ended early: a buffer mask other than the whole page, or an ECC command that
     * does not go with the transfer's direction */
    GPMI_COUNT_ECC_SETUP,
    /* command ended early: read-and-compare, which no client uses */
    GPMI_COUNT_READ_AND_COMPARE,
    /* command ended early: a word length other than eight bits */
    GPMI_COUNT_WORD_LENGTH,
    /* command ended early: a read from the command or the address latch */
    GPMI_COUNT_READ_OF_LATCH,
    /* noted: a command started while the one before still had bytes to move */
    GPMI_COUNT_COMMAND_ABANDONED,
    /* the engine's transfer ended early: data moved with no command to take or give it */
    GPMI_COUNT_DATA_WITHOUT_COMMAND,
    /* dropped: more PIO words than the controller has registers for them */
    GPMI_COUNT_PIO_BEYOND,
    /* noted: a command for a chip select with no chip; writes go nowhere, reads are 0xff */
    GPMI_COUNT_EMPTY_CHIP_SELECT,
    /* noted: a wait for a chip that will never be ready (a stuck-chip fault). The wait does
     * not end: the controller's own time-out (TIMING1's DEVICE_BUSY_TIMEOUT) is not in the
     * model, and each client gives up on its own clock */
    GPMI_COUNT_WAIT_WITHOUT_END,
    GPMI_COUNT_KINDS,
} GpmiCount;

extern const char *const gpmi_count_name[GPMI_COUNT_KINDS];

/* What the controller needs of whatever holds it: a clock, and a call when it waits. */
typedef struct GpmiHost {
    /* nanoseconds, never backwards */
    uint64_t (*now)(void *opaque);
    /* the chip is busy until `when`: poke the DMA channel then (apbh_poke), so a chain
     * that waits for it goes on */
    void (*wait_until)(void *opaque, uint64_t when);
    /* an interrupt line of the controller or of the BCH block may have changed */
    void (*lines)(void *opaque);
    /* a chip has lost its supply (a power-cut fault): the machine's power is gone. Called
     * once for each loss */
    void (*power_lost)(void *opaque);
} GpmiHost;

typedef struct Gpmi {
    uint32_t reg[GPMI_REGISTERS];
    Nand *chip[GPMI_CHIP_SELECTS];
    Bch *bch;
    const GpmiHost *host;
    void *host_opaque;

    GpmiPhase phase;
    /* the chip select of the command in hand, or of the last one */
    uint8_t cs;
    uint32_t remaining;
    /* no byte of the command has moved yet: the first goes to the command latch */
    bool first;
    /* the command in hand was refused or failed */
    bool failed;
    /* the buffer mask of the last ECC transfer was not one the block has */
    bool invalid_buffer_mask;
    /* the host has been told of the chip's loss of power */
    bool power_reported;
    /* a page on its way between the chip and the BCH block */
    uint8_t page[BCH_STREAM_MAX];

    uint32_t count[GPMI_COUNT_KINDS];
} Gpmi;

/* The peripheral end of an APBH channel; its opaque is the Gpmi. */
extern const ApbhDevice gpmi_apbh_device;

/* The block as it comes out of reset. Chips are attached after. */
void gpmi_init(Gpmi *g, const GpmiHost *host, void *host_opaque);
void gpmi_attach(Gpmi *g, unsigned chip_select, Nand *chip);
void gpmi_attach_bch(Gpmi *g, Bch *bch);
/* A power-on reset of the registers; chips and counters stay. */
void gpmi_reset(Gpmi *g);

uint32_t gpmi_read(Gpmi *g, uint32_t offset);
void gpmi_write(Gpmi *g, uint32_t offset, uint32_t value);

/* The level of the controller's own interrupt line: a time-out. */
bool gpmi_irq(const Gpmi *g);

#endif
