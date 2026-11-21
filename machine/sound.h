/*
 * The deck's sound path inside the SoC, as the kernel's three drivers use it: the two serial
 * audio interfaces (SSI1, SSI2), the audio mux that joins each to the mixer DSP's link, and
 * the SDMA channels that move the samples between memory and the SSIs' FIFOs; and the far
 * end, the DSP's two links, which give the clocks.
 *
 * This is the path alone, with no QEMU in it and no time: the caller says how many frames of
 * the far end's clock have passed, and gives the guest's memory as two functions. It is
 * built to a contract written from the drivers and the unit by the kernel's audio session:
 * xz-linux, xz/docs/audio/notes/ssi-model.md; the numbers S1 to S8, D1 to D7 and F1 to F4 in
 * this file's comments are that note's. What a driver does not use is not here: an address
 * that is no register of these reads zero, drops a write and is counted.
 *
 * The SSI: its control registers hold what is written (the driver reads each once and keeps
 * its own copy for ever), with the values the unit's have before the driver's first write.
 * FIFO 0 of each direction is fifteen words deep. A word leaves the transmit FIFO and one
 * enters the receive FIFO twice a frame of the far end's clock, while the direction is
 * enabled and the audio mux routes the SSI to its link. The SSI asks SDMA for a burst while
 * its DMA enable, FIFO enable and SSIEN are set and the FIFO has room for (or holds) eight
 * words. Its own interrupt line never rises.
 *
 * SDMA: not its processor: its registers, a channel's context taken through channel 0, and
 * the effect of the two ROM scripts the driver uses (memory to the SSI at 960, the SSI to
 * memory at 891): on a request, 32 bytes as words between the current buffer descriptor's
 * buffer and the SSI's FIFO; at a descriptor's end its word written with DONE cleared, then
 * the channel's interrupt bit; a channel that meets a descriptor it does not own stops.
 *
 * Measured on the unit (300 reads of each SSI's SFCSR with a stream playing): the transmit
 * count runs 8 to 15 evenly and shows 7 seldom, never less: the request stands while there
 * is room for eight words, as here; on the unit the burst takes a moment to land, so 7 can
 * be seen, where this model refills inside the frame and shows 8.
 *
 * Assumed, where the contract says not known: a request is asked again while its condition
 * holds, each moving one burst; the receive side's comparison is "eight held"; SSIEN going
 * to zero leaves the FIFOs as they are; a transmit FIFO found empty at a
 * frame sends zero and is counted, a receive FIFO found full drops the word and is counted.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_XDJ_XZ_SOUND_H
#define HW_ARM_XDJ_XZ_SOUND_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    SOUND_LINKS = 2,
    SSI_REGION = 0x4000,
    SSI_FIFO_DEPTH = 15,
    SSI_BURST_WORDS = 8,
    SSI_STX0 = 0x00,
    SSI_SRX0 = 0x08,
    SSI_SCR = 0x10,
    SSI_SISR = 0x14,
    SSI_SIER = 0x18,
    SSI_STCR = 0x1c,
    SSI_SRCR = 0x20,
    SSI_STCCR = 0x24,
    SSI_SRCCR = 0x28,
    SSI_SFCSR = 0x2c,
    SSI_STR = 0x30,
    SSI_SOR = 0x34,
    SSI_STMSK = 0x48,
    SSI_SRMSK = 0x4c,

    AUDMUX_REGION = 0x4000,
    AUDMUX_PORTS = 7,

    SDMA_REGION = 0x4000,
    SDMA_CHANNELS = 32,
    SDMA_EVENTS = 48,
    SDMA_H_C0PTR = 0x000,
    SDMA_H_INTR = 0x004,
    SDMA_H_STATSTOP = 0x008,
    SDMA_H_START = 0x00c,
    SDMA_H_EVTOVR = 0x010,
    SDMA_H_DSPOVR = 0x014,
    SDMA_H_HOSTOVR = 0x018,
    SDMA_H_CONFIG = 0x038,
    SDMA_CHN0ADDR = 0x05c,
    SDMA_CHNPRI = 0x100,
    SDMA_CHNENBL = 0x200,
    /* the two ROM scripts the driver uses */
    SDMA_SCRIPT_TO_SSI = 960,
    SDMA_SCRIPT_FROM_SSI = 891,
    /* the SSIs' events: receive then transmit, SSI1 then SSI2 */
    SDMA_EVENT_SSI1_RX = 37,
    SDMA_EVENT_SSI1_TX = 38,
    SDMA_EVENT_SSI2_RX = 41,
    SDMA_EVENT_SSI2_TX = 42,
};

#define SSI_SCR_SSIEN (1u << 0)
#define SSI_SCR_TE (1u << 1)
#define SSI_SCR_RE (1u << 2)
#define SSI_XCR_FIFO0 (1u << 7)
#define SSI_SIER_TDMAE (1u << 20)
#define SSI_SIER_RDMAE (1u << 22)
#define SSI_SOR_TX_CLR (1u << 4)
#define SSI_SOR_RX_CLR (1u << 5)
#define SSI_SISR_TUE0 (1u << 8)
#define SSI_SISR_ROE0 (1u << 10)
#define SSI_SISR_CLEARED_BY_ONES 0xf00u
#define SSI_SFCSR_WATERMARKS 0x00ff00ffu
#define SDMA_BD_DONE (1u << 16)
#define SDMA_BD_WRAP (1u << 17)

typedef enum {
    SOUND_COUNT_NO_REGISTER,    /* an address that is no register of these blocks */
    SOUND_COUNT_UNDERRUNS,      /* a frame's word due with the transmit FIFO empty: zero sent */
    SOUND_COUNT_OVERRUNS,       /* a word received with the receive FIFO full: dropped */
    SOUND_COUNT_BURSTS,         /* bursts moved by SDMA */
    SOUND_COUNT_PERIODS,        /* descriptors finished: an interrupt bit each */
    SOUND_COUNT_STALLS,         /* a channel stopped itself on a descriptor it does not own */
    SOUND_COUNT_CONTEXTS,       /* channel contexts loaded through channel 0 */
    SOUND_COUNT_REFUSED,        /* a channel 0 command, script or memory access not acted */
    SOUND_COUNT_KINDS,
} SoundCount;

extern const char *const sound_count_name[SOUND_COUNT_KINDS];

/* The guest's memory, as the caller gives it. False: the address is not memory. */
typedef struct SoundMemory {
    bool (*read)(void *opaque, uint32_t address, void *data, uint32_t length);
    bool (*write)(void *opaque, uint32_t address, const void *data, uint32_t length);
    /* what happened at the far end, for whoever listens (may be NULL): `kind` on `link` at
     * frame `frame` of the far end's one clock, with two words and flags as the kind says */
    void (*heard)(void *opaque, unsigned kind, unsigned link, uint64_t frame, uint32_t left, uint32_t right,
                  unsigned flags);
    void *opaque;
} SoundMemory;

/* What the far end tells a listener. Both links' frames are numbered by the one clock, so a
 * listener can say how far apart two streams are. */
enum {
    /* a frame the SoC sent: its two words; a flag for a word the FIFO did not have */
    SOUND_HEARD_SENT = 1,
    /* a frame the far end sent the SoC on its record input: its two words; a flag for a
     * word the SoC's FIFO had no room for */
    SOUND_HEARD_RECORD = 2,
    /* the SSI's transmitter enabled, and disabled; its receiver the same */
    SOUND_HEARD_TX_ON = 3,
    SOUND_HEARD_TX_OFF = 4,
    SOUND_HEARD_RX_ON = 5,
    SOUND_HEARD_RX_OFF = 6,
    /* the link's clock stopped reaching the SSI (held, or its port pointed away), and came back */
    SOUND_HEARD_CLOCK_OFF = 7,
    SOUND_HEARD_CLOCK_ON = 8,
};
#define SOUND_FLAG_LEFT_MISSING (1u << 0)
#define SOUND_FLAG_RIGHT_MISSING (1u << 1)

typedef struct Ssi {
    uint32_t scr, sier, stcr, srcr, stccr, srccr, str, stmsk, srmsk, sor;
    /* the status register's underrun and overrun flags of FIFO 0: set here, cleared by ones */
    uint32_t sisr;
    /* the far end's frame at which the transmitter and the receiver were enabled, and at
     * which the clock last stopped reaching the SSI */
    uint64_t tx_since, rx_since, clock_since;
    uint32_t watermarks;
    uint32_t tx[SSI_FIFO_DEPTH], rx[SSI_FIFO_DEPTH];
    uint32_t tx_count, rx_count;
    /* the last frame sent on the link, for the record link's loop */
    uint32_t sent[2];
} Ssi;

typedef struct SdmaChannel {
    bool loaded;
    uint32_t script;        /* 960 or 891 */
    uint32_t events;        /* the context's bits for events 32 to 47 */
    uint32_t fifo;          /* the SSI's FIFO register's address */
    uint32_t burst;         /* bytes */
    uint32_t moved;         /* bytes of the current descriptor done */
} SdmaChannel;

typedef struct Sound {
    SoundMemory memory;
    Ssi ssi[SOUND_LINKS];
    uint32_t ptcr[AUDMUX_PORTS], pdcr[AUDMUX_PORTS];
    /* SDMA */
    uint32_t c0ptr, intr, statstop, evtovr, dspovr, hostovr, config, chn0addr;
    uint32_t chnpri[SDMA_CHANNELS], chnenbl[SDMA_EVENTS];
    SdmaChannel channel[SDMA_CHANNELS];
    /* the far end: a link's clock held by a test; what it sends back on the record link */
    bool held[SOUND_LINKS];
    uint64_t clock;                     /* frames of the far end's one clock */
    uint32_t frames[SOUND_LINKS];       /* frames clocked on each link */
    bool clocked[SOUND_LINKS];          /* whether the clock reached the SSI at the last frame */
    bool record_ramp;                   /* a count in place of the two links' sum */
    uint32_t count[SOUND_COUNT_KINDS];
} Sound;

/* Power on. `base[n]` is SSI n's address in the SoC, which SDMA's contexts name. */
void sound_init(Sound *s, const SoundMemory *memory);
void sound_reset(Sound *s);
uint32_t sound_ssi_read(Sound *s, unsigned n, uint32_t offset);
void sound_ssi_write(Sound *s, unsigned n, uint32_t offset, uint32_t value);
uint32_t sound_audmux_read(Sound *s, uint32_t offset);
void sound_audmux_write(Sound *s, uint32_t offset, uint32_t value);
uint32_t sound_sdma_read(Sound *s, uint32_t offset);
void sound_sdma_write(Sound *s, uint32_t offset, uint32_t value);
/* `frames` of the far end's clock have passed (F1). */
void sound_frames(Sound *s, uint32_t frames);
/* What stands now, told to a listener that begins in the middle: for each link, its
 * transmitter and its receiver if enabled, and its clock if it does not reach the SSI, each
 * with the frame it has been so since. */
void sound_tell_state(Sound *s);
/* How many frames of the far end's clock until an SSI next asks SDMA for a burst. Zero when
 * nothing is running that would ask. */
uint32_t sound_frames_until_request(const Sound *s);
/* How many frames until a running channel next finishes a descriptor and its interrupt bit
 * is set: the one thing the path does that a guest is told of without looking, and so what
 * a caller's timer waits for (the bursts between are counted at the next look, whenever it
 * is). Zero when no channel will finish one. */
uint32_t sound_frames_until_period(Sound *s);
/* Whether the audio mux routes SSI n to its link, so that the link's clock reaches it. */
bool sound_routed(const Sound *s, unsigned n);
/* SDMA's interrupt line. The SSIs' never rise (S7). */
bool sound_sdma_line(const Sound *s);

/* The SSIs' addresses in the SoC, which a channel's context names. */
#define SOUND_SSI1_ADDR 0x02028000u
#define SOUND_SSI2_ADDR 0x0202c000u

#endif
