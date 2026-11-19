/*
 * A raw NAND flash chip, as the deck's Macronix MX30LF2G18AC behaves on its bus.
 *
 * This is the chip alone: command, address and data cycles in, data cycles out, and a
 * ready line. It knows nothing of QEMU, of the controller that drives it or of error
 * correction. The image it works on is the chip's cells exactly as stored: every page is
 * its 2048 data bytes followed by its 64 spare bytes, pages in address order.
 *
 * State is one structure, nothing is allocated, and what a cycle does is a switch over
 * the chip's state. A command, an address or a read the model does not implement, or
 * that the datasheet leaves undefined, is refused and counted: see NandCount. The chip
 * does nothing wrong unless a test arms a fault: see NandFault.
 *
 * Sources: Macronix PM2129 rev. 1.4 and ONFI 1.0, as digested in
 * docs/components/emulator/reference/nand/chip.md.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_NAND_H
#define HW_ARM_XDJ_XZ_NAND_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

/* The geometry every address computation uses: the address cycles carry a 12-bit column. */
enum {
    NAND_PAGE_DATA = 2048,
    NAND_PAGE_SPARE = 64,
    NAND_PAGE_RAW = NAND_PAGE_DATA + NAND_PAGE_SPARE,
    NAND_PAGES_PER_BLOCK = 64,
    NAND_BLOCKS_MAX = 2048,
    NAND_PAGES_MAX = NAND_BLOCKS_MAX * NAND_PAGES_PER_BLOCK,
    NAND_ID_MAX = 8,
    NAND_PARAM_PAGE = 256,
    NAND_PARAM_COPIES = 3,
    /* programs of one page between erases that the datasheet allows */
    NAND_PARTIAL_PROGRAMS = 4,
};

/* Opcodes the model acts on. */
enum {
    NAND_CMD_READ = 0x00,
    NAND_CMD_RANDOM_OUT = 0x05,
    NAND_CMD_PROGRAM_CONFIRM = 0x10,
    NAND_CMD_READ_CONFIRM = 0x30,
    NAND_CMD_CACHE_READ = 0x31,
    NAND_CMD_CACHE_READ_END = 0x3f,
    NAND_CMD_ERASE = 0x60,
    NAND_CMD_STATUS = 0x70,
    NAND_CMD_PROGRAM = 0x80,
    NAND_CMD_RANDOM_IN = 0x85,
    NAND_CMD_READ_ID = 0x90,
    NAND_CMD_ERASE_CONFIRM = 0xd0,
    NAND_CMD_RANDOM_OUT_CONFIRM = 0xe0,
    NAND_CMD_PARAM_PAGE = 0xec,
    NAND_CMD_GET_FEATURE = 0xee,
    NAND_CMD_SET_FEATURE = 0xef,
    NAND_CMD_RESET = 0xff,
};

/* Status register bits. */
enum {
    NAND_STATUS_FAIL = 1 << 0,
    NAND_STATUS_ARRAY_READY = 1 << 5,
    NAND_STATUS_READY = 1 << 6,
    NAND_STATUS_UNPROTECTED = 1 << 7,
};

/* What the chip is busy with: the index of its busy time in NandConfig. */
typedef enum {
    NAND_BUSY_RESET,
    NAND_BUSY_READ,
    NAND_BUSY_CACHE_READ,
    NAND_BUSY_PROGRAM,
    NAND_BUSY_ERASE,
    NAND_BUSY_FEATURE,
    NAND_BUSY_KINDS,
} NandBusy;

/*
 * Everything the model refuses, tolerates or notes, one counter each. "Refused" means
 * the cycle changed nothing; the others say what the model did instead.
 */
typedef enum {
    /* refused: an opcode that is not in the datasheet's command table */
    NAND_COUNT_UNKNOWN_COMMAND,
    /* refused: in the datasheet, not in this model (cache program, two-plane, unique ID,
     * OTP, enhanced status, block protection status) */
    NAND_COUNT_UNIMPLEMENTED_COMMAND,
    /* refused: a confirm or follow-on opcode with nothing before it to confirm */
    NAND_COUNT_OUT_OF_SEQUENCE,
    /* refused: any command but status and reset while the chip is busy */
    NAND_COUNT_COMMAND_WHILE_BUSY,
    /* ignored: an address cycle no command was waiting for (the stock boot loader sends
     * two after each cache read command) */
    NAND_COUNT_STRAY_ADDRESS,
    /* ignored: a data-in cycle outside a program */
    NAND_COUNT_STRAY_WRITE,
    /* answered 0xff: a data-out cycle with nothing to output, or while busy */
    NAND_COUNT_STRAY_READ,
    /* answered 0xff: a read past the last byte of the page, the ID, the ONFI signature or
     * the last parameter page copy; the documents leave these undefined */
    NAND_COUNT_READ_PAST_END,
    /* ignored: a byte written past the end of the page buffer */
    NAND_COUNT_WRITE_PAST_END,
    /* noted, and masked off: address bits the datasheet says must be low */
    NAND_COUNT_ADDRESS_RESERVED_BITS,
    /* refused: a column beyond the page, or a page beyond the chip */
    NAND_COUNT_ADDRESS_OUT_OF_RANGE,
    /* refused: a program or erase while write-protected */
    NAND_COUNT_WRITE_PROTECTED,
    /* noted, and done: a page programmed below one already programmed in its block */
    NAND_COUNT_PROGRAM_OUT_OF_ORDER,
    /* noted, and done: a fifth program of one page since its block was erased */
    NAND_COUNT_PROGRAM_OVER_LIMIT,
    /* answered zeros, or dropped: a feature the datasheet marks reserved, or says is not
     * valid with the block-protection pin low (address A0h), or that this model has none
     * of (the OTP modes of address 90h) */
    NAND_COUNT_FEATURE_UNDEFINED,
    /* noted: the first command after power-on was not a reset */
    NAND_COUNT_NO_RESET_AFTER_POWER_ON,
    /* ignored, reads answered 0xff: a cycle after a power-cut fault took the chip's supply */
    NAND_COUNT_POWERED_OFF,
    NAND_COUNT_KINDS,
} NandCount;

/* One name per counter, for whatever reports them. */
extern const char *const nand_count_name[NAND_COUNT_KINDS];

/* What is one part and not another: identity, size and busy times. */
typedef struct NandConfig {
    uint32_t blocks;
    uint8_t id[NAND_ID_MAX];
    uint8_t id_len;
    /* one copy of the ONFI parameter page, its CRC included */
    uint8_t param[NAND_PARAM_PAGE];
    /* the block-protection pin (PT) is high: blocks come up locked and feature address A0h
     * is valid. Low on the deck: the stock software programs and erases without ever
     * unlocking. The model has only the low case */
    bool protection_pin;
    /* nanoseconds the chip stays busy after each kind of operation */
    uint64_t busy_ns[NAND_BUSY_KINDS];
} NandConfig;

/* The deck's chip. Busy times are zero: every operation is done when it is asked for. */
extern const NandConfig nand_mx30lf2g18ac;
/* The same chip with the datasheet's maximum busy times. */
extern const NandConfig nand_mx30lf2g18ac_timed;

/*
 * Faults: what a test makes the chip do wrong. None is armed unless a test arms it; the
 * chip never fails by itself. A fault names an operation and a range of pages, and fires
 * when that operation is confirmed on a page in the range (an erase: on a block with a
 * page in the range).
 *
 * Every kind first does part of the operation, as much as `keep` says, because that is
 * what the cells of a chip hold when an operation does not finish; how much is the
 * test's choice, not the model's. Then:
 */
typedef enum {
    NAND_FAULT_NONE,
    /* the chip ends the operation in its usual time and reports FAIL in its status: a
     * block gone bad in use. Program and erase */
    NAND_FAULT_FAIL,
    /* the chip stays busy: until it is reset, or for as long as `release_ns` says. Read,
     * program and erase */
    NAND_FAULT_STUCK,
    /* the supply goes: the chip ignores every cycle until it is powered on again. Program
     * and erase */
    NAND_FAULT_POWER_CUT,
    NAND_FAULT_KINDS,
} NandFaultKind;

extern const char *const nand_fault_name[NAND_FAULT_KINDS];

enum {
    NAND_FAULT_SLOTS = 8,
};

/* `keep`: the whole operation is done before the fault. */
#define NAND_KEEP_ALL UINT32_MAX
/* `times`: the fault fires on every match. */
#define NAND_FAULT_ALWAYS UINT32_MAX
/* A time that never comes: when a stuck chip is next ready. */
#define NAND_NEVER UINT64_MAX

typedef struct NandFault {
    NandFaultKind kind;
    /* NAND_BUSY_READ (a page read or a cache read), NAND_BUSY_PROGRAM or NAND_BUSY_ERASE */
    NandBusy op;
    /* pages, inclusive */
    uint32_t first_row;
    uint32_t last_row;
    /* matching operations that go through untouched before the first firing */
    uint32_t skip;
    /* firings before the fault is spent; NAND_FAULT_ALWAYS for no end */
    uint32_t times;
    /* how much of the operation is done: a program clears the cells of the first `keep`
     * bytes of the page (of 2112) and leaves the rest; an erase erases the first `keep`
     * pages of the block (of 64) and leaves the rest. Not used by a read */
    uint32_t keep;
    /* stuck: nanoseconds after which the chip is ready by itself; 0 for never, when only a
     * reset ends it */
    uint64_t release_ns;
} NandFault;

/* The armed faults and what has fired. The caller's, as the image is: it outlives a power
 * cycle of the chip. */
typedef struct NandFaults {
    NandFault slot[NAND_FAULT_SLOTS];
    uint32_t fired[NAND_FAULT_KINDS];
} NandFaults;

/* Arm one. False, and nothing armed: no slot is free, or the fault is not one the model
 * has (a kind its operation does not go with, an empty range, no firings). */
bool nand_fault_arm(NandFaults *faults, const NandFault *fault);
/* Disarm every fault. What has fired stays counted. */
void nand_fault_clear(NandFaults *faults);

/* What the chip is doing between cycles. */
typedef enum {
    /* nothing pending */
    NAND_PHASE_IDLE,
    /* a command is collecting its address cycles */
    NAND_PHASE_ADDRESS,
    /* read: address complete, waiting for the confirm */
    NAND_PHASE_READ_ARMED,
    /* a program is taking data into the page buffer */
    NAND_PHASE_PROGRAM_DATA,
    /* erase: address complete, waiting for the confirm */
    NAND_PHASE_ERASE_ARMED,
    /* set feature: taking the four parameter bytes */
    NAND_PHASE_FEATURE_DATA,
} NandPhase;

/* What a data-out cycle returns. */
typedef enum {
    NAND_OUT_NONE,
    NAND_OUT_PAGE,
    NAND_OUT_ID,
    NAND_OUT_ONFI_SIGNATURE,
    NAND_OUT_PARAM,
    NAND_OUT_FEATURE,
} NandOut;

typedef struct Nand {
    const NandConfig *config;
    /* config->blocks * 64 pages of NAND_PAGE_RAW bytes; the caller's, kept across resets */
    uint8_t *image;
    /* the faults a test has armed, or NULL; the caller's */
    NandFaults *faults;
    bool write_protected;
    /* a power-cut fault fired: nothing happens until the next nand_power_on */
    bool off;

    NandPhase phase;
    /* the opcode whose address cycles are being collected */
    uint8_t pending;
    uint8_t address[5];
    uint8_t address_have;
    uint8_t address_want;

    /* data out */
    NandOut out;
    uint32_t out_pos;
    /* reads return the status register until the next command */
    bool status_mode;
    /* what a bare read command returns to after a status read */
    NandOut resume_out;
    uint32_t resume_pos;

    /* the page register and the page it belongs to */
    uint8_t page[NAND_PAGE_RAW];
    uint32_t row;
    uint32_t column;
    /* the page the next cache read outputs; valid after a completed read */
    uint32_t cache_row;
    bool cache_valid;

    /* feature address 90h, array operation mode: 00h is normal operation */
    uint8_t array_mode;
    /* get feature: the four parameter bytes on offer; set feature: those taken so far */
    uint8_t feature[4];
    uint8_t feature_address;
    uint8_t feature_have;

    bool fail;
    bool seen_command;
    uint64_t busy_until;

    /* per block: one more than the highest page programmed since its erase */
    uint8_t programmed_to[NAND_BLOCKS_MAX];
    /* per page: programs since its block's erase, saturating */
    uint8_t programs[NAND_PAGES_MAX];

    uint32_t count[NAND_COUNT_KINDS];
    /* the opcode last counted as unknown or unimplemented: which one it was */
    uint32_t last_refused;
} Nand;

/*
 * Power the chip on over an image. Nothing in the image changes. What the model tracks
 * about programming order starts over, as it does not survive a power cycle.
 */
void nand_power_on(Nand *n, const NandConfig *config, uint8_t *image);
/* Give the chip a fault table, or NULL for none. Power-on forgets it: attach it again. */
void nand_attach_faults(Nand *n, NandFaults *faults);
/* False after a power-cut fault, until the next power-on. */
bool nand_powered(const Nand *n);

/* One bus cycle each. `now` is any clock in nanoseconds that does not go backwards. */
void nand_command(Nand *n, uint8_t opcode, uint64_t now);
void nand_address(Nand *n, uint8_t value, uint64_t now);
void nand_data_in(Nand *n, uint8_t value, uint64_t now);
uint8_t nand_data_out(Nand *n, uint64_t now);

/* The ready line. */
bool nand_ready(const Nand *n, uint64_t now);
/* When the chip is next ready: `now` or earlier if it already is, NAND_NEVER if stuck. */
uint64_t nand_ready_at(const Nand *n);
/* The status register as a status read returns it. */
uint8_t nand_status(const Nand *n, uint64_t now);

/* Bytes in the image of a chip with this configuration. */
size_t nand_image_size(const NandConfig *config);

/* The ONFI parameter page checksum over the first 254 bytes of a page. */
uint16_t nand_onfi_crc(const uint8_t *param);

#endif
