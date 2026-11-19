/*
 * The i.MX6's fuse controller: see ocotp.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "ocotp.h"

const char *const ocotp_count_name[OCOTP_COUNT_KINDS] = {
    [OCOTP_COUNT_NO_REGISTER] = "no-register",
    [OCOTP_COUNT_READ_ONLY] = "read-only",
    [OCOTP_COUNT_WRITE_WITHOUT_UNLOCK] = "write-without-unlock",
    [OCOTP_COUNT_LOCKED] = "locked",
    [OCOTP_COUNT_WHILE_ERROR] = "while-error",
    [OCOTP_COUNT_PROGRAMMED] = "programmed",
    [OCOTP_COUNT_RELOADED] = "reloaded",
};

static void count(Ocotp *o, OcotpCount kind)
{
    o->count[kind]++;
}

/*
 * What the LOCK word forbids for a fuse word. Each row is a range of words and where its
 * field is in LOCK: a two-bit field has "program blocked" in its low bit and "shadow write
 * blocked" in its high bit; a one-bit field blocks both, and for the SJC response a read
 * as well. (Reference manual 46.5.9; digest section 3.1.)
 */
typedef struct OcotpLock {
    uint8_t first, last;
    uint8_t shift;
    bool one_bit;
    bool read_too;
} OcotpLock;

static const OcotpLock lock_table[] = {
    { 0x01, 0x04, 0, false, false },  /* TESTER */
    { 0x05, 0x07, 2, false, false },  /* BOOT_CFG */
    { 0x08, 0x0c, 4, false, false },  /* MEM_TRIM */
    { 0x20, 0x21, 6, true, true },    /* SJC_RESP */
    { 0x22, 0x23, 8, false, false },  /* MAC_ADDR */
    { 0x26, 0x26, 10, false, false }, /* GP1 */
    { 0x27, 0x27, 12, false, false }, /* GP2 */
    { 0x18, 0x1f, 14, true, false },  /* SRK */
    { 0x0d, 0x0f, 18, false, false }, /* ANALOG */
    { 0x2d, 0x2d, 22, true, false },  /* MISC_CONF */
};

typedef enum OcotpAccess {
    OCOTP_ACCESS_PROGRAM,
    OCOTP_ACCESS_SHADOW_WRITE,
    OCOTP_ACCESS_READ,
} OcotpAccess;

static bool locked(const Ocotp *o, unsigned word, OcotpAccess access)
{
    uint32_t lock = o->shadow[OCOTP_WORD_LOCK];

    if (word == OCOTP_WORD_LOCK) {
        /* the LOCK shadow is always read-only; its fuses can be programmed */
        return access == OCOTP_ACCESS_SHADOW_WRITE;
    }
    for (size_t i = 0; i < sizeof(lock_table) / sizeof(lock_table[0]); i++) {
        const OcotpLock *l = &lock_table[i];

        if (word < l->first || word > l->last) {
            continue;
        }
        if (l->one_bit) {
            return (lock >> l->shift & 1) && (access != OCOTP_ACCESS_READ || l->read_too);
        }
        switch (access) {
        case OCOTP_ACCESS_PROGRAM:
            return lock >> l->shift & 1;
        case OCOTP_ACCESS_SHADOW_WRITE:
            return lock >> (l->shift + 1) & 1;
        case OCOTP_ACCESS_READ:
            return false;
        }
    }
    return false;
}

static void refuse_locked(Ocotp *o)
{
    o->ctrl |= OCOTP_CTRL_ERROR;
    count(o, OCOTP_COUNT_LOCKED);
}

static void load_shadows(Ocotp *o)
{
    memcpy(o->shadow, o->fuse, sizeof(o->shadow));
}

void ocotp_reset(Ocotp *o)
{
    o->ctrl = 0;
    o->timing = OCOTP_TIMING_RESET;
    o->read_ctrl_data = 0;
    o->scs &= OCOTP_SCS_LOCK;
    load_shadows(o);
}

void ocotp_power_on(Ocotp *o, const uint32_t fuse[OCOTP_WORDS])
{
    memset(o, 0, sizeof(*o));
    memcpy(o->fuse, fuse, sizeof(o->fuse));
    ocotp_reset(o);
}

/* A write of `value` to CTRL after the set, clear or toggle alias has been applied. */
static void write_ctrl(Ocotp *o, uint32_t next, uint32_t written, unsigned alias)
{
    uint32_t error = o->ctrl & OCOTP_CTRL_ERROR;

    /* ERROR is set by the controller alone and cleared only through the clear alias */
    if (alias == 0x8 && (written & OCOTP_CTRL_ERROR)) {
        error = 0;
    }
    o->ctrl = (next & (OCOTP_CTRL_ADDR | OCOTP_CTRL_WR_UNLOCK)) | error;
    if (next & OCOTP_CTRL_RELOAD_SHADOWS) {
        if (error) {
            count(o, OCOTP_COUNT_WHILE_ERROR);
        }
        /* done at once: the bit and BUSY read clear at the first poll */
        load_shadows(o);
        count(o, OCOTP_COUNT_RELOADED);
    }
}

static void program(Ocotp *o, uint32_t value)
{
    unsigned word = o->ctrl & OCOTP_CTRL_ADDR;

    if ((o->ctrl & OCOTP_CTRL_WR_UNLOCK) != OCOTP_CTRL_WR_UNLOCK_KEY) {
        count(o, OCOTP_COUNT_WRITE_WITHOUT_UNLOCK);
        return;
    }
    if (o->ctrl & OCOTP_CTRL_ERROR) {
        count(o, OCOTP_COUNT_WHILE_ERROR);
    }
    /* the key allows one write, whatever becomes of it */
    o->ctrl &= ~OCOTP_CTRL_WR_UNLOCK;
    if (locked(o, word, OCOTP_ACCESS_PROGRAM)) {
        refuse_locked(o);
        return;
    }
    /* a one programs a fuse; a zero leaves it. The shadow keeps its value until a reload */
    o->fuse[word] |= value;
    count(o, OCOTP_COUNT_PROGRAMMED);
}

static void read_fuse(Ocotp *o)
{
    unsigned word = o->ctrl & OCOTP_CTRL_ADDR;

    if (o->ctrl & OCOTP_CTRL_ERROR) {
        count(o, OCOTP_COUNT_WHILE_ERROR);
    }
    if (locked(o, word, OCOTP_ACCESS_READ)) {
        o->read_ctrl_data = OCOTP_LOCKED_DATA;
        refuse_locked(o);
        return;
    }
    o->read_ctrl_data = o->fuse[word];
}

static bool shadow_at(uint32_t offset, unsigned *word)
{
    if (offset < OCOTP_SHADOW || offset >= OCOTP_SHADOW + OCOTP_SHADOW_STRIDE * OCOTP_WORDS ||
        (offset - OCOTP_SHADOW) % OCOTP_SHADOW_STRIDE) {
        return false;
    }
    *word = (offset - OCOTP_SHADOW) / OCOTP_SHADOW_STRIDE;
    return true;
}

uint32_t ocotp_read(Ocotp *o, uint32_t offset)
{
    unsigned word;

    if (shadow_at(offset, &word)) {
        if (locked(o, word, OCOTP_ACCESS_READ)) {
            refuse_locked(o);
            return OCOTP_LOCKED_DATA;
        }
        return o->shadow[word];
    }
    switch (offset) {
    case OCOTP_CTRL:
        return o->ctrl;
    case OCOTP_TIMING:
        return o->timing;
    case OCOTP_DATA:
        /* shifted out to zero by the time a write has ended */
        return 0;
    case OCOTP_READ_CTRL:
        return 0;
    case OCOTP_READ_FUSE_DATA:
        return o->read_ctrl_data;
    case OCOTP_SW_STICKY:
        return o->sw_sticky;
    case OCOTP_SCS:
        return o->scs;
    case OCOTP_VERSION:
        return OCOTP_VERSION_VALUE;
    default:
        /* the aliases are write-only addresses in every client; a read of one is not a
         * register read the manual defines */
        count(o, OCOTP_COUNT_NO_REGISTER);
        return 0;
    }
}

void ocotp_write(Ocotp *o, uint32_t offset, uint32_t value)
{
    uint32_t base = offset & ~0xfu;
    unsigned alias = offset & 0xf;
    unsigned word;
    uint32_t now, next;

    if (shadow_at(offset, &word)) {
        if (locked(o, word, OCOTP_ACCESS_SHADOW_WRITE)) {
            refuse_locked(o);
            return;
        }
        o->shadow[word] = value;
        return;
    }
    if (alias & 3 || (alias && base != OCOTP_CTRL && base != OCOTP_SCS)) {
        count(o, OCOTP_COUNT_NO_REGISTER);
        return;
    }
    now = base == OCOTP_CTRL ? o->ctrl : o->scs;
    next = alias == 0x4 ? now | value : alias == 0x8 ? now & ~value : alias == 0xc ? now ^ value : value;
    switch (base) {
    case OCOTP_CTRL:
        write_ctrl(o, next, value, alias);
        return;
    case OCOTP_TIMING:
        o->timing = value & OCOTP_TIMING_MASK;
        return;
    case OCOTP_DATA:
        program(o, value);
        return;
    case OCOTP_READ_CTRL:
        if (value & OCOTP_READ_CTRL_READ_FUSE) {
            read_fuse(o);
        }
        return;
    case OCOTP_READ_FUSE_DATA:
        o->read_ctrl_data = value;
        return;
    case OCOTP_SW_STICKY:
        /* once set, set until power-on reset */
        o->sw_sticky |= value & OCOTP_SW_STICKY_MASK;
        return;
    case OCOTP_SCS:
        if (o->scs & OCOTP_SCS_LOCK) {
            count(o, OCOTP_COUNT_READ_ONLY);
            return;
        }
        o->scs = next;
        return;
    case OCOTP_VERSION:
        count(o, OCOTP_COUNT_READ_ONLY);
        return;
    default:
        count(o, OCOTP_COUNT_NO_REGISTER);
        return;
    }
}
