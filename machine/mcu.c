/*
 * Pioneer DJ XDJ-XZ machine: a panel microcontroller on an SPI bus.
 * One device model per file in this directory; xdj-xz.h says how a model is added.
 *
 * Copyright (c) the xzii authors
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
#include "pnl.h"
#include "mxr.h"
#include "jog.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qapi/visitor.h"
#include "system/runstate.h"
#include "system/cpus.h"
#include "xdj-xz.h"

/* ---- a panel microcontroller: an SPI peripheral that is a byte pipe to a chardev ------
 *
 * The SoC is master and clocks bytes; the model knows nothing about frames. Bytes the
 * chardev's peer writes are queued and go out on MISO one per clocked byte (0x00 when the
 * queue is empty); every MOSI byte is written to the chardev. The "ready" output is asserted
 * while bytes are queued: low for the ready lines of the mixer and jog display buses, high
 * ("active-high") for the request lines of the power and panel microcontrollers, as the
 * schematic's pulls have them idle. The peer (the caller, at the socket's far end) owns framing,
 * CRC and timing, the way the microcontroller's firmware does.
 *
 * "cs" is an input for the two devices that have a chip select (active low); the other
 * three have none on the board and are always selected.
 *
 * A polled microcontroller ("reply-len" set: the power and panel ones, which the SoC asks
 * every 2 ms without looking at a line) is not a pipe: it answers every select period with
 * its present reply from the first byte, as the real one does, and zeros after it. The
 * peer sets the reply by writing reply-len bytes; until it has, the reply is zeros. Of
 * what the SoC sends, the peer is handed each select period's bytes only when they differ
 * from the period before, so a frame repeated 500 times a second is one message. The
 * request line is never raised: neither moves on the unit.
 *
 * The power controller (firmware "power") is its firmware (erp.c): it builds its own
 * reply, acts on each frame the SoC sends as erp.h says, and drives the audio outputs' mute
 * line and the SoC's supply. Its supply off stops the machine (a shutdown request; QEMU
 * runs with -no-shutdown, so it waits, as a unit in standby, for a reset and a continue);
 * the reset after it is the supply coming back. The switch back on during the switch's 100 s
 * makes the controller start again by itself: a reset of the machine instead of a stop. Any
 * other reset of the machine is the SoC's alone, which the controller does not see.
 *
 * The panel (firmware "panel") answers as its firmware does (pnl.c): its reply echoes the last
 * accepted frame, one transfer late; a peer's reply is not used, since no control is on this
 * link. Its state, like the power controller's, is reset only when the main supply comes back.
 * The controller's inputs are the outside world's: a peer writing a whole reply (36 bytes)
 * that passes the links' check stands all of them (its first 32 bytes: the switch, the keys,
 * the analogue words), and properties "switch" and "key" move those two. The reply is the
 * inputs with 01 00 at bytes 28 and 29 and its check.
 *
 * Nothing here waits for the peer. What the SoC sent is queued (up to XZ_MCU_OUTBOX bytes)
 * and handed to the socket as the peer reads; a write that waited for a peer that was not
 * reading stopped the whole machine, its timers and its other processors with it, for as
 * long as the peer took. Past the queue's size bytes are dropped and counted ("dropped").
 */

OBJECT_DECLARE_SIMPLE_TYPE(XzMcuState, XZ_MCU)

#define XZ_MCU_FIFO 4096
#define XZ_MCU_OUT 64
#define XZ_MCU_OUTBOX (1024 * 1024)
#define XZ_MCU_FRAME 256

struct XzMcuState {
    SSIPeripheral parent_obj;
    CharFrontend chr;
    Fifo8 miso;
    uint8_t out[XZ_MCU_OUT];
    uint32_t out_len;
    qemu_irq ready;
    bool active_high;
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
    char *firmware;                 /* "power", "panel" or none */
    bool power_controller;
    bool panel;
    Pnl pnl;
    bool mixer;
    Mxr mxr;
    QEMUTimer *mxr_timer;
    uint32_t arm_ms;                /* the mixer's 7 s left at the machine's start */
    uint8_t mxr_reply[MXR_FRAME];
    bool jog;
    Jog jg;
    uint8_t jog_reply[JOG_FRAME];
    uint32_t supply_seen;           /* the supply's cycles as of this device's last reset */
    Erp erp;
    QEMUTimer *erp_timer;
    QEMUBH *erp_resume;
    bool restarting;                /* a reset asked for the supply's return */
    bool resume;                    /* and the machine to run after it */
    uint32_t last_frames;           /* accepted power-off commands */
    uint32_t periods;
    /* what the SoC sent, on its way to the peer */
    Fifo8 outbox;
    guint outbox_watch;
    uint32_t dropped;
};

static void xz_mcu_update_ready(XzMcuState *s)
{
    bool queued = !fifo8_is_empty(&s->miso);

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
    qemu_set_irq(s->ready, queued == s->active_high);
}

static void xz_mxr_timer(void *opaque)
{
    XzMcuState *s = opaque;

    if (s->mixer) {
        mxr_advance(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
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
/* How many times the main supply has gone: the controllers on the standby rail reset only
 * when it comes back, not with the SoC */
static uint32_t xz_supply_cycles;

static void xz_erp_update(XzMcuState *s)
{
    int64_t next = erp_next(&s->erp);

    if (!s->erp.supply && s->supply_seen == xz_supply_cycles) {
        xz_supply_cycles++;
    }

    erp_reply(&s->erp, s->reply);
    if (!s->erp.supply && s->erp.restart && !s->restarting) {
        /* started again: the switch back on while the run ended, or in standby the second key
         * or the switch; a stopped machine resumes after the reset */
        s->restarting = true;
        s->resume = !runstate_is_running();
        qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
    } else if (!s->erp.supply && !s->erp.restart && runstate_is_running()) {
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
    }
    if (next == ERP_NEVER) {
        timer_del(s->erp_timer);
    } else {
        timer_mod(s->erp_timer, next);
    }
}

static void xz_erp_timer(void *opaque)
{
    XzMcuState *s = opaque;

    erp_advance(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
    xz_erp_update(s);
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
        memcpy(s->reply, s->pnl.reply, PNL_FRAME);
    }
    if (s->power_controller) {
        uint32_t accepted = s->erp.count[ERP_COUNT_ACCEPTED];

        erp_frame(&s->erp, s->in, n, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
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
    if (s->reply_len) {
        miso = s->pos < s->reply_len ? s->reply[s->pos] : 0;
        if (s->pos < XZ_MCU_FRAME) {
            s->in[s->pos] = val;
        }
        s->pos++;
        return miso;
    }
    if (s->jog) {
        /* framed by its DMA's count: 148 bytes, whatever the transfers' lengths */
        if (s->pos == 0) {
            jog_reply(&s->jg, s->jog_reply);
        }
        miso = s->jog_reply[s->pos];
        s->in[s->pos++] = val;
        if (s->pos == JOG_FRAME) {
            s->pos = 0;
            s->periods++;
            jog_frame(&s->jg, s->in, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
            xz_mcu_update_ready(s);
        }
        s->out[s->out_len++] = val;
        if (s->out_len >= 4 && (s->out_len % 4) == 0) {
            xz_mcu_flush(s);
        }
        return miso;
    }
    if (s->mixer) {
        /* framed by its DMA's count: 96 bytes, whatever the transfers' lengths */
        if (s->pos == 0) {
            mxr_reply(&s->mxr, s->mxr_reply);
        }
        miso = s->mxr_reply[s->pos];
        s->in[s->pos++] = val;
        if (s->pos == MXR_FRAME) {
            s->pos = 0;
            s->periods++;
            mxr_frame(&s->mxr, s->in, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
            xz_mcu_update_ready(s);
        }
        s->out[s->out_len++] = val;
        if (s->out_len >= 4 && (s->out_len % 4) == 0) {
            xz_mcu_flush(s);
        }
        return miso;
    }
    if (!fifo8_is_empty(&s->miso)) {
        miso = fifo8_pop(&s->miso);
        if (fifo8_is_empty(&s->miso)) {
            xz_mcu_update_ready(s);
        }
        qemu_chr_fe_accept_input(&s->chr);
    }
    s->out[s->out_len++] = val;
    /* the stock drivers move 32-bit words: hand them on a word at a time */
    if (s->out_len >= 4 && (s->out_len % 4) == 0) {
        xz_mcu_flush(s);
    }
    return miso;
}

static void xz_mcu_cs(void *opaque, int n, int level)
{
    XzMcuState *s = XZ_MCU(opaque);

    s->selected = !level;
    if (s->reply_len) {
        if (level) {
            xz_mcu_period(s);
        } else {
            s->pos = 0;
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
    return fifo8_num_free(&s->miso);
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
            } else if (!s->power_controller) {
                memcpy(s->reply, s->next, s->reply_len);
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
    fifo8_push_all(&s->miso, buf, size);
    xz_mcu_update_ready(s);
}

static void xz_mcu_reset_hold(Object *obj, ResetType type)
{
    XzMcuState *s = XZ_MCU(obj);

    fifo8_reset(&s->miso);
    s->out_len = 0;
    s->selected = false;
    /* the reply is the microcontroller's own state and outlives the SoC's reset */
    s->pos = 0;
    s->last_in_len = 0;
    if (s->power_controller && s->erp_timer && !s->erp.supply) {
        /* the reset after a supply off is the supply coming back */
        erp_power_up(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL));
        s->restarting = false;
        s->supply_seen = xz_supply_cycles;
        xz_erp_update(s);
    }
    if (s->jog && s->supply_seen != xz_supply_cycles) {
        s->supply_seen = xz_supply_cycles;
        s->pos = 0;
        jog_reset(&s->jg, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), JOG_START_NS);
    }
    if (s->mixer && s->supply_seen != xz_supply_cycles) {
        s->supply_seen = xz_supply_cycles;
        s->pos = 0;
        mxr_reset(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), MXR_ARM_NS);
    }
    if (s->panel && s->supply_seen != xz_supply_cycles) {
        s->supply_seen = xz_supply_cycles;
        pnl_reset(&s->pnl);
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
    fifo8_create(&s->miso, XZ_MCU_FIFO);
    fifo8_create(&s->outbox, XZ_MCU_OUTBOX);
    object_property_add_uint32_ptr(OBJECT(dev), "dropped", &s->dropped, OBJ_PROP_FLAG_READ);
    /* for a test: select periods seen, and last frames among them */
    object_property_add_uint32_ptr(OBJECT(dev), "periods", &s->periods, OBJ_PROP_FLAG_READ);
    object_property_add_uint32_ptr(OBJECT(dev), "last-frames", &s->last_frames, OBJ_PROP_FLAG_READ);
    s->power_controller = s->firmware && !strcmp(s->firmware, "power");
    s->panel = s->firmware && !strcmp(s->firmware, "panel");
    s->mixer = s->firmware && !strcmp(s->firmware, "mixer");
    s->jog = s->firmware && !strcmp(s->firmware, "jog");
    if (s->firmware && !s->power_controller && !s->panel && !s->mixer && !s->jog) {
        error_setg(errp, "xz-mcu: no firmware model named %s", s->firmware);
        return;
    }
    if (s->mixer) {
        if (s->reply_len || s->has_cs) {
            error_setg(errp, "xz-mcu: the mixer is a gated device with no chip select");
            return;
        }
        mxr_reset(&s->mxr, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), (int64_t)s->arm_ms * MXR_MS);
        s->mxr_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_mxr_timer, s);
        object_property_add_str(OBJECT(dev), "state", xz_mxr_get_state, NULL);
        object_property_add_bool(OBJECT(dev), "prepared", xz_mxr_get_prepared, NULL);
        object_property_add_uint32_ptr(OBJECT(dev), "accepted", &s->mxr.accepted, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "refused", &s->mxr.refused, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "bodies", &s->mxr.bodies, OBJ_PROP_FLAG_READ);
    }
    if (s->jog) {
        if (s->reply_len || s->has_cs) {
            error_setg(errp, "xz-mcu: a jog is a gated device with no chip select");
            return;
        }
        jog_reset(&s->jg, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), (int64_t)s->arm_ms * JOG_MS);
        s->mxr_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_mxr_timer, s);
        object_property_add_uint32_ptr(OBJECT(dev), "accepted", &s->jg.accepted, OBJ_PROP_FLAG_READ);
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
        memcpy(s->reply, s->pnl.reply, PNL_FRAME);
        object_property_add_bool(OBJECT(dev), "write", xz_pnl_get_write, xz_pnl_set_write);
        object_property_add_uint32_ptr(OBJECT(dev), "accepted", &s->pnl.accepted, OBJ_PROP_FLAG_READ);
        object_property_add_uint32_ptr(OBJECT(dev), "refused", &s->pnl.refused, OBJ_PROP_FLAG_READ);
    }
    if (s->power_controller) {
        if (s->reply_len != ERP_REPLY) {
            error_setg(errp, "xz-mcu: the power controller's reply is %d bytes", ERP_REPLY);
            return;
        }
        erp_init(&s->erp, qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), 0);
        erp_reply(&s->erp, s->reply);
        s->erp_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, xz_erp_timer, s);
        s->erp_resume = qemu_bh_new(xz_erp_resume, s);
        xz_erp_properties(s);
    }
    qdev_init_gpio_out_named(DEVICE(dev), &s->ready, "ready", 1);
    qdev_init_gpio_in_named(DEVICE(dev), xz_mcu_cs, "cs", 1);
    qemu_chr_fe_set_handlers(&s->chr, xz_mcu_can_receive, xz_mcu_receive,
                             NULL, NULL, s, NULL, true);
}

static const Property xz_mcu_properties[] = {
    DEFINE_PROP_CHR("chardev", XzMcuState, chr),
    DEFINE_PROP_BOOL("has-cs", XzMcuState, has_cs, false),
    DEFINE_PROP_BOOL("active-high", XzMcuState, active_high, false),
    DEFINE_PROP_UINT32("reply-len", XzMcuState, reply_len, 0),
    DEFINE_PROP_STRING("firmware", XzMcuState, firmware),
    DEFINE_PROP_UINT32("arm-ms", XzMcuState, arm_ms, 0),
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
