/*
 * A raw NAND flash chip: see nand.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "nand.h"

const char *const nand_count_name[NAND_COUNT_KINDS] = {
    [NAND_COUNT_UNKNOWN_COMMAND] = "unknown-command",
    [NAND_COUNT_UNIMPLEMENTED_COMMAND] = "unimplemented-command",
    [NAND_COUNT_OUT_OF_SEQUENCE] = "out-of-sequence",
    [NAND_COUNT_COMMAND_WHILE_BUSY] = "command-while-busy",
    [NAND_COUNT_STRAY_ADDRESS] = "stray-address",
    [NAND_COUNT_STRAY_WRITE] = "stray-write",
    [NAND_COUNT_STRAY_READ] = "stray-read",
    [NAND_COUNT_READ_PAST_END] = "read-past-end",
    [NAND_COUNT_WRITE_PAST_END] = "write-past-end",
    [NAND_COUNT_ADDRESS_RESERVED_BITS] = "address-reserved-bits",
    [NAND_COUNT_ADDRESS_OUT_OF_RANGE] = "address-out-of-range",
    [NAND_COUNT_WRITE_PROTECTED] = "write-protected",
    [NAND_COUNT_PROGRAM_OUT_OF_ORDER] = "program-out-of-order",
    [NAND_COUNT_PROGRAM_OVER_LIMIT] = "program-over-limit",
    [NAND_COUNT_FEATURE_UNDEFINED] = "feature-undefined",
    [NAND_COUNT_NO_RESET_AFTER_POWER_ON] = "no-reset-after-power-on",
    [NAND_COUNT_POWERED_OFF] = "powered-off",
};

const char *const nand_fault_name[NAND_FAULT_KINDS] = {
    [NAND_FAULT_NONE] = "none",
    [NAND_FAULT_FAIL] = "fail",
    [NAND_FAULT_STUCK] = "stuck",
    [NAND_FAULT_POWER_CUT] = "cut",
};

/*
 * The MX30LF2G18AC's parameter page, datasheet table 7, 2 Gbit column. Bytes not listed
 * are zero. The checksum is ONFI's CRC taken a byte at a time from byte 0, which is how
 * every host computes it; the datasheet gives no value ("set at test").
 */
#define MX30LF2G18AC_PARAM                                                              \
    {                                                                                   \
        [0] = 'O', 'N', 'F', 'I',                                                       \
        [4] = 0x02, 0x00,               /* revision: ONFI 1.0 */                        \
        [6] = 0x18, 0x00,               /* features */                                  \
        [8] = 0x3f, 0x00,               /* optional commands */                         \
        [32] = 'M', 'A', 'C', 'R', 'O', 'N', 'I', 'X', ' ', ' ', ' ', ' ',              \
        [44] = 'M', 'X', '3', '0', 'L', 'F', '2', 'G', '1', '8', 'A', 'C',              \
               ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',                                  \
        [64] = 0xc2,                    /* JEDEC manufacturer */                        \
        [80] = 0x00, 0x08, 0x00, 0x00,  /* data bytes per page: 2048 */                 \
        [84] = 0x40, 0x00,              /* spare bytes per page: 64 */                  \
        [86] = 0x00, 0x02, 0x00, 0x00,  /* data bytes per partial page: 512 */          \
        [90] = 0x10, 0x00,              /* spare bytes per partial page: 16 */          \
        [92] = 0x40, 0x00, 0x00, 0x00,  /* pages per block: 64 */                       \
        [96] = 0x00, 0x08, 0x00, 0x00,  /* blocks per unit: 2048 */                     \
        [100] = 0x01,                   /* units */                                     \
        [101] = 0x23,                   /* address cycles: 2 column, 3 row */           \
        [102] = 0x01,                   /* bits per cell */                             \
        [103] = 0x28, 0x00,             /* bad blocks at most: 40 */                    \
        [105] = 0x01, 0x05,             /* block endurance: 1e5 */                      \
        [107] = 0x01,                   /* guaranteed valid blocks at the start */      \
        [108] = 0x01, 0x03,             /* their endurance: 1e3 */                      \
        [110] = 0x04,                   /* programs per page */                         \
        [112] = 0x04,                   /* ECC bits the chip asks for */                \
        [113] = 0x01,                   /* interleaved address bits */                  \
        [114] = 0x0e,                   /* interleaved operation attributes */          \
        [128] = 0x0a,                   /* pin capacitance, pF */                       \
        [129] = 0x3f, 0x00,             /* timing modes 0 to 5 */                       \
        [131] = 0x3f, 0x00,             /* program cache timing modes */                \
        [133] = 0x58, 0x02,             /* page program at most 600 us */               \
        [135] = 0xac, 0x0d,             /* block erase at most 3500 us */               \
        [137] = 0x19, 0x00,             /* page read at most 25 us */                   \
        [139] = 0x3c, 0x00,             /* change column setup at least 60 ns */        \
        [254] = 0xa8, 0xea,             /* checksum */                                  \
    }

const NandConfig nand_mx30lf2g18ac = {
    .blocks = 2048,
    .id = { 0xc2, 0xda, 0x90, 0x95, 0x06 },
    .id_len = 5,
    .param = MX30LF2G18AC_PARAM,
};

/* Datasheet tables 14 and 15, maxima; reset is its longest case, from an erase. */
const NandConfig nand_mx30lf2g18ac_timed = {
    .blocks = 2048,
    .id = { 0xc2, 0xda, 0x90, 0x95, 0x06 },
    .id_len = 5,
    .param = MX30LF2G18AC_PARAM,
    .busy_ns = {
        [NAND_BUSY_RESET] = 500 * 1000,
        [NAND_BUSY_READ] = 25 * 1000,
        [NAND_BUSY_CACHE_READ] = 25 * 1000,
        [NAND_BUSY_PROGRAM] = 600 * 1000,
        [NAND_BUSY_ERASE] = 3500 * 1000,
        [NAND_BUSY_FEATURE] = 1 * 1000,
    },
};

static const uint8_t onfi_signature[4] = { 'O', 'N', 'F', 'I' };

uint16_t nand_onfi_crc(const uint8_t *param)
{
    uint16_t crc = 0x4f4e;

    for (int i = 0; i < NAND_PARAM_PAGE - 2; i++) {
        crc ^= (uint16_t)(param[i] << 8);
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x8005) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

size_t nand_image_size(const NandConfig *config)
{
    return (size_t)config->blocks * NAND_PAGES_PER_BLOCK * NAND_PAGE_RAW;
}

static uint32_t pages(const Nand *n)
{
    return n->config->blocks * NAND_PAGES_PER_BLOCK;
}

static uint8_t *cells(Nand *n, uint32_t row)
{
    return n->image + (size_t)row * NAND_PAGE_RAW;
}

static void count(Nand *n, NandCount what)
{
    n->count[what]++;
}

static void busy(Nand *n, NandBusy kind, uint64_t now)
{
    n->busy_until = now + n->config->busy_ns[kind];
}

/* The ready line. An unpowered chip does not pull it low. */
bool nand_ready(const Nand *n, uint64_t now)
{
    return n->off || now >= n->busy_until;
}

bool nand_powered(const Nand *n)
{
    return !n->off;
}

void nand_attach_faults(Nand *n, NandFaults *faults)
{
    n->faults = faults;
}

bool nand_fault_arm(NandFaults *faults, const NandFault *fault)
{
    bool goes;

    switch (fault->kind) {
    case NAND_FAULT_FAIL:
    case NAND_FAULT_POWER_CUT:
        goes = fault->op == NAND_BUSY_PROGRAM || fault->op == NAND_BUSY_ERASE;
        break;
    case NAND_FAULT_STUCK:
        goes = fault->op == NAND_BUSY_READ || fault->op == NAND_BUSY_PROGRAM ||
               fault->op == NAND_BUSY_ERASE;
        break;
    default:
        goes = false;
        break;
    }
    if (!goes || fault->first_row > fault->last_row || fault->times == 0) {
        return false;
    }
    for (int i = 0; i < NAND_FAULT_SLOTS; i++) {
        if (faults->slot[i].kind == NAND_FAULT_NONE) {
            faults->slot[i] = *fault;
            return true;
        }
    }
    return false;
}

void nand_fault_clear(NandFaults *faults)
{
    memset(faults->slot, 0, sizeof(faults->slot));
}

/*
 * The fault that fires on this operation over pages first..last, if one does: the first
 * armed one that matches and has no matches left to skip. It is counted, and spent when
 * its firings are used up.
 */
static bool take_fault(Nand *n, NandBusy op, uint32_t first, uint32_t last, NandFault *out)
{
    if (!n->faults) {
        return false;
    }
    for (int i = 0; i < NAND_FAULT_SLOTS; i++) {
        NandFault *f = &n->faults->slot[i];

        if (f->kind == NAND_FAULT_NONE || f->op != op || f->first_row > last || f->last_row < first) {
            continue;
        }
        if (f->skip) {
            f->skip--;
            continue;
        }
        *out = *f;
        n->faults->fired[f->kind]++;
        if (f->times != NAND_FAULT_ALWAYS && --f->times == 0) {
            f->kind = NAND_FAULT_NONE;
        }
        return true;
    }
    return false;
}

/* What the chip does after the part of the operation a fault let it do. */
static void fault_outcome(Nand *n, const NandFault *f, uint64_t now)
{
    switch (f->kind) {
    case NAND_FAULT_FAIL:
        n->fail = true;
        return;
    case NAND_FAULT_STUCK:
        n->busy_until = f->release_ns ? now + f->release_ns : NAND_NEVER;
        return;
    case NAND_FAULT_POWER_CUT:
        n->off = true;
        return;
    default:
        return;
    }
}

uint64_t nand_ready_at(const Nand *n)
{
    return n->busy_until;
}

uint8_t nand_status(const Nand *n, uint64_t now)
{
    uint8_t status = n->write_protected ? 0 : NAND_STATUS_UNPROTECTED;

    if (nand_ready(n, now)) {
        status |= NAND_STATUS_READY | NAND_STATUS_ARRAY_READY;
        if (n->fail) {
            status |= NAND_STATUS_FAIL;
        }
    }
    return status;
}

/* Drop whatever command was in progress. The page register and the output stay. */
static void settle(Nand *n)
{
    n->phase = NAND_PHASE_IDLE;
    n->pending = 0;
    n->address_have = 0;
    n->address_want = 0;
}

static void no_output(Nand *n)
{
    n->out = NAND_OUT_NONE;
    n->out_pos = 0;
    n->resume_out = NAND_OUT_NONE;
    n->resume_pos = 0;
}

void nand_power_on(Nand *n, const NandConfig *config, uint8_t *image)
{
    memset(n, 0, sizeof(*n));
    n->config = config;
    n->image = image;
    memset(n->page, 0xff, sizeof(n->page));
}

/* Take the address cycles of `opcode` next. */
static void want_address(Nand *n, uint8_t opcode, uint8_t cycles)
{
    n->phase = NAND_PHASE_ADDRESS;
    n->pending = opcode;
    n->address_have = 0;
    n->address_want = cycles;
}

static uint32_t column_of(Nand *n, const uint8_t *cycles)
{
    if (cycles[1] & 0xf0) {
        count(n, NAND_COUNT_ADDRESS_RESERVED_BITS);
    }
    return cycles[0] | ((uint32_t)(cycles[1] & 0x0f) << 8);
}

static uint32_t row_of(Nand *n, const uint8_t *cycles)
{
    if (cycles[2] & 0xfe) {
        count(n, NAND_COUNT_ADDRESS_RESERVED_BITS);
    }
    return cycles[0] | ((uint32_t)cycles[1] << 8) | ((uint32_t)(cycles[2] & 0x01) << 16);
}

/* Bring a page of cells into the page register and offer it from `column`. */
static void load_page(Nand *n, uint32_t row, uint32_t column)
{
    memcpy(n->page, cells(n, row), NAND_PAGE_RAW);
    n->row = row;
    n->out = NAND_OUT_PAGE;
    n->out_pos = column;
}

/* The last address cycle of a command has arrived. */
static void address_complete(Nand *n, uint64_t now)
{
    switch (n->pending) {
    case NAND_CMD_READ: {
        uint32_t column = column_of(n, n->address);
        uint32_t row = row_of(n, n->address + 2);

        if (column >= NAND_PAGE_RAW || row >= pages(n)) {
            count(n, NAND_COUNT_ADDRESS_OUT_OF_RANGE);
            settle(n);
            return;
        }
        n->row = row;
        n->column = column;
        n->phase = NAND_PHASE_READ_ARMED;
        return;
    }
    case NAND_CMD_PROGRAM: {
        uint32_t column = column_of(n, n->address);
        uint32_t row = row_of(n, n->address + 2);

        if (column >= NAND_PAGE_RAW || row >= pages(n)) {
            count(n, NAND_COUNT_ADDRESS_OUT_OF_RANGE);
            settle(n);
            return;
        }
        /* bytes never written stay as they are in the cells: programming only clears */
        memset(n->page, 0xff, sizeof(n->page));
        n->row = row;
        n->column = column;
        n->phase = NAND_PHASE_PROGRAM_DATA;
        n->cache_valid = false;
        no_output(n);
        return;
    }
    case NAND_CMD_RANDOM_IN: {
        uint32_t column = column_of(n, n->address);

        if (column >= NAND_PAGE_RAW) {
            count(n, NAND_COUNT_ADDRESS_OUT_OF_RANGE);
        } else {
            n->column = column;
        }
        n->phase = NAND_PHASE_PROGRAM_DATA;
        return;
    }
    case NAND_CMD_RANDOM_OUT: {
        uint32_t column = column_of(n, n->address);

        /* the new column takes effect at the confirm; an invalid one is dropped there */
        n->column = column;
        n->phase = NAND_PHASE_READ_ARMED;
        return;
    }
    case NAND_CMD_ERASE: {
        uint32_t row = row_of(n, n->address);

        if (row >= pages(n)) {
            count(n, NAND_COUNT_ADDRESS_OUT_OF_RANGE);
            settle(n);
            return;
        }
        n->row = row;
        n->phase = NAND_PHASE_ERASE_ARMED;
        return;
    }
    case NAND_CMD_READ_ID:
        settle(n);
        n->resume_out = NAND_OUT_NONE;
        switch (n->address[0]) {
        case 0x00:
            n->out = NAND_OUT_ID;
            n->out_pos = 0;
            return;
        case 0x20:
            n->out = NAND_OUT_ONFI_SIGNATURE;
            n->out_pos = 0;
            return;
        default:
            /* ONFI: only 00h and 20h are valid */
            count(n, NAND_COUNT_ADDRESS_OUT_OF_RANGE);
            no_output(n);
            return;
        }
    case NAND_CMD_PARAM_PAGE:
        settle(n);
        n->resume_out = NAND_OUT_NONE;
        if (n->address[0] != 0x00) {
            count(n, NAND_COUNT_ADDRESS_OUT_OF_RANGE);
            no_output(n);
            return;
        }
        n->out = NAND_OUT_PARAM;
        n->out_pos = 0;
        n->cache_valid = false;
        busy(n, NAND_BUSY_READ, now);
        return;
    case NAND_CMD_GET_FEATURE:
        settle(n);
        n->resume_out = NAND_OUT_NONE;
        memset(n->feature, 0, sizeof(n->feature));
        if (n->address[0] == 0x90) {
            n->feature[0] = n->array_mode;
        } else {
            /* A0h with the protection pin low, and every reserved address */
            count(n, NAND_COUNT_FEATURE_UNDEFINED);
        }
        n->out = NAND_OUT_FEATURE;
        n->out_pos = 0;
        busy(n, NAND_BUSY_FEATURE, now);
        return;
    case NAND_CMD_SET_FEATURE:
        n->feature_address = n->address[0];
        n->feature_have = 0;
        n->phase = NAND_PHASE_FEATURE_DATA;
        no_output(n);
        return;
    default:
        settle(n);
        return;
    }
}

/* The fourth parameter byte of a set feature has arrived. */
static void set_feature(Nand *n, uint64_t now)
{
    settle(n);
    /* the one setting this model has: normal array operation */
    if (n->feature_address == 0x90 && n->feature[0] == 0x00) {
        n->array_mode = 0x00;
    } else {
        count(n, NAND_COUNT_FEATURE_UNDEFINED);
    }
    busy(n, NAND_BUSY_FEATURE, now);
}

static void program(Nand *n, uint64_t now)
{
    uint32_t block = n->row / NAND_PAGES_PER_BLOCK;
    uint8_t in_block = (uint8_t)(n->row % NAND_PAGES_PER_BLOCK);
    uint8_t *to = cells(n, n->row);
    uint32_t bytes = NAND_PAGE_RAW;
    NandFault fault;
    bool hit;

    if (in_block + 1 < n->programmed_to[block]) {
        count(n, NAND_COUNT_PROGRAM_OUT_OF_ORDER);
    } else {
        n->programmed_to[block] = in_block + 1;
    }
    if (n->programs[n->row] >= NAND_PARTIAL_PROGRAMS) {
        count(n, NAND_COUNT_PROGRAM_OVER_LIMIT);
    } else {
        n->programs[n->row]++;
    }
    hit = take_fault(n, NAND_BUSY_PROGRAM, n->row, n->row, &fault);
    if (hit && fault.keep < bytes) {
        bytes = fault.keep;
    }
    for (uint32_t i = 0; i < bytes; i++) {
        to[i] &= n->page[i];
    }
    n->fail = false;
    busy(n, NAND_BUSY_PROGRAM, now);
    if (hit) {
        fault_outcome(n, &fault, now);
    }
}

static void erase(Nand *n, uint64_t now)
{
    uint32_t block = n->row / NAND_PAGES_PER_BLOCK;
    uint32_t first = block * NAND_PAGES_PER_BLOCK;
    uint32_t erased = NAND_PAGES_PER_BLOCK;
    NandFault fault;
    bool hit = take_fault(n, NAND_BUSY_ERASE, first, first + NAND_PAGES_PER_BLOCK - 1, &fault);

    if (hit && fault.keep < erased) {
        erased = fault.keep;
    }
    memset(cells(n, first), 0xff, (size_t)erased * NAND_PAGE_RAW);
    memset(&n->programs[first], 0, erased);
    if (erased == NAND_PAGES_PER_BLOCK) {
        n->programmed_to[block] = 0;
    }
    n->fail = false;
    busy(n, NAND_BUSY_ERASE, now);
    if (hit) {
        fault_outcome(n, &fault, now);
    }
}

/* A page has been brought into the page register: the one read fault, a chip that hangs. */
static void read_fault(Nand *n, uint32_t row, uint64_t now)
{
    NandFault fault;

    if (take_fault(n, NAND_BUSY_READ, row, row, &fault)) {
        fault_outcome(n, &fault, now);
    }
}

void nand_command(Nand *n, uint8_t opcode, uint64_t now)
{
    if (n->off) {
        count(n, NAND_COUNT_POWERED_OFF);
        return;
    }
    if (!n->seen_command) {
        n->seen_command = true;
        if (opcode != NAND_CMD_RESET) {
            count(n, NAND_COUNT_NO_RESET_AFTER_POWER_ON);
        }
    }
    if (!nand_ready(n, now) && opcode != NAND_CMD_STATUS && opcode != NAND_CMD_RESET) {
        count(n, NAND_COUNT_COMMAND_WHILE_BUSY);
        return;
    }

    switch (opcode) {
    case NAND_CMD_RESET:
        settle(n);
        no_output(n);
        n->status_mode = false;
        n->cache_valid = false;
        n->fail = false;
        busy(n, NAND_BUSY_RESET, now);
        return;

    case NAND_CMD_STATUS:
        /* keeps whatever was being output, for a bare read command to return to */
        if (!n->status_mode) {
            n->resume_out = n->out;
            n->resume_pos = n->out_pos;
        }
        n->status_mode = true;
        return;

    case NAND_CMD_READ:
        /* its address may never come: after a status read it means "back to the data" */
        n->status_mode = false;
        want_address(n, NAND_CMD_READ, 5);
        return;

    case NAND_CMD_READ_CONFIRM:
        n->status_mode = false;
        if (n->phase != NAND_PHASE_READ_ARMED || n->pending != NAND_CMD_READ) {
            count(n, NAND_COUNT_OUT_OF_SEQUENCE);
            settle(n);
            return;
        }
        settle(n);
        load_page(n, n->row, n->column);
        n->resume_out = NAND_OUT_NONE;
        n->cache_row = n->row;
        n->cache_valid = true;
        busy(n, NAND_BUSY_READ, now);
        read_fault(n, n->row, now);
        return;

    case NAND_CMD_CACHE_READ:
    case NAND_CMD_CACHE_READ_END:
        n->status_mode = false;
        settle(n);
        if (!n->cache_valid) {
            count(n, NAND_COUNT_OUT_OF_SEQUENCE);
            return;
        }
        if (n->cache_row >= pages(n)) {
            /* ONFI: not to be issued after the last page */
            count(n, NAND_COUNT_ADDRESS_OUT_OF_RANGE);
            n->cache_valid = false;
            return;
        }
        load_page(n, n->cache_row, 0);
        n->resume_out = NAND_OUT_NONE;
        n->cache_row++;
        if (opcode == NAND_CMD_CACHE_READ_END) {
            n->cache_valid = false;
        }
        busy(n, NAND_BUSY_CACHE_READ, now);
        read_fault(n, n->row, now);
        return;

    case NAND_CMD_RANDOM_OUT:
        n->status_mode = false;
        if (n->out != NAND_OUT_PAGE && n->out != NAND_OUT_PARAM) {
            count(n, NAND_COUNT_OUT_OF_SEQUENCE);
            settle(n);
            return;
        }
        want_address(n, NAND_CMD_RANDOM_OUT, 2);
        return;

    case NAND_CMD_RANDOM_OUT_CONFIRM:
        if (n->phase != NAND_PHASE_READ_ARMED || n->pending != NAND_CMD_RANDOM_OUT) {
            count(n, NAND_COUNT_OUT_OF_SEQUENCE);
            settle(n);
            return;
        }
        settle(n);
        if (n->column >= (n->out == NAND_OUT_PARAM ? NAND_PARAM_PAGE * NAND_PARAM_COPIES
                                                   : NAND_PAGE_RAW)) {
            count(n, NAND_COUNT_ADDRESS_OUT_OF_RANGE);
            return;
        }
        n->out_pos = n->column;
        return;

    case NAND_CMD_READ_ID:
    case NAND_CMD_PARAM_PAGE:
    case NAND_CMD_GET_FEATURE:
    case NAND_CMD_SET_FEATURE:
        n->status_mode = false;
        n->cache_valid = false;
        want_address(n, opcode, 1);
        return;

    case NAND_CMD_PROGRAM:
        n->status_mode = false;
        if (n->write_protected) {
            count(n, NAND_COUNT_WRITE_PROTECTED);
            settle(n);
            return;
        }
        want_address(n, NAND_CMD_PROGRAM, 5);
        return;

    case NAND_CMD_RANDOM_IN:
        if (n->phase != NAND_PHASE_PROGRAM_DATA) {
            count(n, NAND_COUNT_OUT_OF_SEQUENCE);
            settle(n);
            return;
        }
        want_address(n, NAND_CMD_RANDOM_IN, 2);
        return;

    case NAND_CMD_PROGRAM_CONFIRM:
        n->status_mode = false;
        if (n->phase != NAND_PHASE_PROGRAM_DATA) {
            count(n, NAND_COUNT_OUT_OF_SEQUENCE);
            settle(n);
            return;
        }
        settle(n);
        program(n, now);
        return;

    case NAND_CMD_ERASE:
        n->status_mode = false;
        if (n->write_protected) {
            count(n, NAND_COUNT_WRITE_PROTECTED);
            settle(n);
            return;
        }
        want_address(n, NAND_CMD_ERASE, 3);
        return;

    case NAND_CMD_ERASE_CONFIRM:
        n->status_mode = false;
        if (n->phase != NAND_PHASE_ERASE_ARMED) {
            count(n, NAND_COUNT_OUT_OF_SEQUENCE);
            settle(n);
            return;
        }
        settle(n);
        n->cache_valid = false;
        no_output(n);
        erase(n, now);
        return;

    /* in the datasheet's command table, not in this model */
    case 0x11: /* two-plane program, first plane */
    case 0x15: /* cache program */
    case 0x78: /* status enhanced */
    case 0x7a: /* block protection status */
    case 0x81: /* two-plane program, second plane, traditional form */
    case 0xd1: /* two-plane erase, first plane */
    case 0xed: /* unique ID */
        count(n, NAND_COUNT_UNIMPLEMENTED_COMMAND);
        n->last_refused = opcode;
        settle(n);
        return;

    default:
        count(n, NAND_COUNT_UNKNOWN_COMMAND);
        n->last_refused = opcode;
        settle(n);
        return;
    }
}

void nand_address(Nand *n, uint8_t value, uint64_t now)
{
    if (n->off) {
        count(n, NAND_COUNT_POWERED_OFF);
        return;
    }
    if (n->phase != NAND_PHASE_ADDRESS || !nand_ready(n, now)) {
        count(n, NAND_COUNT_STRAY_ADDRESS);
        return;
    }
    n->address[n->address_have++] = value;
    if (n->address_have == n->address_want) {
        address_complete(n, now);
    }
}

void nand_data_in(Nand *n, uint8_t value, uint64_t now)
{
    if (n->off) {
        count(n, NAND_COUNT_POWERED_OFF);
        return;
    }
    if (n->phase == NAND_PHASE_FEATURE_DATA && nand_ready(n, now)) {
        n->feature[n->feature_have++] = value;
        if (n->feature_have == sizeof(n->feature)) {
            set_feature(n, now);
        }
        return;
    }
    if (n->phase != NAND_PHASE_PROGRAM_DATA || !nand_ready(n, now)) {
        count(n, NAND_COUNT_STRAY_WRITE);
        return;
    }
    if (n->column >= NAND_PAGE_RAW) {
        count(n, NAND_COUNT_WRITE_PAST_END);
        return;
    }
    n->page[n->column++] = value;
}

uint8_t nand_data_out(Nand *n, uint64_t now)
{
    const uint8_t *from;
    uint32_t length;

    if (n->off) {
        count(n, NAND_COUNT_POWERED_OFF);
        return 0xff;
    }
    if (n->status_mode) {
        return nand_status(n, now);
    }
    /* a read command with no address after a status read: back to the data */
    if (n->phase == NAND_PHASE_ADDRESS && n->pending == NAND_CMD_READ && n->address_have == 0 &&
        n->resume_out != NAND_OUT_NONE) {
        settle(n);
        n->out = n->resume_out;
        n->out_pos = n->resume_pos;
        n->resume_out = NAND_OUT_NONE;
    }
    if (!nand_ready(n, now)) {
        count(n, NAND_COUNT_STRAY_READ);
        return 0xff;
    }

    switch (n->out) {
    case NAND_OUT_NONE:
        count(n, NAND_COUNT_STRAY_READ);
        return 0xff;
    case NAND_OUT_PAGE:
        from = n->page;
        length = NAND_PAGE_RAW;
        break;
    case NAND_OUT_ID:
        from = n->config->id;
        length = n->config->id_len;
        break;
    case NAND_OUT_ONFI_SIGNATURE:
        from = onfi_signature;
        length = sizeof(onfi_signature);
        break;
    case NAND_OUT_FEATURE:
        from = n->feature;
        length = sizeof(n->feature);
        break;
    case NAND_OUT_PARAM:
        if (n->out_pos >= NAND_PARAM_PAGE * NAND_PARAM_COPIES) {
            count(n, NAND_COUNT_READ_PAST_END);
            return 0xff;
        }
        return n->config->param[n->out_pos++ % NAND_PARAM_PAGE];
    default:
        return 0xff;
    }
    if (n->out_pos >= length) {
        count(n, NAND_COUNT_READ_PAST_END);
        return 0xff;
    }
    return from[n->out_pos++];
}
