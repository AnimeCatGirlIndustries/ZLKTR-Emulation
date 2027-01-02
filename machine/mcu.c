/*
 * Pioneer DJ XDJ-XZ machine: a panel microcontroller on an SPI bus.
 * One device model per file in this directory; xdj-xz.h says how a model is added.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/ssi/ssi.h"
#include "hw/irq.h"
#include "hw/resettable.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "chardev/char-fe.h"
#include "qemu/fifo8.h"
#include "mcu_check.h"
#include "erp.h"
#include "events.h"
#include "pnl.h"
#include "mxr.h"
#include "jog.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qapi/visitor.h"
#include "system/runstate.h"
#include "system/cpus.h"
#include "xdj-xz.h"

/* ---- a panel microcontroller on its SPI bus, as its firmware behaves on the link ----
 *
 * Each of the five has a firmware model (property "firmware"), a core with no QEMU in it,
 * to xz-linux's xz/docs/mculink/spec/: "erp" (erp.c), "panel" (pnl.c), "mixer" (mxr.c),
 * "jog" (jog.c). This file puts them on the SPI bus, their ready or request lines and the
 * run directory's socket (the chardev "mcu-NAME").
 *
 * The power controller and the panel have a chip select ("cs", active low) and are polled
 * by the SoC every 2 ms: for the power controller a select period is a frame, answered from
 * its first byte with the reply the model holds; the panel's port is armed from samples of
 * its select and frames by its DMA's 20 bytes (pnl.h, PnlPort).
 * The panel's request line never moves, as on the unit; the power
 * controller's (ERP_REQ) and its write lines (ERP_WRITE, ERP_PNL_WRITE: "write-lines") follow
 * byte 108 of its last frame and its input ERP_CONT ("cont"), low as the deck runs (erp.h);
 * the mixer and the panel take ERP_WRITE in ("erp-write"). The mixer and the jogs have none: a frame is their DMA's count of bytes (96, 148), and their ready lines
 * (low: ready) follow the model.
 *
 * The socket's peer is the outside world: a whole reply it writes stands the inputs of the
 * power controller (36 bytes, valid check: the switch, keys, analogue words; properties
 * "switch" and "key" move two of them), the mixer (96 bytes, one an exchange) or a jog (148
 * bytes, one a frame); the panel takes none, since no control is on its link. Every byte the
 * SoC sends goes to the peer: for the polled two, each select period's bytes when they differ
 * from the period before, so a frame repeated 500 times a second is one message.
 *
 * The power controller drives the audio outputs' mute line and the SoC's supply: its supply
 * off stops the machine (a shutdown request; QEMU runs with -no-shutdown, so it waits, as a
 * unit in standby); its return resets the machine, and in standby the second key or the
 * switch brings it back and the machine runs again by itself. All five keep their state
 * over the SoC's reset: they are reset only when the main supply comes back.
 *
 * Nothing here waits for the peer. What the SoC sent is queued (up to XZ_MCU_OUTBOX bytes)
 * and handed to the socket as the peer reads; a write that waited for a peer that was not
 * reading stopped the whole machine, its timers and its other processors with it, for as
 * long as the peer took. Past the queue's size bytes are dropped and counted ("dropped").
 */

OBJECT_DECLARE_SIMPLE_TYPE(XzMcuState, XZ_MCU)

#define XZ_MCU_OUT 64
#define XZ_MCU_OUTBOX (1024 * 1024)
#define XZ_MCU_FRAME XZ_EVENT_BYTES
/*
 * A polled microcontroller re-arms its port three select-high samples (about 0.375 ms) after
 * its select goes high, later while its DMA handler is still running; a transfer begun before
 * that is not taken and is answered with zeros. The firmware harness measured 0.37 to 0.85 ms;
 * stock's cold-start trace has zero replies for 99.5 % of polls begun under 0.4 ms after the
 * last ended, 76 % at 0.4 to 0.5, 21 % at 0.5 to 0.6, tailing off by 0.9 (both read by
 * xz-linux, 2026-12-05). The model takes the unit's median, 0.5 ms, for
 * every period. The power controller's only: the panel arms its port from its scan's samples (pnl.h).
 */
#define XZ_MCU_REARM_NS 500000

struct XzMcuState {
    SSIPeripheral parent_obj;
    CharFrontend chr;
    const char *event_id;
    uint8_t out[XZ_MCU_OUT];
    uint32_t out_len;
    qemu_irq ready;
    bool has_cs;
    bool selected;
    /* a polled microcontroller */
    uint32_t reply_len;             /* 0: a pipe */
    uint8_t reply[XZ_MCU_FRAME];
    uint8_t next[XZ_MCU_FRAME];     /* the peer's bytes until they are a whole reply */
    uint32_t next_len;
    uint32_t pos;                   /* bytes clocked this select period */
    uint8_t in[XZ_MCU_FRAME];       /* what the SoC sent this period, and the period before */
    uint8_t last_in[XZ_MCU_FRAME];
    uint32_t last_in_len;
    char *firmware;                 /* "erp", "panel", "mixer" or "jog" */
    bool power_controller;
    bool panel;
    Pnl pnl;
    bool mixer;
    Mxr mxr;
    QEMUTimer *mxr_timer;
    bool warm;                      /* the machine starts as after a warm restart: every
                                     * controller's start-up time long over; else a cold start */
    uint8_t calibration;            /* a jog's calibration pair, as saved in its flash */
    bool dsp_held;                  /* the mixer has put the DSP in reset: the sound clocks held */
    int64_t released_ns;            /* a polled one: when its select last went high */
    bool missed;                    /* this select period began before it had re-armed */
    uint32_t missed_periods;
    uint32_t lost;                  /* a gated one: bytes clocked while its port was not armed */
    int64_t lost_ns;                /* when the last of them was */
    uint32_t hold_us;               /* the gated links' hold after a frame; 0: the firmware's */
    qemu_irq write_line;            /* the power controller: ERP_WRITE and ERP_PNL_WRITE out */
    bool cont;                      /* the power controller: its input ERP_CONT, from the SoC */
    bool erp_write;                 /* the mixer and the panel: ERP_WRITE (ERP_PNL_WRITE) in */
    uint8_t mxr_reply[MXR_FRAME];
    PnlPort pport;                  /* the panel: its port, armed by its scan's samples */
    bool jog;
    Jog jg;
    uint8_t jog_reply[JOG_FRAME];
    uint32_t supply_seen;           /* the supply's cycles as of this device's last reset */
    Erp erp;
    QEMUTimer *erp_timer;
    QEMUBH *erp_resume;
    QEMUTimer *erp_restart;         /* host time: the machine is stopped meanwhile */
    bool restarting;                /* a reset asked for the supply's return */
    bool resume;                    /* and the machine to run after it */
    uint32_t last_frames;           /* accepted power-off commands */
    uint32_t periods;
    /* what the SoC sent, on its way to the peer */
    Fifo8 outbox;
    guint outbox_watch;
    uint32_t dropped;
};

/* The power controller's side lines from byte 108 of its last frame and ERP_CONT (erp.h):
 * the request line on "ready", the write lines on "write-lines" */
static void xz_erp_lines(XzMcuState *s)
{
    qemu_set_irq(s->ready, erp_req(&s->erp, s->cont));
    qemu_set_irq(s->write_line, erp_write(&s->erp, s->cont));
}

static void xz_mcu_update_ready(XzMcuState *s)
{
    if (s->jog) {
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        int64_t next = jog_next(&s->jg, now);

        qemu_set_irq(s->ready, !jog_ready(&s->jg, now));
        if (next == INT64_MAX) {
            timer_del(s->mxr_timer);
        } else {
            timer_mod(s->mxr_timer, next);
        }
        return;
    }
    if (s->mixer) {
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        int64_t next = mxr_next(&s->mxr);

        /* low: ready */
        qemu_set_irq(s->ready, !mxr_ready(&s->mxr, now));
        if (!mxr_ready(&s->mxr, now) && s->mxr.busy_until < next) {
            next = s->mxr.busy_until;
        }
        if (next == MXR_NEVER) {
            timer_del(s->mxr_timer);
        } else {
            timer_mod(s->mxr_timer, next);
        }
        return;
    }
    if (s->power_controller) {
        xz_erp_lines(s);
        return;
    }
    /* the panel: its request line never moves as the deck runs */
    qemu_set_irq(s->ready, 0);
}

/* The mixer's standby done holds the DSP in reset: the DSP drives both links' clocks, so the
 * sound path's far end stops clocking them; the supply's return releases them */
static void xz_mxr_dsp(XzMcuState *s)
{
    bool held = s->mixer && s->mxr.state == MXR_STANDBY_DONE;
    Object *sound;

    if (held == s->dsp_held) {
        return;
    }
    s->dsp_held = held;
    sound = object_resolve_path("/machine/sound", NULL);
    if (sound) {
        object_property_set_bool(sound, "clock-1", !held, NULL);
        object_property_set_bool(sound, "clock-2", !held, NULL);
    }
}

static void xz_mxr_timer(void *opaque)
{
    XzMcuState *s = opaque;

    if (s->mixer) {
        mxr_advance(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
        xz_mxr_dsp(s);
    }
    xz_mcu_update_ready(s);
}

/* Hand the peer what it will take now; what it will not take waits for it to read. */
static gboolean xz_mcu_drain(void *do_not_use, GIOCondition cond, void *opaque)
{
    XzMcuState *s = opaque;

    s->outbox_watch = 0;
    while (!fifo8_is_empty(&s->outbox)) {
        uint32_t n;
        const uint8_t *bytes = fifo8_peek_bufptr(&s->outbox, fifo8_num_used(&s->outbox), &n);
        int wrote = qemu_chr_fe_write(&s->chr, bytes, n);

        if (wrote <= 0) {
            s->outbox_watch = qemu_chr_fe_add_watch(&s->chr, G_IO_OUT | G_IO_HUP, xz_mcu_drain, s);
            if (!s->outbox_watch) {
                /* a peer that cannot be waited for: what is queued is lost */
                s->dropped += fifo8_num_used(&s->outbox);
                fifo8_reset(&s->outbox);
            }
            break;
        }
        fifo8_drop(&s->outbox, wrote);
    }
    return G_SOURCE_REMOVE;
}

/* Bytes for the peer: never waited for. With no peer they go nowhere, as before. */
static void xz_mcu_send(XzMcuState *s, const uint8_t *bytes, uint32_t len)
{
    uint32_t room = fifo8_num_free(&s->outbox);

    if (!qemu_chr_fe_backend_connected(&s->chr)) {
        return;
    }
    if (len > room) {
        s->dropped += len - room;
        len = room;
    }
    if (len) {
        fifo8_push_all(&s->outbox, bytes, len);
    }
    if (!s->outbox_watch) {
        xz_mcu_drain(NULL, G_IO_OUT, s);
    }
}

static void xz_mcu_flush(XzMcuState *s)
{
    if (s->out_len) {
        xz_mcu_send(s, s->out, s->out_len);
    }
    s->out_len = 0;
}

/* The power controller's timers and supply: its next deadline set, and the supply's loss
 * made the machine's stop. */
static void xz_jog_settings(XzMcuState *s);

/* How many times the main supply has gone: the controllers on the standby rail reset only
 * when it comes back, not with the SoC */
static uint32_t xz_supply_cycles_n;

uint32_t xz_supply_cycles(void)
{
    return xz_supply_cycles_n;
}

static void xz_erp_update(XzMcuState *s)
{
    int64_t next = erp_next(&s->erp);

    if (!s->erp.supply && s->supply_seen == xz_supply_cycles_n) {
        xz_supply_cycles_n++;
    }

    erp_reply(&s->erp, s->reply);
    if (!s->erp.supply && s->erp.restart && !s->restarting) {
        /* started again: the switch back on while the run ended (the machine held off for
         * the supply's absence), or in standby the second key or the switch; the machine is
         * reset when the controller releases the SoC's reset, and runs after it */
        bool running = runstate_is_running();

        s->restarting = true;
        if (running) {
            qemu_system_vmstop_request_prepare();
            qemu_system_vmstop_request(RUN_STATE_PAUSED);
        }
        timer_mod(s->erp_restart, qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + (running ? ERP_DOWN_MS : ERP_WAKE_MS));
    } else if (!s->erp.supply && !s->erp.restart && runstate_is_running()) {
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
    }
    if (next == ERP_NEVER) {
        timer_del(s->erp_timer);
    } else {
        timer_mod(s->erp_timer, next);
    }
    xz_erp_lines(s);
}

/* ERP_CONT, the SoC's output into the power controller */
static void xz_erp_cont(void *opaque, int n, int level)
{
    XzMcuState *s = XZ_MCU(opaque);

    s->cont = level;
    if (s->power_controller) {
        xz_erp_lines(s);
    }
}

/* ERP_WRITE into the mixer, ERP_PNL_WRITE into the panel */
static void xz_mcu_erp_write(void *opaque, int n, int level)
{
    XzMcuState *s = XZ_MCU(opaque);

    s->erp_write = level;
    s->mxr.erp_write = level;
    s->pnl.write = level;
}

static void xz_erp_restart(void *opaque)
{
    XzMcuState *s = opaque;

    s->resume = true;
    qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
}

static void xz_erp_timer(void *opaque)
{
    XzMcuState *s = opaque;

    erp_advance(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    xz_erp_update(s);
}

static XzHistory history;

static void xz_completed(XzMcuState *s, const uint8_t *data, unsigned size,
                         uint32_t accepted, uint32_t refused)
{
    xz_record(&history, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), xz_supply_cycles(),
              s->event_id, data, size, accepted, refused);
}

/* Format only on a monitor read, outside the transfer path. Absolute ordinals
 * let independent readers identify both overlap and overwritten records. */
char *xz_mcu_events(Object *obj, Error **errp)
{
    static const char digits[] = "0123456789abcdef";
    GString *out = g_string_new(NULL);
    uint64_t first = history.total > XZ_HISTORY ? history.total - XZ_HISTORY : 0;

    for (uint64_t i = first; i < history.total; ++i) {
        const XzEvent *e = xz_event(&history, i);
        g_string_append_printf(out, "%" PRIu64 " %" PRId64 " %u %s %u %u ",
                               i, e->ns, e->generation, e->link, e->accepted, e->refused);
        for (unsigned j = 0; j < e->size; ++j) {
            g_string_append_c(out, digits[e->data[j] >> 4]);
            g_string_append_c(out, digits[e->data[j] & 15]);
        }
        g_string_append_c(out, '\n');
    }
    return g_string_free(out, false);
}

/* A polled microcontroller's select period ended: what the SoC sent in it. */
static void xz_mcu_period(XzMcuState *s)
{
    uint32_t n = MIN(s->pos, XZ_MCU_FRAME);

    if (!n) {
        return;
    }
    s->periods++;
    if (n != s->last_in_len || memcmp(s->in, s->last_in, n)) {
        memcpy(s->last_in, s->in, n);
        s->last_in_len = n;
        xz_mcu_send(s, s->in, n);
    }
    if (s->panel) {
        pnl_frame(&s->pnl, s->in, n);
        xz_completed(s, s->in, n, s->pnl.accepted, s->pnl.refused);
        memcpy(s->reply, s->pnl.reply, PNL_FRAME);
    }
    if (s->power_controller) {
        uint32_t accepted = s->erp.count[ERP_COUNT_ACCEPTED];

        erp_frame(&s->erp, s->in, n, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
        xz_completed(s, s->in, n, s->erp.count[ERP_COUNT_ACCEPTED],
                     s->erp.count[ERP_COUNT_REFUSED]);
        if (s->erp.count[ERP_COUNT_ACCEPTED] != accepted && s->in[ERP_COMMAND_AT] == ERP_POWER_OFF) {
            s->last_frames++;
        }
        xz_erp_update(s);
    }
    s->pos = 0;
}

static uint32_t xz_mcu_transfer(SSIPeripheral *dev, uint32_t val)
{
    XzMcuState *s = XZ_MCU(dev);
    uint8_t miso = 0;

    if (s->has_cs && !s->selected) {
        return 0;
    }
    if (s->panel) {
        uint32_t frames = s->pnl.accepted + s->pnl.refused;

        miso = pnl_port_byte(&s->pport, &s->pnl, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), val);
        s->missed_periods = s->pport.missed;
        if (s->pnl.accepted + s->pnl.refused != frames) {
            xz_completed(s, s->pport.in, PNL_FRAME, s->pnl.accepted, s->pnl.refused);
            /* a frame came in: what the SoC sent goes to the peer when it changed */
            s->periods++;
            if (PNL_FRAME != s->last_in_len || memcmp(s->pport.in, s->last_in, PNL_FRAME)) {
                memcpy(s->last_in, s->pport.in, PNL_FRAME);
                s->last_in_len = PNL_FRAME;
                xz_mcu_send(s, s->pport.in, PNL_FRAME);
            }
            memcpy(s->reply, s->pnl.reply, PNL_FRAME);
        }
        return miso;
    }
    if (s->reply_len) {
        if (s->missed) {
            return 0;
        }
        miso = s->pos < s->reply_len ? s->reply[s->pos] : 0;
        if (s->pos < XZ_MCU_FRAME) {
            s->in[s->pos] = val;
        }
        s->pos++;
        return miso;
    }
    if (s->jog) {
        /* framed by its DMA's count: 148 bytes, whatever the transfers' lengths; while its
         * line is high the port is not armed and what is clocked is lost, which also puts
         * the link back in step after a short or bad frame */
        if (s->pos == 0 && !jog_ready(&s->jg, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL))) {
            s->lost++;
            s->lost_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            return 0;
        }
        if (s->pos == 0) {
            jog_reply(&s->jg, s->jog_reply);
        }
        miso = s->jog_reply[s->pos];
        s->in[s->pos++] = val;
        if (s->pos == JOG_FRAME) {
            s->pos = 0;
            s->periods++;
            jog_frame(&s->jg, s->in, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
            xz_completed(s, s->in, JOG_FRAME, s->jg.accepted, s->jg.refused);
            xz_mcu_update_ready(s);
        }
        s->out[s->out_len++] = val;
        if (s->out_len >= 4 && (s->out_len % 4) == 0) {
            xz_mcu_flush(s);
        }
        return miso;
    }
    if (s->mixer) {
        /* framed by its DMA's count: 96 bytes, whatever the transfers' lengths; while its
         * line is high the port is not armed (as a jog's) */
        if (s->pos == 0 && !mxr_ready(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL))) {
            s->lost++;
            s->lost_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            return 0;
        }
        if (s->pos == 0) {
            mxr_reply(&s->mxr, s->mxr_reply);
        }
        miso = s->mxr_reply[s->pos];
        s->in[s->pos++] = val;
        if (s->pos == MXR_FRAME) {
            s->pos = 0;
            s->periods++;
            mxr_frame(&s->mxr, s->in, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
            xz_completed(s, s->in, MXR_FRAME, s->mxr.accepted, s->mxr.refused);
            xz_mxr_dsp(s);
            xz_mcu_update_ready(s);
        }
        s->out[s->out_len++] = val;
        if (s->out_len >= 4 && (s->out_len % 4) == 0) {
            xz_mcu_flush(s);
        }
        return miso;
    }
    return miso;
}

static void xz_mcu_cs(void *opaque, int n, int level)
{
    XzMcuState *s = XZ_MCU(opaque);

    /* an edge, not a write: QEMU's i.MX GPIO drives every output line of its bank again on
     * each write of the bank's data or direction register, a level the line already had among
     * them, which is no select period (the device sees its pin, not the SoC's writes) */
    if (s->selected == !level) {
        return;
    }
    s->selected = !level;
    if (s->panel) {
        /* the panel samples its select in its scan and arms its port from that (pnl.h) */
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

        if (level) {
            pnl_port_release(&s->pport, now);
        } else {
            pnl_port_select(&s->pport, now);
        }
        return;
    }
    if (s->reply_len) {
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

        if (level) {
            if (s->missed) {
                s->missed_periods++;
                s->pos = 0;
            } else {
                xz_mcu_period(s);
            }
            s->released_ns = now;
        } else {
            s->pos = 0;
            s->missed = s->released_ns && now - s->released_ns < XZ_MCU_REARM_NS;
            if (s->power_controller && !s->missed) {
                erp_select(&s->erp);
            }
        }
        return;
    }
    if (level) {
        xz_mcu_flush(s);
    }
}

static int xz_mcu_can_receive(void *opaque)
{
    XzMcuState *s = XZ_MCU(opaque);

    if (s->reply_len) {
        return s->reply_len - s->next_len;
    }
    if (s->mixer) {
        return MXR_FRAME - s->next_len;
    }
    if (s->jog) {
        return JOG_FRAME - s->next_len;
    }
    return 0;
}

static void xz_mcu_receive(void *opaque, const uint8_t *buf, int size)
{
    XzMcuState *s = XZ_MCU(opaque);

    if (s->reply_len) {
        memcpy(s->next + s->next_len, buf, size);
        s->next_len += size;
        if (s->next_len == s->reply_len) {
            s->next_len = 0;
            if (s->panel) {
                /* the panel answers by its firmware: a peer's reply is not used */
            } else if (s->reply_len == ERP_REPLY && mcu_check_frame(s->next, ERP_REPLY)) {
                /* the outside world, as a reply: every input the controller reports */
                erp_set_inputs(&s->erp, s->next, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
                xz_erp_update(s);
            }
        }
        return;
    }
    if (s->jog) {
        /* a far end's whole reply, 148 bytes as the transfer is: its first 20 bytes are the
         * jog's inputs, queued one a frame */
        memcpy(s->next + s->next_len, buf, size);
        s->next_len += size;
        if (s->next_len == JOG_FRAME) {
            s->next_len = 0;
            jog_set_inputs(&s->jg, s->next);
        }
        return;
    }
    if (s->mixer) {
        /* a far end's whole reply, 96 bytes as the transfer is: its first 52 bytes are the
         * mixer's inputs, queued one an exchange */
        memcpy(s->next + s->next_len, buf, size);
        s->next_len += size;
        if (s->next_len == MXR_FRAME) {
            s->next_len = 0;
            mxr_set_inputs(&s->mxr, s->next);
        }
        return;
    }
}

static void xz_mcu_reset_hold(Object *obj, ResetType type)
{
    XzMcuState *s = XZ_MCU(obj);

    s->out_len = 0;
    s->selected = false;
    /* the reply is the microcontroller's own state and outlives the SoC's reset */
    s->pos = 0;
    s->last_in_len = 0;
    if (s->power_controller && s->erp_timer && !s->erp.supply) {
        /* the reset after a supply off is the supply coming back */
        erp_power_up(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
        s->restarting = false;
        s->supply_seen = xz_supply_cycles_n;
        xz_erp_update(s);
    }
    if (s->jog && s->supply_seen != xz_supply_cycles_n) {
        s->supply_seen = xz_supply_cycles_n;
        s->pos = 0;
        jog_reset(&s->jg, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), JOG_START_NS);
        xz_jog_settings(s);
    }
    if (s->mixer && s->supply_seen != xz_supply_cycles_n) {
        s->supply_seen = xz_supply_cycles_n;
        s->pos = 0;
        mxr_reset(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), MXR_ARM_NS);
        s->mxr.erp_write = s->erp_write;
        if (s->hold_us) {
            s->mxr.busy_ns = (int64_t)s->hold_us * 1000;
        }
        xz_mxr_dsp(s);
    }
    if (s->panel && s->supply_seen != xz_supply_cycles_n) {
        s->supply_seen = xz_supply_cycles_n;
        pnl_reset(&s->pnl);
        pnl_port_reset(&s->pport, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
        s->pnl.write = s->erp_write;
        memcpy(s->reply, s->pnl.reply, PNL_FRAME);
    }
}

/*
 * The line is raised in the exit phase: the SoC's GPIO block clears its inputs in its own
 * reset, and a level set before that is lost.
 */
static void xz_mcu_reset_exit(Object *obj, ResetType type)
{
    XzMcuState *s = XZ_MCU(obj);

    xz_mcu_update_ready(s);
    if (s->resume) {
        s->resume = false;
        qemu_bh_schedule(s->erp_resume);
    }
}

static void xz_erp_resume(void *opaque)
{
    if (!runstate_is_running()) {
        vm_start();
    }
}

static void xz_erp_get_bool(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    bool value;

    erp_advance(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    xz_erp_update(s);
    value = !strcmp(name, "mute-line") ? s->erp.line_high : !strcmp(name, "supply") ? s->erp.supply :
            !strcmp(name, "switch") ? s->erp.power_switch : !strcmp(name, "fault") ? s->erp.fault :
            !strcmp(name, "lights-dark") ? erp_lights_dark(&s->erp) :
            !strcmp(name, "standby-light") ? erp_standby_light(&s->erp) : s->erp.key;
    visit_type_bool(v, name, &value, errp);
}

static void xz_erp_set_bool(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    bool value;

    if (!visit_type_bool(v, name, &value, errp)) {
        return;
    }
    if (!strcmp(name, "switch")) {
        erp_set_switch(&s->erp, value, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    } else {
        erp_set_key(&s->erp, value);
    }
    xz_erp_update(s);
}

static void xz_erp_get_count(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    uint32_t *count = opaque;
    uint32_t value;

    erp_advance(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    xz_erp_update(s);
    value = *count;
    visit_type_uint32(v, name, &value, errp);
}

static void xz_erp_get_mode(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    uint8_t value = erp_mode(&XZ_MCU(obj)->erp);

    visit_type_uint8(v, name, &value, errp);
}

static char *xz_erp_get_state(Object *obj, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);

    erp_advance(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    xz_erp_update(s);
    return g_strdup(erp_state_name[s->erp.state]);
}

/* for a test, at the machine's start: "running-muted", "running" or "standby" */
static void xz_erp_set_state(Object *obj, const char *value, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    static const ErpState placeable[] = { ERP_RUNNING_MUTED, ERP_RUNNING, ERP_STANDBY };

    for (size_t i = 0; i < ARRAY_SIZE(placeable); i++) {
        if (!strcmp(value, erp_state_name[placeable[i]])) {
            erp_place(&s->erp, placeable[i], qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
            xz_erp_update(s);
            return;
        }
    }
    error_setg(errp, "the power controller is placed only in running-muted, running or standby");
}

/* the mute line's changes, oldest first: "NS:1" (high, outputs on) or "NS:0", in the
 * machine's time, separated by spaces */
static char *xz_erp_get_changes(Object *obj, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    GString *out = g_string_new("");

    erp_advance(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    xz_erp_update(s);
    for (uint32_t i = 0; i < s->erp.log_len; i++) {
        g_string_append_printf(out, "%s%" PRId64 ":%d", i ? " " : "", s->erp.log[i].ns, s->erp.log[i].high);
    }
    return g_string_free(out, false);
}

/* the last accepted frame, in hex; empty before one */
static char *xz_erp_get_last(Object *obj, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    GString *out = g_string_new("");

    if (s->erp.have_last) {
        for (int i = 0; i < ERP_FRAME; i++) {
            g_string_append_printf(out, "%02x", s->erp.last[i]);
        }
    }
    return g_string_free(out, false);
}

/* the 10 s timer: milliseconds left, read; set to start it again with that many left */
static void xz_erp_get_hold(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    int64_t left = s->erp.hold_until - qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    uint32_t value = left > 0 ? left / ERP_MS : 0;

    visit_type_uint32(v, name, &value, errp);
}

static void xz_erp_set_hold(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    uint32_t value;

    if (!visit_type_uint32(v, name, &value, errp)) {
        return;
    }
    erp_hold(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), (int64_t)value * ERP_MS);
    xz_erp_update(s);
}

static void xz_erp_properties(XzMcuState *s)
{
    Object *obj = OBJECT(s);

    object_property_add(obj, "mute-line", "bool", xz_erp_get_bool, NULL, NULL, NULL);
    object_property_add(obj, "supply", "bool", xz_erp_get_bool, NULL, NULL, NULL);
    object_property_add(obj, "fault", "bool", xz_erp_get_bool, NULL, NULL, NULL);
    object_property_add(obj, "lights-dark", "bool", xz_erp_get_bool, NULL, NULL, NULL);
    object_property_add(obj, "standby-light", "bool", xz_erp_get_bool, NULL, NULL, NULL);
    object_property_add(obj, "mode", "uint8", xz_erp_get_mode, NULL, NULL, NULL);
    object_property_add(obj, "switch", "bool", xz_erp_get_bool, xz_erp_set_bool, NULL, NULL);
    object_property_add(obj, "key", "bool", xz_erp_get_bool, xz_erp_set_bool, NULL, NULL);
    object_property_add(obj, "hold-ms", "uint32", xz_erp_get_hold, xz_erp_set_hold, NULL, NULL);
    object_property_add_str(obj, "state", xz_erp_get_state, xz_erp_set_state);
    object_property_add_str(obj, "mute-changes", xz_erp_get_changes, NULL);
    object_property_add_str(obj, "last-frame", xz_erp_get_last, NULL);
    for (int i = 0; i < ERP_COUNT_KINDS; i++) {
        object_property_add(obj, erp_count_name[i], "uint32", xz_erp_get_count, NULL, NULL, &s->erp.count[i]);
    }
}

static char *xz_mxr_get_state(Object *obj, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);

    mxr_advance(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    return g_strdup(mxr_state_name[s->mxr.state]);
}

static bool xz_mxr_get_prepared(Object *obj, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);

    mxr_advance(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    return s->mxr.prepared;
}

/* A jog's settings over its reset: the hold a run chose, the calibration pair in its flash */
static void xz_jog_settings(XzMcuState *s)
{
    if (s->hold_us) {
        s->jg.busy_ns = (int64_t)s->hold_us * 1000;
    }
    jog_set_calibration(&s->jg, s->calibration);
}

/* what a jog's header drives: lights (bit 0 PLAY, 1 CUE, 2 LOOP IN, 3 LOOP OUT), backlight */
static void xz_jog_get_u8(Object *obj, Visitor *v, const char *name, void *opaque, Error **errp)
{
    XzMcuState *s = XZ_MCU(obj);
    uint8_t value = !strcmp(name, "lights") ? jog_lights(&s->jg) : jog_backlight(&s->jg);

    visit_type_uint8(v, name, &value, errp);
}

static bool xz_jog_get_ring(Object *obj, Error **errp)
{
    return jog_ring(&XZ_MCU(obj)->jg);
}

static bool xz_jog_get_dark(Object *obj, Error **errp)
{
    return XZ_MCU(obj)->jg.standby;
}

/* the level of the power controller's line into the panel (ERP_PNL_WRITE), for a test */
static bool xz_pnl_get_write(Object *obj, Error **errp)
{
    return XZ_MCU(obj)->pnl.write;
}

static void xz_pnl_set_write(Object *obj, bool value, Error **errp)
{
    XZ_MCU(obj)->pnl.write = value;
}

static void xz_mcu_realize(SSIPeripheral *dev, Error **errp)
{
    XzMcuState *s = XZ_MCU(dev);

    if (s->reply_len > XZ_MCU_FRAME || (s->reply_len && !s->has_cs)) {
        error_setg(errp, "xz-mcu: a polled microcontroller needs a chip select and a reply of at most %d bytes", XZ_MCU_FRAME);
        return;
    }
    s->event_id = object_get_canonical_path_component(OBJECT(dev));
    fifo8_create(&s->outbox, XZ_MCU_OUTBOX);
    object_property_add_uint32_ptr(OBJECT(dev), "dropped", &s->dropped, OBJ_PROP_FLAG_READ);
    /* for a test: select periods seen, and last frames among them */
    object_property_add_uint32_ptr(OBJECT(dev), "periods", &s->periods, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(OBJECT(dev), "last-frames", &s->last_frames, OBJ_PROP_FLAG_READ);
    /* a polled one: select periods begun before it had re-armed; a gated one: bytes clocked
     * while its port was not armed, and when the last was (the machine's time in ns) */
    object_property_add_uint32_ptr(OBJECT(dev), "missed", &s->missed_periods, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(OBJECT(dev), "lost", &s->lost, OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(OBJECT(dev), "lost-ns", (uint64_t *)&s->lost_ns, OBJ_PROP_FLAG_READ);
    s->power_controller = s->firmware && !strcmp(s->firmware, "erp");
    s->panel = s->firmware && !strcmp(s->firmware, "panel");
    s->mixer = s->firmware && !strcmp(s->firmware, "mixer");
    s->jog = s->firmware && !strcmp(s->firmware, "jog");
    if (!s->power_controller && !s->panel && !s->mixer && !s->jog) {
        error_setg(errp, "xz-mcu: no firmware model named %s", s->firmware ? s->firmware : "(none)");
        return;
    }
    if (s->mixer) {
        if (s->reply_len || s->has_cs) {
            error_setg(errp, "xz-mcu: the mixer is a gated device with no chip select");
            return;
        }
        mxr_reset(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), s->warm ? 0 : MXR_ARM_NS);
        if (s->hold_us) {
            s->mxr.busy_ns = (int64_t)s->hold_us * 1000;
        }
        s->mxr_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_mxr_timer, s);
        object_property_add_str(OBJECT(dev), "state", xz_mxr_get_state, NULL);
        object_property_add_bool(OBJECT(dev), "prepared", xz_mxr_get_prepared, NULL);
        object_property_add_uint32_ptr(OBJECT(dev), "accepted", &s->mxr.accepted, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "handed", &s->mxr.handed, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "carried", &s->mxr.carried, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "refused", &s->mxr.refused, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "bodies", &s->mxr.bodies, OBJ_PROP_FLAG_READ);
    }
    if (s->jog) {
        if (s->reply_len || s->has_cs) {
            error_setg(errp, "xz-mcu: a jog is a gated device with no chip select");
            return;
        }
        jog_reset(&s->jg, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), s->warm ? 0 : JOG_START_NS);
        xz_jog_settings(s);
        s->mxr_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_mxr_timer, s);
        object_property_add_uint32_ptr(OBJECT(dev), "accepted", &s->jg.accepted, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "handed", &s->jg.handed, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "carried", &s->jg.carried, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "refused", &s->jg.refused, OBJ_PROP_FLAG_READ);
        object_property_add(OBJECT(dev), "lights", "uint8", xz_jog_get_u8, NULL, NULL, NULL);
        object_property_add(OBJECT(dev), "backlight", "uint8", xz_jog_get_u8, NULL, NULL, NULL);
        object_property_add_bool(OBJECT(dev), "ring", xz_jog_get_ring, NULL);
        object_property_add_bool(OBJECT(dev), "display-dark", xz_jog_get_dark, NULL);
    }
    if (s->panel) {
        if (s->reply_len != PNL_FRAME) {
            error_setg(errp, "xz-mcu: the panel's reply is %d bytes", PNL_FRAME);
            return;
        }
        pnl_reset(&s->pnl);
        pnl_port_reset(&s->pport, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
        memcpy(s->reply, s->pnl.reply, PNL_FRAME);
        object_property_add_bool(OBJECT(dev), "write", xz_pnl_get_write, xz_pnl_set_write);
        /* select periods answered with zeros because the last one's low fell between two
         * samples ("missed" counts those begun before the port was enabled) */
        object_property_add_uint32_ptr(OBJECT(dev), "unseen", &s->pport.unseen, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "accepted", &s->pnl.accepted, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "refused", &s->pnl.refused, OBJ_PROP_FLAG_READ);
    }
    if (s->power_controller) {
        if (s->reply_len != ERP_REPLY) {
            error_setg(errp, "xz-mcu: the power controller's reply is %d bytes", ERP_REPLY);
            return;
        }
        erp_init(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), 0);
        if (!s->warm) {
            /* a cold start: the controller has just released the SoC's reset */
            erp_power_up(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
        }
        erp_reply(&s->erp, s->reply);
        s->erp_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_erp_timer, s);
        s->erp_resume = qemu_bh_new(xz_erp_resume, s);
        s->erp_restart = timer_new_ms(QEMU_CLOCK_REALTIME, xz_erp_restart, s);
        xz_erp_properties(s);
        object_property_add_uint32_ptr(OBJECT(dev), "handed", &s->erp.handed, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "carried", &s->erp.carried, OBJ_PROP_FLAG_READ);
    }
    qdev_init_gpio_out_named(DEVICE(dev), &s->ready, "ready", 1);
    qdev_init_gpio_out_named(DEVICE(dev), &s->write_line, "write-lines", 1);
    qdev_init_gpio_in_named(DEVICE(dev), xz_erp_cont, "cont", 1);
    qdev_init_gpio_in_named(DEVICE(dev), xz_mcu_erp_write, "erp-write", 1);
    qdev_init_gpio_in_named(DEVICE(dev), xz_mcu_cs, "cs", 1);
    qemu_chr_fe_set_handlers(&s->chr, xz_mcu_can_receive, xz_mcu_receive,
                             NULL, NULL, s, NULL, true);
}

static const Property xz_mcu_properties[] = {
    DEFINE_PROP_CHR("chardev", XzMcuState, chr),
    DEFINE_PROP_BOOL("has-cs", XzMcuState, has_cs, false),
    DEFINE_PROP_UINT32("reply-len", XzMcuState, reply_len, 0),
    DEFINE_PROP_STRING("firmware", XzMcuState, firmware),
    DEFINE_PROP_BOOL("warm", XzMcuState, warm, false),
    DEFINE_PROP_UINT8("calibration", XzMcuState, calibration, 0x44),
    DEFINE_PROP_UINT32("hold-us", XzMcuState, hold_us, 0),
};

static void xz_mcu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    SSIPeripheralClass *k = SSI_PERIPHERAL_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    k->realize = xz_mcu_realize;
    k->transfer = xz_mcu_transfer;
    k->cs_polarity = SSI_CS_NONE;   /* the select input is handled here, per device */
    rc->phases.hold = xz_mcu_reset_hold;
    rc->phases.exit = xz_mcu_reset_exit;
    device_class_set_props(dc, xz_mcu_properties);
}


static const TypeInfo xz_mcu_types[] = {
    {
        .name = TYPE_XZ_MCU,
        .parent = TYPE_SSI_PERIPHERAL,
        .instance_size = sizeof(XzMcuState),
        .class_init = xz_mcu_class_init,
    },
};

DEFINE_TYPES(xz_mcu_types)
