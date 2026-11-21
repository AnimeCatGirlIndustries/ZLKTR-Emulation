/*
 * Host tests of the sound path (machine/sound.c) against its contract (xz-linux,
 * xz/docs/audio/notes/ssi-model.md): the drivers' own sequences, register by register, with
 * the values the contract gives, and the unit's readings where it has them.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "sound.h"
#include "check.h"

enum {
    RAM_BASE = 0x10000000,
    RAM_SIZE = 0x100000,
    CCB = RAM_BASE,                 /* the channel control blocks: H_C0PTR */
    CONTEXT = RAM_BASE + 512,       /* the context image */
    BD0 = RAM_BASE + 0x1000,        /* channel 0's descriptor */
    BDS = RAM_BASE + 0x2000,        /* a stream's descriptors, 0x100 a channel */
    AUDIO = RAM_BASE + 0x10000,     /* audio buffers, 0x10000 a channel */
    PERIOD = 0x400,                 /* 128 frames of two 32-bit words */
};

static uint8_t ram[RAM_SIZE];
static Sound s;
static uint32_t sent[SOUND_LINKS][8192][2];
static uint32_t sent_count[SOUND_LINKS];

static bool ram_read(void *unused, uint32_t address, void *data, uint32_t length)
{
    (void)unused;
    if (address < RAM_BASE || address - RAM_BASE + length > RAM_SIZE) {
        return false;
    }
    memcpy(data, ram + (address - RAM_BASE), length);
    return true;
}

static bool ram_write(void *unused, uint32_t address, const void *data, uint32_t length)
{
    (void)unused;
    if (address < RAM_BASE || address - RAM_BASE + length > RAM_SIZE) {
        return false;
    }
    memcpy(ram + (address - RAM_BASE), data, length);
    return true;
}

/* what the far end told its listener, in order: every kind */
static struct Heard {
    unsigned kind, link, flags;
    uint64_t frame;
} heard_all[64];
static unsigned heard_count;
static uint64_t sent_frame[SOUND_LINKS][8192];
static uint32_t sent_missing[SOUND_LINKS];

static void heard(void *unused, unsigned kind, unsigned link, uint64_t frame, uint32_t left, uint32_t right,
                  unsigned flags)
{
    (void)unused;
    if (kind == SOUND_HEARD_SENT) {
        if (sent_count[link] < 8192) {
            sent[link][sent_count[link]][0] = left;
            sent[link][sent_count[link]][1] = right;
            sent_frame[link][sent_count[link]] = frame;
            sent_count[link]++;
        }
        sent_missing[link] += flags != 0;
    } else if (kind != SOUND_HEARD_RECORD && heard_count < 64) {
        heard_all[heard_count++] = (struct Heard){ kind, link, flags, frame };
    }
}

static uint32_t peek(uint32_t address)
{
    uint32_t value;

    ram_read(NULL, address, &value, 4);
    return value;
}

static void poke(uint32_t address, uint32_t value)
{
    ram_write(NULL, address, &value, 4);
}

static void power_on(void)
{
    SoundMemory memory = { ram_read, ram_write, heard, NULL };

    memset(ram, 0, sizeof(ram));
    memset(sent_count, 0, sizeof(sent_count));
    memset(sent_missing, 0, sizeof(sent_missing));
    heard_count = 0;
    sound_init(&s, &memory);
}

/* The three drivers' probes, in the contract's order. */
static void probe(void)
{
    sound_sdma_write(&s, SDMA_H_C0PTR, 0);
    for (int e = 0; e < SDMA_EVENTS; e++) {
        sound_sdma_write(&s, SDMA_CHNENBL + 4 * e, 0);
    }
    for (int n = 0; n < SDMA_CHANNELS; n++) {
        sound_sdma_write(&s, SDMA_CHNPRI + 4 * n, 0);
    }
    sound_sdma_write(&s, SDMA_CHNPRI, 1);
    sound_sdma_write(&s, SDMA_H_EVTOVR, sound_sdma_read(&s, SDMA_H_EVTOVR) | 1);
    sound_sdma_write(&s, SDMA_H_HOSTOVR, sound_sdma_read(&s, SDMA_H_HOSTOVR) & ~1u);
    sound_sdma_write(&s, SDMA_H_DSPOVR, sound_sdma_read(&s, SDMA_H_DSPOVR) | 1);
    sound_sdma_write(&s, SDMA_CHN0ADDR, 0x4050);
    sound_sdma_write(&s, SDMA_H_CONFIG, 0);
    sound_sdma_write(&s, SDMA_H_C0PTR, CCB);
    sound_sdma_write(&s, SDMA_CHNPRI, 7);
    /* channel 0's control block names its one descriptor */
    poke(CCB, BD0);
    poke(CCB + 4, BD0);
    /* the audio mux, the tree's four ports */
    sound_audmux_write(&s, 0 * 8, 0x94800800);
    sound_audmux_write(&s, 0 * 8 + 4, 0x4000);
    sound_audmux_write(&s, 2 * 8, 0x00000800);
    sound_audmux_write(&s, 2 * 8 + 4, 0x0000);
    sound_audmux_write(&s, 1 * 8, 0xa5000800);
    sound_audmux_write(&s, 1 * 8 + 4, 0x8000);
    sound_audmux_write(&s, 4 * 8, 0x00000800);
    sound_audmux_write(&s, 4 * 8 + 4, 0x2000);
    for (unsigned n = 0; n < 2; n++) {
        /* fsl_ssi: nine reads, then the watermarks; set_fmt; hw_params */
        CHECK(sound_ssi_read(&s, n, SSI_SCR) == 0 && sound_ssi_read(&s, n, SSI_SIER) == 0x3003);
        CHECK(sound_ssi_read(&s, n, SSI_STCR) == 0x200 && sound_ssi_read(&s, n, SSI_SRCR) == 0x200);
        CHECK(sound_ssi_read(&s, n, SSI_STCCR) == 0x40000 && sound_ssi_read(&s, n, SSI_SRCCR) == 0x40000);
        CHECK(sound_ssi_read(&s, n, SSI_STR) == 0 && sound_ssi_read(&s, n, SSI_STMSK) == 0 &&
              sound_ssi_read(&s, n, SSI_SRMSK) == 0);
        sound_ssi_write(&s, n, SSI_SFCSR, 0x00880088);
        sound_ssi_write(&s, n, SSI_STCCR, 0x00040100);
        sound_ssi_write(&s, n, SSI_SRCCR, 0x00040100);
        sound_ssi_write(&s, n, SSI_STCR, 0x20d);
        sound_ssi_write(&s, n, SSI_SRCR, 0x20d);
        sound_ssi_write(&s, n, SSI_SCR, 0x1050);
        sound_ssi_write(&s, n, SSI_SCR, 0x1058);
        sound_ssi_write(&s, n, SSI_STCCR, 0x00056100);
    }
}

/* SDMA's part of a stream's start: the channel given its event, its context loaded through
 * channel 0, its descriptors made, the channel run. Returns whether the context load was
 * done before the next read of H_STATSTOP. */
static bool sdma_start(unsigned channel, unsigned event, uint32_t script, uint32_t fifo, unsigned periods)
{
    uint32_t bds = BDS + 0x100 * channel, audio = AUDIO + 0x10000 * channel;
    bool loaded;

    sound_sdma_write(&s, SDMA_CHNENBL + 4 * event, sound_sdma_read(&s, SDMA_CHNENBL + 4 * event) | 1u << channel);
    sound_sdma_write(&s, SDMA_CHNPRI + 4 * channel, 3);
    sound_sdma_write(&s, SDMA_H_STATSTOP, 1u << channel);
    sound_sdma_write(&s, SDMA_H_EVTOVR, sound_sdma_read(&s, SDMA_H_EVTOVR) & ~(1u << channel));
    sound_sdma_write(&s, SDMA_H_HOSTOVR, sound_sdma_read(&s, SDMA_H_HOSTOVR) & ~(1u << channel));
    sound_sdma_write(&s, SDMA_H_DSPOVR, sound_sdma_read(&s, SDMA_H_DSPOVR) | 1u << channel);
    for (int i = 0; i < 32; i++) {
        poke(CONTEXT + 4 * i, 0);
    }
    poke(CONTEXT, script);
    poke(CONTEXT + 4 * 2, 1u << (event - 32));
    poke(CONTEXT + 4 * 8, fifo);
    poke(CONTEXT + 4 * 9, 0x20);
    poke(BD0, 0x01830020);
    poke(BD0 + 4, CONTEXT);
    poke(BD0 + 8, 2048 + 32 * channel);
    sound_sdma_write(&s, SDMA_H_START, 1);
    loaded = (sound_sdma_read(&s, SDMA_H_STATSTOP) & 1) == 0;
    if (sound_sdma_read(&s, SDMA_H_CONFIG) != 3) {
        sound_sdma_write(&s, SDMA_H_CONFIG, 3);
    }
    for (unsigned p = 0; p < periods; p++) {
        poke(bds + 12 * p, PERIOD | (p + 1 == periods ? 0x8f : 0x8d) << 16);
        poke(bds + 12 * p + 4, audio + PERIOD * p);
        poke(bds + 12 * p + 8, 0);
    }
    poke(CCB + 16 * channel, bds);
    poke(CCB + 16 * channel + 4, bds);
    sound_sdma_write(&s, SDMA_H_START, 1u << channel);
    return loaded;
}

/* The SSI's part of a playback start, with nothing else running on that SSI. Returns how
 * many reads of SFCSR it took to see the transmit FIFO filled (S3). */
static int ssi_start_playback(unsigned n)
{
    int reads = 0;

    if (!(sound_ssi_read(&s, n, SSI_SOR) & SSI_SOR_TX_CLR)) {
        sound_ssi_write(&s, n, SSI_SOR, sound_ssi_read(&s, n, SSI_SOR) | SSI_SOR_TX_CLR);
    }
    sound_ssi_write(&s, n, SSI_STCR, 0x28d);
    sound_ssi_write(&s, n, SSI_SIER, 0x009031a3);
    sound_ssi_write(&s, n, SSI_SCR, 0x1059);
    do {
        reads++;
    } while (!(sound_ssi_read(&s, n, SSI_SFCSR) & 0xf00) && reads < 100);
    sound_ssi_write(&s, n, SSI_SCR, 0x105b);
    return reads;
}

/* The driver's interrupt handler, for one channel of `periods` descriptors: acknowledge,
 * then every descriptor found with DONE clear: its count read, the count restored, DONE set
 * again. Returns the periods taken, or -1 when a count was not the whole period. */
static int sdma_handler(unsigned channel, unsigned periods, bool *running)
{
    uint32_t bds = BDS + 0x100 * channel;
    int taken = 0;

    sound_sdma_write(&s, SDMA_H_INTR, sound_sdma_read(&s, SDMA_H_INTR));
    for (unsigned p = 0; p < periods; p++) {
        uint32_t word0 = peek(bds + 12 * p);

        if (!(word0 & SDMA_BD_DONE)) {
            if ((word0 & 0xffff) != PERIOD) {
                return -1;
            }
            poke(bds + 12 * p, (word0 & ~0xffffu) | PERIOD | SDMA_BD_DONE);
            taken++;
        }
    }
    *running = sound_sdma_read(&s, SDMA_H_STATSTOP) & 1u << channel;
    return taken;
}

/* a sample that says where in the buffer it came from */
static void fill_audio(unsigned channel, unsigned periods, uint32_t mark)
{
    for (uint32_t i = 0; i < PERIOD * periods / 4; i++) {
        poke(AUDIO + 0x10000 * channel + 4 * i, (mark << 16 | i) & 0xffffff);
    }
}

static void probe_leaves_the_units_values(void)
{
    power_on();
    CHECK(sound_sdma_read(&s, SDMA_H_INTR) == 0 && sound_sdma_read(&s, SDMA_H_DSPOVR) == 0xffffffff);
    probe();
    CHECK(sound_sdma_read(&s, SDMA_H_EVTOVR) == 1 && sound_sdma_read(&s, SDMA_H_HOSTOVR) == 0);
    CHECK(sound_sdma_read(&s, SDMA_CHN0ADDR) == 0x4050 && sound_sdma_read(&s, SDMA_CHNPRI) == 7);
    CHECK(sound_sdma_read(&s, SDMA_H_STATSTOP) == 0 && !sound_sdma_line(&s));
    /* the audio mux reads back, and routes each SSI to its link */
    CHECK(sound_audmux_read(&s, 0) == 0x94800800 && sound_audmux_read(&s, 4) == 0x4000);
    CHECK(sound_audmux_read(&s, 8) == 0xa5000800 && sound_audmux_read(&s, 12) == 0x8000);
    CHECK(sound_routed(&s, 0) && sound_routed(&s, 1));
    /* the watermarks stay; the FIFOs are empty; nothing is asked of SDMA yet */
    CHECK(sound_ssi_read(&s, 0, SSI_SFCSR) == 0x00880088 && sound_ssi_read(&s, 1, SSI_SFCSR) == 0x00880088);
    CHECK(sound_ssi_read(&s, 0, SSI_SCR) == 0x1058 && sound_ssi_read(&s, 0, SSI_STCCR) == 0x00056100);
    sound_frames(&s, 1000);
    CHECK(s.count[SOUND_COUNT_BURSTS] == 0 && s.count[SOUND_COUNT_UNDERRUNS] == 0 && sent_count[0] == 0);
    /* an idle machine's frames only count, on the one clock and on each link that is routed */
    sound_frames(&s, 100000000);
    CHECK(s.clock == 100001000 && s.frames[0] == 100001000 && s.frames[1] == 100001000);
    CHECK(heard_count == 2 && heard_all[0].kind == SOUND_HEARD_CLOCK_ON && heard_all[0].frame == 1);
}

/* Playback on both SSIs, as the deck runs it: the first burst lands before the driver's
 * first look (S3), the registers read as the unit's (S8), the words go out in order, a
 * period's descriptor is finished before its interrupt bit (D3), and with the handler
 * keeping up the channel never stops (D1). */
static void playback_runs_as_on_the_unit(void)
{
    int periods_taken[2] = { 0, 0 };

    power_on();
    probe();
    fill_audio(1, 2, 1);
    fill_audio(3, 2, 3);
    CHECK(sdma_start(1, SDMA_EVENT_SSI1_TX, SDMA_SCRIPT_TO_SSI, SOUND_SSI1_ADDR + SSI_STX0, 2));
    CHECK(ssi_start_playback(0) == 1);
    CHECK(sdma_start(3, SDMA_EVENT_SSI2_TX, SDMA_SCRIPT_TO_SSI, SOUND_SSI2_ADDR + SSI_STX0, 2));
    CHECK(ssi_start_playback(1) == 1);
    CHECK(sound_sdma_read(&s, SDMA_H_STATSTOP) == 0x0000000a);
    CHECK(sound_sdma_read(&s, SDMA_CHNENBL + 4 * 38) == 0x02 && sound_sdma_read(&s, SDMA_CHNENBL + 4 * 42) == 0x08);
    CHECK(sound_sdma_read(&s, SDMA_H_CONFIG) == 3 && s.count[SOUND_COUNT_CONTEXTS] == 2);
    for (int frame = 0; frame < 128 * 40; frame++) {
        sound_frames(&s, 1);
        for (unsigned n = 0; n < 2; n++) {
            uint32_t sfcsr = sound_ssi_read(&s, n, SSI_SFCSR);

            /* the unit's readings: every register, and a transmit count never low */
            CHECK(sound_ssi_read(&s, n, SSI_SCR) == 0x105b && sound_ssi_read(&s, n, SSI_SIER) == 0x009031a3);
            CHECK(sound_ssi_read(&s, n, SSI_STCR) == 0x28d && sound_ssi_read(&s, n, SSI_SRCR) == 0x20d);
            CHECK(sound_ssi_read(&s, n, SSI_SOR) == 0);
            CHECK((sfcsr & 0xffff00ff) == 0x00880088 && (sfcsr >> 8 & 0xf) >= 8);
        }
        if (sound_sdma_line(&s)) {
            uint32_t intr = sound_sdma_read(&s, SDMA_H_INTR);

            for (unsigned i = 0; i < 2; i++) {
                unsigned channel = i ? 3 : 1;
                bool running = false;

                if (intr & 1u << channel) {
                    /* the descriptor was written before the bit was set */
                    int taken = sdma_handler(channel, 2, &running);

                    CHECK(taken == 1 && running);
                    periods_taken[i] += taken;
                }
            }
            CHECK(!sound_sdma_line(&s));
        }
    }
    /* a period is 128 frames: forty in 5,120 frames */
    CHECK(periods_taken[0] == 40 && periods_taken[1] == 40);
    CHECK(s.count[SOUND_COUNT_UNDERRUNS] == 0 && s.count[SOUND_COUNT_STALLS] == 0);
    /* what went out is the buffer, in order, round and round: both links */
    CHECK(sent_count[0] == 128 * 40 && sent_count[1] == 128 * 40);
    for (uint32_t f = 0; f < sent_count[0]; f += 97) {
        uint32_t i = (f * 2) % (PERIOD * 2 / 4);

        CHECK(sent[0][f][0] == ((1u << 16 | i) & 0xffffff) && sent[0][f][1] == ((1u << 16 | (i + 1)) & 0xffffff));
        CHECK(sent[1][f][0] == ((3u << 16 | i) & 0xffffff));
    }
    CHECK(s.frames[0] == 128 * 40 && s.frames[1] == s.frames[0]);
    /* both links by the one clock: every frame numbered, in step, none missing; and each
     * stream's start told: the clock reaching the SSIs at the first frame, deck 1's
     * transmitter on before deck 2's, both before the first frame */
    /* the caller's timer is told when an SSI next asks: here within four frames always, and
     * waiting that long is never too long: after it a burst has moved */
    for (int i = 0; i < 300; i++) {
        uint32_t wait = sound_frames_until_request(&s), bursts = s.count[SOUND_COUNT_BURSTS];

        CHECK(wait >= 1 && wait <= 4);
        if (wait > 1) {
            sound_frames(&s, wait - 1);
            CHECK(s.count[SOUND_COUNT_BURSTS] == bursts);
        }
        sound_frames(&s, 1);
        CHECK(s.count[SOUND_COUNT_BURSTS] > bursts);
        if (sound_sdma_line(&s)) {
            bool running;

            sdma_handler(1, 2, &running);
            sdma_handler(3, 2, &running);
        }
    }
    /* and when a period next ends: waiting exactly that long, the interrupt bit is set at
     * that frame and not before, over twenty periods */
    for (int i = 0; i < 20; i++) {
        uint32_t wait = sound_frames_until_period(&s);
        bool running;

        CHECK(wait >= 1 && wait <= 128);
        if (wait > 1) {
            sound_frames(&s, wait - 1);
            CHECK(!sound_sdma_line(&s));
        }
        sound_frames(&s, 1);
        CHECK(sound_sdma_line(&s));
        sdma_handler(1, 2, &running);
        sdma_handler(3, 2, &running);
    }
    s.clock = 128 * 40;
    CHECK(s.clock == 128 * 40 && sent_missing[0] == 0 && sent_missing[1] == 0);
    CHECK(sent_frame[0][0] == 1 && sent_frame[1][0] == 1 && sent_frame[0][5119] == 5120 && sent_frame[1][777] == 778);
    CHECK(heard_count == 4);
    CHECK(heard_all[0].kind == SOUND_HEARD_TX_ON && heard_all[0].link == 0 && heard_all[0].frame == 0);
    CHECK(heard_all[1].kind == SOUND_HEARD_TX_ON && heard_all[1].link == 1 && heard_all[1].frame == 0);
    CHECK(heard_all[2].kind == SOUND_HEARD_CLOCK_ON && heard_all[3].kind == SOUND_HEARD_CLOCK_ON);
}

/* A guest that is late: with two periods a buffer and no handler, the channel meets a
 * descriptor it does not own and stops itself; the driver restarts it and it goes on from
 * where it stopped (D4, D6). Meanwhile the SSI has nothing to send. */
static void a_late_guest_stalls_the_channel_and_restarts_it(void)
{
    bool running = true;

    power_on();
    probe();
    fill_audio(1, 2, 1);
    sdma_start(1, SDMA_EVENT_SSI1_TX, SDMA_SCRIPT_TO_SSI, SOUND_SSI1_ADDR + SSI_STX0, 2);
    ssi_start_playback(0);
    sound_frames(&s, 128 * 3);
    CHECK(s.count[SOUND_COUNT_PERIODS] == 2 && s.count[SOUND_COUNT_STALLS] == 1);
    CHECK(!(sound_sdma_read(&s, SDMA_H_STATSTOP) & 2) && sound_sdma_line(&s));
    CHECK(s.count[SOUND_COUNT_UNDERRUNS] > 0);
    /* the SSI's own status says so too, until ones are written to it */
    CHECK(sound_ssi_read(&s, 0, SSI_SISR) == SSI_SISR_TUE0);
    sound_ssi_write(&s, 0, SSI_SISR, SSI_SISR_TUE0);
    CHECK(sound_ssi_read(&s, 0, SSI_SISR) == 0);
    /* the frames the FIFO had nothing for are marked, not filled: the listener knows a gap
     * from silence */
    CHECK(sent_missing[0] > 0 && sent_missing[0] * 2 >= s.count[SOUND_COUNT_UNDERRUNS]);
    /* the handler takes both periods in one interrupt, sees the channel stopped, starts it */
    CHECK(sdma_handler(1, 2, &running) == 2 && !running);
    sound_sdma_write(&s, SDMA_H_START, 2);
    CHECK(sound_sdma_read(&s, SDMA_H_STATSTOP) & 2);
    sound_frames(&s, 128);
    CHECK(s.count[SOUND_COUNT_PERIODS] == 3 && s.count[SOUND_COUNT_STALLS] == 1);
    /* the control block names the descriptor it goes on from: the second */
    CHECK(peek(CCB + 16) == BDS + 0x100 + 12);
}

/* A held clock is nothing moving: no word, no request, no burst, no interrupt, every
 * register as it was; released, it goes on (F4). A port pointed away is the same. */
static void a_held_clock_moves_nothing(void)
{
    uint32_t bursts, periods, frames, sfcsr, heard_before;

    power_on();
    probe();
    fill_audio(1, 4, 1);
    sdma_start(1, SDMA_EVENT_SSI1_TX, SDMA_SCRIPT_TO_SSI, SOUND_SSI1_ADDR + SSI_STX0, 4);
    ssi_start_playback(0);
    sound_frames(&s, 100);
    bursts = s.count[SOUND_COUNT_BURSTS];
    periods = s.count[SOUND_COUNT_PERIODS];
    frames = s.frames[0];
    sfcsr = sound_ssi_read(&s, 0, SSI_SFCSR);
    heard_before = sent_count[0];
    s.held[0] = true;
    sound_frames(&s, 5000);
    CHECK(s.count[SOUND_COUNT_BURSTS] == bursts && s.count[SOUND_COUNT_PERIODS] == periods && s.frames[0] == frames);
    CHECK(sound_ssi_read(&s, 0, SSI_SFCSR) == sfcsr && sent_count[0] == heard_before);
    CHECK(sound_ssi_read(&s, 0, SSI_SCR) == 0x105b && (sound_sdma_read(&s, SDMA_H_STATSTOP) & 2));
    CHECK(s.count[SOUND_COUNT_UNDERRUNS] == 0);
    s.held[0] = false;
    sound_frames(&s, 10);
    CHECK(sent_count[0] == heard_before + 10);
    /* the one clock went on while the link stood: its next frame's number says how long,
     * and the hold and the release are told with their frames */
    CHECK(s.clock == 5110 && sent_frame[0][heard_before] == 5101 && sent_frame[0][heard_before - 1] == 100);
    CHECK(heard_all[heard_count - 2].kind == SOUND_HEARD_CLOCK_OFF && heard_all[heard_count - 2].frame == 101);
    CHECK(heard_all[heard_count - 1].kind == SOUND_HEARD_CLOCK_ON && heard_all[heard_count - 1].frame == 5101);
    /* the audio mux's port pointed away from the link: the same to the driver */
    sound_audmux_write(&s, 0, 0x00000800);
    CHECK(!sound_routed(&s, 0) && sound_routed(&s, 1));
    sound_frames(&s, 5000);
    CHECK(sent_count[0] == heard_before + 10);
    sound_audmux_write(&s, 0, 0x94800800);
    sound_frames(&s, 10);
    CHECK(sent_count[0] == heard_before + 20);
    /* a listener that begins in the middle is told what stands: deck 1's transmitter, on
     * since before the first frame; and deck 2's clock once it is held, with its frame */
    heard_count = 0;
    sound_tell_state(&s);
    CHECK(heard_count == 1 && heard_all[0].kind == SOUND_HEARD_TX_ON && heard_all[0].link == 0 && heard_all[0].frame == 0);
    s.held[1] = true;
    sound_frames(&s, 3);
    heard_count = 0;
    sound_tell_state(&s);
    CHECK(heard_count == 2 && heard_all[1].kind == SOUND_HEARD_CLOCK_OFF && heard_all[1].link == 1 &&
          heard_all[1].frame == s.clock - 2);
}

/* Capture on SSI2 beside its playback: the record link's words arrive in the buffer in
 * order, a period at a time. */
static void capture_beside_playback(void)
{
    bool running = false;

    power_on();
    probe();
    s.record_ramp = true;
    fill_audio(3, 2, 3);
    sdma_start(3, SDMA_EVENT_SSI2_TX, SDMA_SCRIPT_TO_SSI, SOUND_SSI2_ADDR + SSI_STX0, 2);
    ssi_start_playback(1);
    sound_frames(&s, 50);
    /* capture starting beside playback */
    CHECK(sdma_start(4, SDMA_EVENT_SSI2_RX, SDMA_SCRIPT_FROM_SSI, SOUND_SSI2_ADDR + SSI_SRX0, 2));
    sound_ssi_write(&s, 1, SSI_SOR, SSI_SOR_RX_CLR);
    sound_ssi_write(&s, 1, SSI_SRCR, 0x28d);
    sound_ssi_write(&s, 1, SSI_SIER, 0x01d035f7);
    sound_ssi_write(&s, 1, SSI_SCR, 0x105f);
    CHECK(sound_sdma_read(&s, SDMA_CHNENBL + 4 * 41) == 0x10);
    for (int frame = 0; frame < 128 * 6; frame++) {
        sound_frames(&s, 1);
        if (sound_sdma_read(&s, SDMA_H_INTR) & 1u << 3) {
            sdma_handler(3, 2, &running);
        }
    }
    /* the first capture period is whole and in order: the ramp's words from frame 51 on
     * (the playback's handler acknowledged its interrupt bit with its own, as the driver's
     * one handler does) */
    CHECK(peek(AUDIO + 0x10000 * 4) == 51 * 2 && peek(AUDIO + 0x10000 * 4 + 4) == 51 * 2 + 1);
    CHECK(peek(AUDIO + 0x10000 * 4 + PERIOD - 4) == 51 * 2 + PERIOD / 4 - 1);
    CHECK((peek(BDS + 0x100 * 4) & (SDMA_BD_DONE | 0xffff)) == PERIOD);
    CHECK(s.count[SOUND_COUNT_OVERRUNS] > 0);   /* nobody took its second lap: it stalled */
    /* the record link's own words: each deck's frame at half, summed, 24 bits. The two
     * transmitters are stopped behind the driver's back here so that the frames set by hand
     * are the ones on the links when the record input's next frame is made */
    s.record_ramp = false;
    s.ssi[0].scr = 0x1059;
    s.ssi[1].scr &= ~SSI_SCR_TE;
    s.ssi[0].sent[0] = 0x400000;        /* a half of full scale, positive */
    s.ssi[1].sent[0] = 0xc00000;        /* the same, negative */
    s.ssi[0].sent[1] = 0xfffffe;        /* minus two */
    s.ssi[1].sent[1] = 0xfffffc;        /* minus four */
    sound_ssi_write(&s, 1, SSI_SOR, SSI_SOR_RX_CLR);
    sound_frames(&s, 1);
    CHECK(s.ssi[1].rx_count == 2 && s.ssi[1].rx[0] == 0 && s.ssi[1].rx[1] == 0xfffffd);
    s.ssi[1].scr |= SSI_SCR_TE;
    /* a link whose transmitter is switched off, or whose clock stands, gives the record
     * input nothing: not its last frame standing as a level */
    s.ssi[0].sent[0] = 0x400000;
    s.ssi[0].sent[1] = 0x200000;
    s.ssi[0].scr = 0x105b;
    sound_ssi_write(&s, 0, SSI_SCR, 0x1059);
    CHECK(s.ssi[0].sent[0] == 0 && s.ssi[0].sent[1] == 0);
    sound_frames(&s, 1);                /* deck 1's clock reaches it again */
    s.ssi[0].sent[0] = 0x400000;
    s.held[0] = true;
    sound_frames(&s, 1);
    CHECK(s.ssi[0].sent[0] == 0);
    s.held[0] = false;
    sound_frames(&s, 1);
    sound_ssi_write(&s, 1, SSI_SOR, SSI_SOR_RX_CLR);
    /* stop of one direction beside the other: the playback goes on */
    sound_ssi_write(&s, 1, SSI_SCR, 0x105b);
    sound_ssi_write(&s, 1, SSI_SRCR, 0x20d);
    sound_ssi_write(&s, 1, SSI_SIER, 0x009031a3);
    sound_ssi_write(&s, 1, SSI_SOR, SSI_SOR_RX_CLR);
    sound_sdma_write(&s, SDMA_H_STATSTOP, 1u << 4);
    CHECK(!(sound_sdma_read(&s, SDMA_H_STATSTOP) & 1u << 4) && (sound_sdma_read(&s, SDMA_H_STATSTOP) & 1u << 3));
    CHECK((sound_ssi_read(&s, 1, SSI_SFCSR) >> 12 & 0xf) == 0);
}

/* The stop of the last direction, and what the model refuses. */
static void stop_and_what_is_refused(void)
{
    uint32_t buffer_word;

    power_on();
    probe();
    fill_audio(1, 2, 1);
    sdma_start(1, SDMA_EVENT_SSI1_TX, SDMA_SCRIPT_TO_SSI, SOUND_SSI1_ADDR + SSI_STX0, 2);
    ssi_start_playback(0);
    sound_frames(&s, 40);
    sound_ssi_write(&s, 0, SSI_SCR, 0x1058);
    sound_ssi_write(&s, 0, SSI_STCR, 0x20d);
    sound_ssi_write(&s, 0, SSI_SIER, 0x3002);
    sound_ssi_write(&s, 0, SSI_SOR, SSI_SOR_TX_CLR);
    sound_sdma_write(&s, SDMA_H_STATSTOP, 2);
    CHECK(sound_sdma_read(&s, SDMA_H_STATSTOP) == 0 && (sound_ssi_read(&s, 0, SSI_SFCSR) & 0xf00) == 0);
    /* stopped, it touches neither the descriptors nor the buffer */
    poke(BDS + 0x100, 0xdeadbeef);
    buffer_word = peek(AUDIO + 0x10000);
    sound_frames(&s, 1000);
    CHECK(peek(BDS + 0x100) == 0xdeadbeef && peek(AUDIO + 0x10000) == buffer_word);
    CHECK(s.count[SOUND_COUNT_UNDERRUNS] == 0);
    /* a channel 0 command that is no context load, and one naming no channel */
    poke(BD0, 0x02830020);
    sound_sdma_write(&s, SDMA_H_START, 1);
    CHECK(!(sound_sdma_read(&s, SDMA_H_STATSTOP) & 1) && s.count[SOUND_COUNT_REFUSED] == 1);
    poke(BD0, 0x01830020);
    poke(BD0 + 8, 2048 + 32 * 40);
    sound_sdma_write(&s, SDMA_H_START, 1);
    CHECK(s.count[SOUND_COUNT_REFUSED] == 2 && s.count[SOUND_COUNT_CONTEXTS] == 1);
    /* what is no register */
    CHECK(sound_ssi_read(&s, 0, 0x60) == 0 && sound_sdma_read(&s, 0x040) == 0 && sound_audmux_read(&s, 7 * 8) == 0);
    sound_ssi_write(&s, 0, 0x60, 1);
    CHECK(s.count[SOUND_COUNT_NO_REGISTER] == 4);
    /* the SSI's registers no driver uses (the second FIFO's, the AC97 ones) are registers
     * all the same: the kernel's debug view reads them; zero, and not counted */
    CHECK(sound_ssi_read(&s, 0, 0x04) == 0 && sound_ssi_read(&s, 1, 0x38) == 0 && sound_ssi_read(&s, 1, 0x50) == 0);
    sound_ssi_write(&s, 0, 0x04, 5);
    CHECK(sound_ssi_read(&s, 0, 0x04) == 0 && s.count[SOUND_COUNT_NO_REGISTER] == 4);
    /* a reset of the machine: the probe-time values again */
    sound_reset(&s);
    CHECK(sound_ssi_read(&s, 0, SSI_SIER) == 0x3003 && sound_sdma_read(&s, SDMA_H_DSPOVR) == 0xffffffff);
    CHECK(!sound_routed(&s, 0));
}

int main(void)
{
    RUN(probe_leaves_the_units_values);
    RUN(playback_runs_as_on_the_unit);
    RUN(a_late_guest_stalls_the_channel_and_restarts_it);
    RUN(a_held_clock_moves_nothing);
    RUN(capture_beside_playback);
    RUN(stop_and_what_is_refused);
    return check_report("sound");
}
