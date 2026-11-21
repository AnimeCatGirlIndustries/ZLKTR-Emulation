/*
 * The deck's sound path inside the SoC: sound.h.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "sound.h"

const char *const sound_count_name[SOUND_COUNT_KINDS] = {
    [SOUND_COUNT_NO_REGISTER] = "no-register",
    [SOUND_COUNT_UNDERRUNS] = "underruns",
    [SOUND_COUNT_OVERRUNS] = "overruns",
    [SOUND_COUNT_BURSTS] = "bursts",
    [SOUND_COUNT_PERIODS] = "periods",
    [SOUND_COUNT_STALLS] = "stalls",
    [SOUND_COUNT_CONTEXTS] = "contexts",
    [SOUND_COUNT_REFUSED] = "refused",
};

static const uint32_t ssi_address[SOUND_LINKS] = { SOUND_SSI1_ADDR, SOUND_SSI2_ADDR };
/* each SSI's audio mux port, and the port of the DSP's link it must point at */
static const unsigned ssi_port[SOUND_LINKS] = { 0, 1 };
static const unsigned link_port[SOUND_LINKS] = { 2, 4 };
static const unsigned tx_event[SOUND_LINKS] = { SDMA_EVENT_SSI1_TX, SDMA_EVENT_SSI2_TX };
static const unsigned rx_event[SOUND_LINKS] = { SDMA_EVENT_SSI1_RX, SDMA_EVENT_SSI2_RX };

static void sound_serve(Sound *s);

static void sound_heard(Sound *s, unsigned kind, unsigned link, uint32_t left, uint32_t right, unsigned flags)
{
    if (s->memory.heard) {
        s->memory.heard(s->memory.opaque, kind, link, s->clock, left, right, flags);
    }
}

/* ---- guest memory ---- */

static bool mem_read32(Sound *s, uint32_t address, uint32_t *value)
{
    uint8_t b[4];

    if (!s->memory.read(s->memory.opaque, address, b, 4)) {
        s->count[SOUND_COUNT_REFUSED]++;
        return false;
    }
    *value = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
    return true;
}

static bool mem_write32(Sound *s, uint32_t address, uint32_t value)
{
    uint8_t b[4] = { value, value >> 8, value >> 16, value >> 24 };

    if (!s->memory.write(s->memory.opaque, address, b, 4)) {
        s->count[SOUND_COUNT_REFUSED]++;
        return false;
    }
    return true;
}

/* ---- the SSIs ---- */

static void ssi_reset(Ssi *ssi)
{
    memset(ssi, 0, sizeof(*ssi));
    /* as the unit's read before the driver's first write (the contract's probe table) */
    ssi->sier = 0x3003;
    ssi->stcr = 0x200;
    ssi->srcr = 0x200;
    ssi->stccr = 0x40000;
    ssi->srccr = 0x40000;
}

/* S2: the transmit request: DMA enable, FIFO 0, SSIEN, and room for a burst: TE or not. */
static bool ssi_wants_tx(const Ssi *ssi)
{
    return (ssi->sier & SSI_SIER_TDMAE) && (ssi->stcr & SSI_XCR_FIFO0) && (ssi->scr & SSI_SCR_SSIEN) &&
           ssi->tx_count + SSI_BURST_WORDS <= SSI_FIFO_DEPTH;
}

/* S4: the receive request: DMA enable, FIFO 0, and a burst held. */
static bool ssi_wants_rx(const Ssi *ssi)
{
    return (ssi->sier & SSI_SIER_RDMAE) && (ssi->srcr & SSI_XCR_FIFO0) && ssi->rx_count >= SSI_BURST_WORDS;
}

static void ssi_push_tx(Ssi *ssi, uint32_t word)
{
    if (ssi->tx_count < SSI_FIFO_DEPTH) {
        ssi->tx[ssi->tx_count++] = word;
    }
}

static uint32_t ssi_pop(uint32_t *fifo, uint32_t *count)
{
    uint32_t word = fifo[0];

    memmove(fifo, fifo + 1, (SSI_FIFO_DEPTH - 1) * sizeof(*fifo));
    (*count)--;
    return word;
}

/* The SSI's registers the driver never touches: the second FIFO's and the AC97 ones. They
 * are registers of the part, so a reader of the whole block (the kernel's debug view of it)
 * is no stray access: they read zero and take nothing. */
static bool ssi_is_unused_register(uint32_t offset)
{
    switch (offset & ~3u) {
    case 0x04: /* STX1 */
    case 0x0c: /* SRX1 */
    case 0x38: /* SACNT */
    case 0x3c: /* SACADD */
    case 0x40: /* SACDAT */
    case 0x44: /* SATAG */
    case 0x50: /* SACCST */
    case 0x54: /* SACCEN */
    case 0x58: /* SACCDIS */
        return true;
    default:
        return false;
    }
}

uint32_t sound_ssi_read(Sound *s, unsigned n, uint32_t offset)
{
    Ssi *ssi = &s->ssi[n];

    switch (offset & ~3u) {
    case SSI_STX0:
        return 0;
    case SSI_SRX0:
        if (ssi->rx_count) {
            uint32_t word = ssi_pop(ssi->rx, &ssi->rx_count);

            sound_serve(s);
            return word;
        }
        return 0;
    case SSI_SCR:
        return ssi->scr;
    case SSI_SISR:
        /* the underrun and overrun flags; the driver reads them in its interrupt handler
         * only, and the line never rises (S7) */
        return ssi->sisr;
    case SSI_SIER:
        return ssi->sier;
    case SSI_STCR:
        return ssi->stcr;
    case SSI_SRCR:
        return ssi->srcr;
    case SSI_STCCR:
        return ssi->stccr;
    case SSI_SRCCR:
        return ssi->srccr;
    case SSI_SFCSR:
        /* the watermarks as written; FIFO 0's two counts live */
        return ssi->watermarks | ssi->tx_count << 8 | ssi->rx_count << 12;
    case SSI_STR:
        return ssi->str;
    case SSI_SOR:
        /* the clear bits read back zero */
        return ssi->sor & ~(SSI_SOR_TX_CLR | SSI_SOR_RX_CLR);
    case SSI_STMSK:
        return ssi->stmsk;
    case SSI_SRMSK:
        return ssi->srmsk;
    default:
        if (!ssi_is_unused_register(offset)) {
            s->count[SOUND_COUNT_NO_REGISTER]++;
        }
        return 0;
    }
}

void sound_ssi_write(Sound *s, unsigned n, uint32_t offset, uint32_t value)
{
    Ssi *ssi = &s->ssi[n];

    switch (offset & ~3u) {
    case SSI_STX0:
        ssi_push_tx(ssi, value);
        break;
    case SSI_SRX0:
        break;
    case SSI_SISR:
        ssi->sisr &= ~(value & SSI_SISR_CLEARED_BY_ONES);
        break;
    case SSI_SCR: {
        bool tx = (ssi->scr & SSI_SCR_SSIEN) && (ssi->scr & SSI_SCR_TE);
        bool rx = (ssi->scr & SSI_SCR_SSIEN) && (ssi->scr & SSI_SCR_RE);
        bool tx_now = (value & SSI_SCR_SSIEN) && (value & SSI_SCR_TE);
        bool rx_now = (value & SSI_SCR_SSIEN) && (value & SSI_SCR_RE);

        ssi->scr = value;
        if (tx != tx_now) {
            ssi->tx_since = s->clock;
            if (!tx_now) {
                /* a transmitter that is off sends nothing: the link idles at zero, and that
                 * is what the far end mixes into the record input, not its last frame */
                ssi->sent[0] = ssi->sent[1] = 0;
            }
            sound_heard(s, tx_now ? SOUND_HEARD_TX_ON : SOUND_HEARD_TX_OFF, n, 0, 0, 0);
        }
        if (rx != rx_now) {
            ssi->rx_since = s->clock;
            sound_heard(s, rx_now ? SOUND_HEARD_RX_ON : SOUND_HEARD_RX_OFF, n, 0, 0, 0);
        }
        break;
    }
    case SSI_SIER:
        ssi->sier = value;
        break;
    case SSI_STCR:
        ssi->stcr = value;
        break;
    case SSI_SRCR:
        ssi->srcr = value;
        break;
    case SSI_STCCR:
        ssi->stccr = value;
        break;
    case SSI_SRCCR:
        ssi->srccr = value;
        break;
    case SSI_SFCSR:
        ssi->watermarks = value & SSI_SFCSR_WATERMARKS;
        break;
    case SSI_STR:
        ssi->str = value;
        break;
    case SSI_SOR:
        if (value & SSI_SOR_TX_CLR) {
            ssi->tx_count = 0;
        }
        if (value & SSI_SOR_RX_CLR) {
            ssi->rx_count = 0;
        }
        ssi->sor = value;
        break;
    case SSI_STMSK:
        ssi->stmsk = value;
        break;
    case SSI_SRMSK:
        ssi->srmsk = value;
        break;
    default:
        if (!ssi_is_unused_register(offset)) {
            s->count[SOUND_COUNT_NO_REGISTER]++;
        }
        return;
    }
    /* S2, S3: a request that the write makes is served before the next read */
    sound_serve(s);
}

/* ---- the audio mux ---- */

uint32_t sound_audmux_read(Sound *s, uint32_t offset)
{
    unsigned port = offset / 8;

    if (port >= AUDMUX_PORTS) {
        s->count[SOUND_COUNT_NO_REGISTER]++;
        return 0;
    }
    return offset & 4 ? s->pdcr[port] : s->ptcr[port];
}

void sound_audmux_write(Sound *s, uint32_t offset, uint32_t value)
{
    unsigned port = offset / 8;

    if (port >= AUDMUX_PORTS) {
        s->count[SOUND_COUNT_NO_REGISTER]++;
        return;
    }
    if (offset & 4) {
        s->pdcr[port] = value;
    } else {
        s->ptcr[port] = value;
    }
}

/* An SSI's port takes its frame clock, its bit clock and its data from the link's port:
 * the two clocks' directions out to the SSI and both selects naming the link's port. */
bool sound_routed(const Sound *s, unsigned n)
{
    uint32_t ptcr = s->ptcr[ssi_port[n]], pdcr = s->pdcr[ssi_port[n]];
    unsigned peer = link_port[n];

    return (ptcr >> 31 & 1) && (ptcr >> 27 & 0xf) == peer && (ptcr >> 26 & 1) && (ptcr >> 22 & 0xf) == peer &&
           (pdcr >> 13 & 7) == peer;
}

/* ---- SDMA ---- */

/* A channel 0 command: the one the driver gives is a context load (the descriptor's command
 * 1): 32 words from the buffer it names are the context of the channel its third word names. */
static void sdma_command(Sound *s)
{
    uint32_t bd, word0, buffer, where, context[32];
    unsigned channel;

    if (!mem_read32(s, s->c0ptr, &bd) || !mem_read32(s, bd, &word0) || !mem_read32(s, bd + 4, &buffer) ||
        !mem_read32(s, bd + 8, &where)) {
        return;
    }
    channel = (where - 2048) / 32;
    if (word0 >> 24 != 1 || where < 2048 || (where - 2048) % 32 || channel >= SDMA_CHANNELS || channel == 0) {
        s->count[SOUND_COUNT_REFUSED]++;
        return;
    }
    for (unsigned i = 0; i < 32; i++) {
        if (!mem_read32(s, buffer + 4 * i, &context[i])) {
            return;
        }
    }
    s->channel[channel].script = context[0] & 0x3fff;
    s->channel[channel].events = context[2];
    s->channel[channel].fifo = context[8];
    s->channel[channel].burst = context[9];
    s->channel[channel].moved = 0;
    s->channel[channel].loaded = true;
    s->count[SOUND_COUNT_CONTEXTS]++;
    mem_write32(s, bd, word0 & ~SDMA_BD_DONE);
}

/* Which SSI a FIFO register's address is of, and which of its two it is. */
static Ssi *sdma_fifo(Sound *s, uint32_t address, bool *transmit)
{
    for (unsigned n = 0; n < SOUND_LINKS; n++) {
        if (address == ssi_address[n] + SSI_STX0 || address == ssi_address[n] + SSI_SRX0) {
            *transmit = address == ssi_address[n] + SSI_STX0;
            return &s->ssi[n];
        }
    }
    return NULL;
}

/* One request to a channel: one burst between its current descriptor's buffer and the SSI's
 * FIFO (D2), the descriptor finished when its bytes are done (D3), the channel stopped when
 * it meets a descriptor it does not own (D4). False when nothing moved. */
static bool sdma_burst(Sound *s, unsigned n)
{
    SdmaChannel *ch = &s->channel[n];
    uint32_t ccb = s->c0ptr + 16 * n, bd, word0, buffer, count, bytes;
    bool transmit;
    Ssi *ssi = sdma_fifo(s, ch->fifo, &transmit);

    if (!ssi || ch->burst == 0 || ch->burst % 4 ||
        transmit != (ch->script == SDMA_SCRIPT_TO_SSI) ||
        (ch->script != SDMA_SCRIPT_TO_SSI && ch->script != SDMA_SCRIPT_FROM_SSI)) {
        s->count[SOUND_COUNT_REFUSED]++;
        s->statstop &= ~(1u << n);
        return false;
    }
    if (!mem_read32(s, ccb, &bd) || !mem_read32(s, bd, &word0) || !mem_read32(s, bd + 4, &buffer)) {
        s->statstop &= ~(1u << n);
        return false;
    }
    if (!(word0 & SDMA_BD_DONE)) {
        /* not the channel's to use: it stops itself */
        s->statstop &= ~(1u << n);
        s->count[SOUND_COUNT_STALLS]++;
        return false;
    }
    count = word0 & 0xffff;
    bytes = count - ch->moved < ch->burst ? count - ch->moved : ch->burst;
    for (uint32_t at = 0; at + 4 <= bytes; at += 4) {
        uint32_t word;

        if (transmit) {
            if (!mem_read32(s, buffer + ch->moved + at, &word)) {
                break;
            }
            ssi_push_tx(ssi, word);
        } else {
            word = ssi->rx_count ? ssi_pop(ssi->rx, &ssi->rx_count) : 0;
            if (!mem_write32(s, buffer + ch->moved + at, word)) {
                break;
            }
        }
    }
    ch->moved += bytes;
    s->count[SOUND_COUNT_BURSTS]++;
    if (ch->moved >= count) {
        uint32_t next = bd + 12, first;

        /* the descriptor's word first, DONE cleared and the count the bytes moved; then the
         * channel's interrupt bit; then on to the next, the first again after WRAP */
        mem_write32(s, bd, (word0 & ~(SDMA_BD_DONE | 0xffffu)) | (ch->moved & 0xffff));
        s->intr |= 1u << n;
        s->count[SOUND_COUNT_PERIODS]++;
        if ((word0 & SDMA_BD_WRAP) && mem_read32(s, ccb + 4, &first)) {
            next = first;
        }
        mem_write32(s, ccb, next);
        ch->moved = 0;
    }
    return true;
}

/* The channels given an event, running and loaded: each takes the request. */
static bool sdma_event(Sound *s, unsigned event)
{
    bool moved = false;

    for (unsigned n = 1; n < SDMA_CHANNELS; n++) {
        if ((s->chnenbl[event] & 1u << n) && (s->statstop & 1u << n) && s->channel[n].loaded) {
            moved |= sdma_burst(s, n);
        }
    }
    return moved;
}

/* Every request standing is served until none stands or none can be. */
static void sound_serve(Sound *s)
{
    bool moved;

    do {
        moved = false;
        for (unsigned n = 0; n < SOUND_LINKS; n++) {
            if (ssi_wants_tx(&s->ssi[n])) {
                moved |= sdma_event(s, tx_event[n]);
            }
            if (ssi_wants_rx(&s->ssi[n])) {
                moved |= sdma_event(s, rx_event[n]);
            }
        }
    } while (moved);
}

uint32_t sound_sdma_read(Sound *s, uint32_t offset)
{
    offset &= ~3u;
    switch (offset) {
    case SDMA_H_C0PTR:
        return s->c0ptr;
    case SDMA_H_INTR:
        return s->intr;
    case SDMA_H_STATSTOP:
    case SDMA_H_START:
        return s->statstop;
    case SDMA_H_EVTOVR:
        return s->evtovr;
    case SDMA_H_DSPOVR:
        return s->dspovr;
    case SDMA_H_HOSTOVR:
        return s->hostovr;
    case SDMA_H_CONFIG:
        return s->config;
    case SDMA_CHN0ADDR:
        return s->chn0addr;
    default:
        if (offset >= SDMA_CHNPRI && offset < SDMA_CHNPRI + 4 * SDMA_CHANNELS) {
            return s->chnpri[(offset - SDMA_CHNPRI) / 4];
        }
        if (offset >= SDMA_CHNENBL && offset < SDMA_CHNENBL + 4 * SDMA_EVENTS) {
            return s->chnenbl[(offset - SDMA_CHNENBL) / 4];
        }
        s->count[SOUND_COUNT_NO_REGISTER]++;
        return 0;
    }
}

void sound_sdma_write(Sound *s, uint32_t offset, uint32_t value)
{
    offset &= ~3u;
    switch (offset) {
    case SDMA_H_C0PTR:
        s->c0ptr = value;
        break;
    case SDMA_H_INTR:
        s->intr &= ~value;
        break;
    case SDMA_H_STATSTOP:
        /* a one stops the channel */
        s->statstop &= ~value;
        break;
    case SDMA_H_START:
        s->statstop |= value;
        if (value & 1) {
            /* a channel 0 command is done before the next read */
            sdma_command(s);
            s->statstop &= ~1u;
        }
        for (unsigned n = 1; n < SDMA_CHANNELS; n++) {
            if (value & 1u << n) {
                /* it goes on from the descriptor its control block names, from its start */
                s->channel[n].moved = 0;
            }
        }
        break;
    case SDMA_H_EVTOVR:
        s->evtovr = value;
        break;
    case SDMA_H_DSPOVR:
        s->dspovr = value;
        break;
    case SDMA_H_HOSTOVR:
        s->hostovr = value;
        break;
    case SDMA_H_CONFIG:
        s->config = value;
        break;
    case SDMA_CHN0ADDR:
        s->chn0addr = value;
        break;
    default:
        if (offset >= SDMA_CHNPRI && offset < SDMA_CHNPRI + 4 * SDMA_CHANNELS) {
            s->chnpri[(offset - SDMA_CHNPRI) / 4] = value;
        } else if (offset >= SDMA_CHNENBL && offset < SDMA_CHNENBL + 4 * SDMA_EVENTS) {
            s->chnenbl[(offset - SDMA_CHNENBL) / 4] = value;
        } else {
            s->count[SOUND_COUNT_NO_REGISTER]++;
            return;
        }
        break;
    }
    sound_serve(s);
}

bool sound_sdma_line(const Sound *s)
{
    return s->intr != 0;
}

/* ---- the far end ---- */

/* A 24-bit sample as a number. */
static int32_t sample24(uint32_t word)
{
    return (int32_t)(word << 8) >> 8;
}

/* One frame of a link's clock at its SSI: two words out if it transmits, two in if it
 * receives (S6). */
static void sound_frame(Sound *s, unsigned n)
{
    Ssi *ssi = &s->ssi[n];

    s->frames[n]++;
    if (!(ssi->scr & SSI_SCR_SSIEN)) {
        return;
    }
    if (ssi->scr & SSI_SCR_TE) {
        unsigned missing = 0;

        for (unsigned i = 0; i < 2; i++) {
            if (ssi->tx_count) {
                ssi->sent[i] = ssi_pop(ssi->tx, &ssi->tx_count) & 0xffffff;
            } else {
                ssi->sent[i] = 0;
                missing |= 1u << i;
                ssi->sisr |= SSI_SISR_TUE0;
                s->count[SOUND_COUNT_UNDERRUNS]++;
            }
        }
        sound_heard(s, SOUND_HEARD_SENT, n, ssi->sent[0], ssi->sent[1], missing);
    }
    if (ssi->scr & SSI_SCR_RE) {
        uint32_t words[2];
        unsigned missing = 0;

        for (unsigned i = 0; i < 2; i++) {
            /* the record link: the DSP's mix of what the decks play, here each deck's last
             * frame at half so that the sum cannot overflow, 24 bits with the top byte zero
             * as the unit's captured words are; or a count, for a test of the capture */
            uint32_t word = s->record_ramp ? (s->frames[n] * 2 + i) & 0xffffff
                                           : (uint32_t)(sample24(s->ssi[0].sent[i]) / 2 +
                                                        sample24(s->ssi[1].sent[i]) / 2) & 0xffffff;

            words[i] = word;
            if (ssi->rx_count < SSI_FIFO_DEPTH) {
                ssi->rx[ssi->rx_count++] = word;
            } else {
                missing |= 1u << i;
                ssi->sisr |= SSI_SISR_ROE0;
                s->count[SOUND_COUNT_OVERRUNS]++;
            }
        }
        sound_heard(s, SOUND_HEARD_RECORD, n, words[0], words[1], missing);
    }
}

/* Whether a frame of the far end's clock would move anything at SSI n. */
static bool sound_moves(const Sound *s, unsigned n)
{
    return !s->held[n] && sound_routed(s, n) && (s->ssi[n].scr & SSI_SCR_SSIEN) &&
           (s->ssi[n].scr & (SSI_SCR_TE | SSI_SCR_RE));
}

void sound_frames(Sound *s, uint32_t frames)
{
    /* with no SSI enabled the frames only count: an idle machine's hours cost nothing */
    if (frames > 1 && !sound_moves(s, 0) && !sound_moves(s, 1)) {
        sound_frames(s, 1);
        frames--;
        s->clock += frames;
        for (unsigned n = 0; n < SOUND_LINKS; n++) {
            if (s->clocked[n]) {
                s->frames[n] += frames;
            }
        }
        return;
    }
    for (uint32_t f = 0; f < frames; f++) {
        s->clock++;
        for (unsigned n = 0; n < SOUND_LINKS; n++) {
            /* a held clock, or a port pointed away: nothing moves (F4) */
            bool clocked = !s->held[n] && sound_routed(s, n);

            if (clocked != s->clocked[n]) {
                s->clocked[n] = clocked;
                s->ssi[n].clock_since = s->clock;
                if (!clocked) {
                    /* a link whose clock stands carries nothing */
                    s->ssi[n].sent[0] = s->ssi[n].sent[1] = 0;
                }
                sound_heard(s, clocked ? SOUND_HEARD_CLOCK_ON : SOUND_HEARD_CLOCK_OFF, n, 0, 0, 0);
            }
            if (clocked) {
                sound_frame(s, n);
            }
        }
        sound_serve(s);
    }
}

void sound_tell_state(Sound *s)
{
    for (unsigned n = 0; n < SOUND_LINKS; n++) {
        const Ssi *ssi = &s->ssi[n];

        if (!s->memory.heard) {
            return;
        }
        if ((ssi->scr & SSI_SCR_SSIEN) && (ssi->scr & SSI_SCR_TE)) {
            s->memory.heard(s->memory.opaque, SOUND_HEARD_TX_ON, n, ssi->tx_since, 0, 0, 0);
        }
        if ((ssi->scr & SSI_SCR_SSIEN) && (ssi->scr & SSI_SCR_RE)) {
            s->memory.heard(s->memory.opaque, SOUND_HEARD_RX_ON, n, ssi->rx_since, 0, 0, 0);
        }
        if (!s->clocked[n]) {
            s->memory.heard(s->memory.opaque, SOUND_HEARD_CLOCK_OFF, n, ssi->clock_since, 0, 0, 0);
        }
    }
}

uint32_t sound_frames_until_request(const Sound *s)
{
    uint32_t soonest = 0;

    for (unsigned n = 0; n < SOUND_LINKS; n++) {
        const Ssi *ssi = &s->ssi[n];
        uint32_t frames;

        if (s->held[n] || !sound_routed(s, n) || !(ssi->scr & SSI_SCR_SSIEN)) {
            continue;
        }
        /* two words a frame leave the transmit FIFO until there is room for a burst */
        if ((ssi->scr & SSI_SCR_TE) && (ssi->sier & SSI_SIER_TDMAE) && (ssi->stcr & SSI_XCR_FIFO0)) {
            frames = ssi->tx_count + SSI_BURST_WORDS <= SSI_FIFO_DEPTH ? 1
                     : (ssi->tx_count + SSI_BURST_WORDS - SSI_FIFO_DEPTH + 1) / 2;
            soonest = soonest && soonest < frames ? soonest : frames;
        }
        /* and two enter the receive FIFO until it holds one */
        if ((ssi->scr & SSI_SCR_RE) && (ssi->sier & SSI_SIER_RDMAE) && (ssi->srcr & SSI_XCR_FIFO0)) {
            frames = ssi->rx_count >= SSI_BURST_WORDS ? 1 : (SSI_BURST_WORDS - ssi->rx_count + 1) / 2;
            soonest = soonest && soonest < frames ? soonest : frames;
        }
    }
    return soonest;
}

/* The channel serving `event`, if it runs with a context: its number, else 0. */
static unsigned sdma_channel_of(const Sound *s, unsigned event)
{
    for (unsigned n = 1; n < SDMA_CHANNELS; n++) {
        if ((s->chnenbl[event] & 1u << n) && (s->statstop & 1u << n) && s->channel[n].loaded) {
            return n;
        }
    }
    return 0;
}

/* Frames until the channel serving `event` finishes its current descriptor, given that its
 * next burst comes in `first` frames and one every four frames after (eight words a burst,
 * two a frame). Zero when it has no descriptor it owns. */
static uint32_t sdma_frames_to_period(Sound *s, unsigned event, uint32_t first)
{
    unsigned n = sdma_channel_of(s, event);
    uint32_t bd, word0, left, bursts;

    if (!n || s->channel[n].burst == 0 || !mem_read32(s, s->c0ptr + 16 * n, &bd) || !mem_read32(s, bd, &word0) ||
        !(word0 & SDMA_BD_DONE)) {
        return 0;
    }
    left = (word0 & 0xffff) - s->channel[n].moved;
    bursts = (left + s->channel[n].burst - 1) / s->channel[n].burst;
    return bursts ? first + (bursts - 1) * (SSI_BURST_WORDS / 2) : 0;
}

uint32_t sound_frames_until_period(Sound *s)
{
    uint32_t soonest = 0;

    for (unsigned n = 0; n < SOUND_LINKS; n++) {
        const Ssi *ssi = &s->ssi[n];
        uint32_t frames;

        if (s->held[n] || !sound_routed(s, n) || !(ssi->scr & SSI_SCR_SSIEN)) {
            continue;
        }
        if ((ssi->scr & SSI_SCR_TE) && (ssi->sier & SSI_SIER_TDMAE) && (ssi->stcr & SSI_XCR_FIFO0)) {
            frames = ssi->tx_count + SSI_BURST_WORDS <= SSI_FIFO_DEPTH ? 1
                     : (ssi->tx_count + SSI_BURST_WORDS - SSI_FIFO_DEPTH + 1) / 2;
            frames = sdma_frames_to_period(s, tx_event[n], frames);
            if (frames && (!soonest || frames < soonest)) {
                soonest = frames;
            }
        }
        if ((ssi->scr & SSI_SCR_RE) && (ssi->sier & SSI_SIER_RDMAE) && (ssi->srcr & SSI_XCR_FIFO0)) {
            frames = ssi->rx_count >= SSI_BURST_WORDS ? 1 : (SSI_BURST_WORDS - ssi->rx_count + 1) / 2;
            frames = sdma_frames_to_period(s, rx_event[n], frames);
            if (frames && (!soonest || frames < soonest)) {
                soonest = frames;
            }
        }
    }
    return soonest;
}

void sound_reset(Sound *s)
{
    for (unsigned n = 0; n < SOUND_LINKS; n++) {
        ssi_reset(&s->ssi[n]);
    }
    memset(s->ptcr, 0, sizeof(s->ptcr));
    memset(s->pdcr, 0, sizeof(s->pdcr));
    s->c0ptr = s->intr = s->statstop = s->evtovr = s->hostovr = s->config = s->chn0addr = 0;
    /* the unit's reads all ones before the driver's first bit */
    s->dspovr = 0xffffffff;
    memset(s->chnpri, 0, sizeof(s->chnpri));
    memset(s->chnenbl, 0, sizeof(s->chnenbl));
    memset(s->channel, 0, sizeof(s->channel));
}

void sound_init(Sound *s, const SoundMemory *memory)
{
    memset(s, 0, sizeof(*s));
    s->memory = *memory;
    sound_reset(s);
}
