/*
 * The i.MX6's NAND controller and its BCH block as one QEMU device, with the deck's NAND
 * chip on chip select 0: the controller of gpmi.c, the BCH block of bch.c and the chip of
 * nand.c behind two register windows and two interrupt lines, attached to channel 0 of
 * the DMA engine (apbh_dev.c).
 *
 * The chip's cells are a file when the property "image" names one: 276,824,064 bytes,
 * every page its 2048 data bytes then its 64 spare bytes, mapped shared so that what the
 * guest programs and erases is in the file. With no image the chip is blank and forgets.
 *
 * Counters are read-only QOM properties: "count-<name>" for the controller's
 * (gpmi_count_name), "chip-<name>" for the chip's (nand_count_name) and "bch-<name>"
 * (bch_count_name); "chip-last-refused" is the opcode the chip last counted as unknown or
 * unimplemented. "bch-stat-<name>" (bch_stat_name) count the BCH block's work: pages
 * decoded and encoded, blocks clean, corrected, uncorrectable and erased, bits corrected.
 *
 * Faults (nand.h, NandFault) are armed through the property "fault", at start
 * (-global xdj-xz-gpmi.fault=...) or while the machine runs (QMP qom-set on /machine/gpmi):
 *
 *     <kind> <operation> <first page>[-<last page>] [skip=N] [times=N|always] [keep=N] [release=MS]
 *
 * kind: fail, stuck, cut; operation: read, program, erase; several separated by ';';
 * "clear" disarms them all. skip and keep default to 0, times to 1; release is the
 * milliseconds a stuck chip takes to be ready by itself, by default never. Reading the property
 * gives what is armed. "fault-fired-<kind>" count the firings. A power-cut fault resets
 * the machine, which is a power cycle of the chip with the cells as the cut left them;
 * under -no-reboot QEMU exits instead. Memory, the pad registers, GPR10 and the PMIC keep their
 * contents over that reset, which they would not over a real loss of power.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include <sys/mman.h>
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qemu/cutils.h"
#include "system/runstate.h"
#include "xdj-xz.h"
#include "gpmi.h"
#include "bch.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzGpmiState, XZ_GPMI)

struct XzGpmiState {
    SysBusDevice parent_obj;
    MemoryRegion gpmi_mmio;
    MemoryRegion bch_mmio;
    qemu_irq bch_irq;
    qemu_irq gpmi_irq;
    DeviceState *apbh;
    char *image_path;
    QEMUTimer ready_timer;
    Gpmi gpmi;
    Bch bch;
    Nand chip;
    NandFaults faults;
    uint8_t *image;
};

static void xz_gpmi_lines(XzGpmiState *s)
{
    qemu_set_irq(s->bch_irq, bch_irq(&s->bch));
    qemu_set_irq(s->gpmi_irq, gpmi_irq(&s->gpmi));
}

static uint64_t xz_gpmi_now(void *opaque)
{
    return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
}

/* the chip is busy until `when`: let a chain that waits for it go on then */
static void xz_gpmi_wait_until(void *opaque, uint64_t when)
{
    XzGpmiState *s = opaque;

    timer_mod(&s->ready_timer, when);
}

static void xz_gpmi_ready(void *opaque)
{
    XzGpmiState *s = opaque;

    xz_apbh_poke(s->apbh, 0);
    xz_gpmi_lines(s);
}

/* an operation of the BCH block has ended inside a DMA chain: its line may have changed */
static void xz_gpmi_lines_changed(void *opaque)
{
    xz_gpmi_lines(opaque);
}

/* a power-cut fault fired: the machine loses power and comes up again */
static void xz_gpmi_power_lost(void *opaque)
{
    qemu_system_reset_request(SHUTDOWN_CAUSE_GUEST_RESET);
}

static const GpmiHost xz_gpmi_host = {
    .now = xz_gpmi_now,
    .wait_until = xz_gpmi_wait_until,
    .lines = xz_gpmi_lines_changed,
    .power_lost = xz_gpmi_power_lost,
};

/* ---- the "fault" property ---- */

static const char *const xz_fault_op_name[NAND_BUSY_KINDS] = {
    [NAND_BUSY_READ] = "read",
    [NAND_BUSY_PROGRAM] = "program",
    [NAND_BUSY_ERASE] = "erase",
};

static bool xz_fault_number(const char *text, uint32_t *value)
{
    const char *end;
    uint64_t v;

    if (qemu_strtou64(text, &end, 0, &v) || *end || v > UINT32_MAX) {
        return false;
    }
    *value = (uint32_t)v;
    return true;
}

/* One fault from its text. False with errp set when the text is not a fault. */
static bool xz_fault_parse(const char *text, NandFault *f, Error **errp)
{
    g_auto(GStrv) word = g_strsplit_set(text, " \t", -1);
    uint32_t number;
    int have = 0;

    *f = (NandFault){ .times = 1 };
    for (int i = 0; word[i]; i++) {
        const char *w = word[i];

        if (!*w) {
            continue;
        }
        switch (have++) {
        case 0:
            for (int k = NAND_FAULT_NONE + 1; k < NAND_FAULT_KINDS; k++) {
                if (!strcmp(w, nand_fault_name[k])) {
                    f->kind = k;
                }
            }
            if (f->kind == NAND_FAULT_NONE) {
                error_setg(errp, "NAND fault: no kind \"%s\" (fail, stuck, cut)", w);
                return false;
            }
            break;
        case 1:
            f->op = NAND_BUSY_KINDS;
            for (int k = 0; k < NAND_BUSY_KINDS; k++) {
                if (xz_fault_op_name[k] && !strcmp(w, xz_fault_op_name[k])) {
                    f->op = k;
                }
            }
            if (f->op == NAND_BUSY_KINDS) {
                error_setg(errp, "NAND fault: no operation \"%s\" (read, program, erase)", w);
                return false;
            }
            break;
        case 2: {
            g_auto(GStrv) range = g_strsplit(w, "-", 2);

            if (!xz_fault_number(range[0], &f->first_row) ||
                (range[1] ? !xz_fault_number(range[1], &f->last_row)
                          : (f->last_row = f->first_row, false)) ||
                f->last_row >= NAND_PAGES_MAX) {
                error_setg(errp, "NAND fault: \"%s\" is not a page or a range of pages", w);
                return false;
            }
            break;
        }
        default:
            if (g_str_has_prefix(w, "skip=") && xz_fault_number(w + 5, &f->skip)) {
                break;
            }
            if (g_str_has_prefix(w, "keep=") && xz_fault_number(w + 5, &f->keep)) {
                break;
            }
            if (!strcmp(w, "times=always")) {
                f->times = NAND_FAULT_ALWAYS;
                break;
            }
            if (g_str_has_prefix(w, "times=") && xz_fault_number(w + 6, &f->times)) {
                break;
            }
            if (g_str_has_prefix(w, "release=") && xz_fault_number(w + 8, &number)) {
                f->release_ns = (uint64_t)number * 1000000;
                break;
            }
            error_setg(errp, "NAND fault: no option \"%s\" (skip=N, times=N, times=always, keep=N, "
                       "release=MS)", w);
            return false;
        }
    }
    if (have < 3) {
        error_setg(errp, "NAND fault: \"%s\" needs a kind, an operation and a page", text);
        return false;
    }
    return true;
}

static void xz_gpmi_set_fault(Object *obj, const char *value, Error **errp)
{
    XzGpmiState *s = XZ_GPMI(obj);
    g_auto(GStrv) each = g_strsplit(value, ";", -1);
    NandFault parsed[NAND_FAULT_SLOTS];
    int count = 0;
    bool clear = false;

    /* all of it is read before any of it is armed: a bad line arms nothing */
    for (int i = 0; each[i]; i++) {
        g_autofree char *one = g_strstrip(g_strdup(each[i]));

        if (!*one) {
            continue;
        }
        if (!strcmp(one, "clear")) {
            clear = true;
            count = 0;
            continue;
        }
        if (count == NAND_FAULT_SLOTS) {
            error_setg(errp, "NAND fault: more than %d at once", NAND_FAULT_SLOTS);
            return;
        }
        if (!xz_fault_parse(one, &parsed[count++], errp)) {
            return;
        }
    }
    if (clear) {
        nand_fault_clear(&s->faults);
    }
    for (int i = 0; i < count; i++) {
        if (!nand_fault_arm(&s->faults, &parsed[i])) {
            error_setg(errp, "NAND fault %d of %d not armed: no slot is free, or the model has no "
                       "such fault (a failed or cut read; a first page after the last; times=0)",
                       i + 1, count);
            return;
        }
    }
}

static char *xz_gpmi_get_fault(Object *obj, Error **errp)
{
    XzGpmiState *s = XZ_GPMI(obj);
    GString *text = g_string_new(NULL);

    for (int i = 0; i < NAND_FAULT_SLOTS; i++) {
        const NandFault *f = &s->faults.slot[i];

        if (f->kind == NAND_FAULT_NONE) {
            continue;
        }
        g_string_append_printf(text, "%s%s %s %u-%u skip=%u ", text->len ? "; " : "",
                               nand_fault_name[f->kind], xz_fault_op_name[f->op], f->first_row,
                               f->last_row, f->skip);
        if (f->times == NAND_FAULT_ALWAYS) {
            g_string_append(text, "times=always");
        } else {
            g_string_append_printf(text, "times=%u", f->times);
        }
        g_string_append_printf(text, " keep=%u", f->keep);
        if (f->release_ns) {
            g_string_append_printf(text, " release=%" PRIu64, f->release_ns / 1000000);
        }
    }
    return g_string_free(text, FALSE);
}

static void xz_gpmi_init(Object *obj)
{
    XzGpmiState *s = XZ_GPMI(obj);

    object_property_add_str(obj, "fault", xz_gpmi_get_fault, xz_gpmi_set_fault);
    for (int k = NAND_FAULT_NONE + 1; k < NAND_FAULT_KINDS; k++) {
        g_autofree char *name = g_strdup_printf("fault-fired-%s", nand_fault_name[k]);

        object_property_add_uint32_ptr(obj, name, &s->faults.fired[k], OBJ_PROP_FLAG_READ);
    }
}

static uint64_t xz_gpmi_read(void *opaque, hwaddr offset, unsigned size)
{
    XzGpmiState *s = opaque;

    return gpmi_read(&s->gpmi, offset);
}

static void xz_gpmi_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzGpmiState *s = opaque;

    gpmi_write(&s->gpmi, offset, value);
    xz_gpmi_lines(s);
}

static uint64_t xz_bch_read(void *opaque, hwaddr offset, unsigned size)
{
    XzGpmiState *s = opaque;

    return bch_read(&s->bch, offset);
}

static void xz_bch_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzGpmiState *s = opaque;

    bch_write(&s->bch, offset, value);
    xz_gpmi_lines(s);
}

static const MemoryRegionOps xz_gpmi_ops = {
    .read = xz_gpmi_read,
    .write = xz_gpmi_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static const MemoryRegionOps xz_bch_ops = {
    .read = xz_bch_read,
    .write = xz_bch_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

/* a machine reset is a power cycle of the chip: its cells stay, its state does not */
static void xz_gpmi_reset(DeviceState *dev)
{
    XzGpmiState *s = XZ_GPMI(dev);
    uint32_t chip_counts[NAND_COUNT_KINDS];
    uint32_t last_refused = s->chip.last_refused;

    timer_del(&s->ready_timer);
    memcpy(chip_counts, s->chip.count, sizeof(chip_counts));
    nand_power_on(&s->chip, &nand_mx30lf2g18ac, s->image);
    nand_attach_faults(&s->chip, &s->faults);
    memcpy(s->chip.count, chip_counts, sizeof(chip_counts));
    s->chip.last_refused = last_refused;
    gpmi_reset(&s->gpmi);
    bch_reset(&s->bch);
    xz_gpmi_lines(s);
}

/* The chip's cells: the image file mapped shared, or blank memory. */
static uint8_t *xz_gpmi_map_image(XzGpmiState *s, Error **errp)
{
    size_t size = nand_image_size(&nand_mx30lf2g18ac);
    uint8_t *cells;

    if (s->image_path && s->image_path[0]) {
        int fd = qemu_open(s->image_path, O_RDWR, errp);
        off_t have;

        if (fd < 0) {
            return NULL;
        }
        have = lseek(fd, 0, SEEK_END);
        if (have != (off_t)size) {
            error_setg(errp, "NAND image %s is %lld bytes; the chip is %zu (2048 blocks of 64 "
                       "pages of 2112 bytes)", s->image_path, (long long)have, size);
            close(fd);
            return NULL;
        }
        cells = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        close(fd);
        if (cells == MAP_FAILED) {
            error_setg_errno(errp, errno, "cannot map NAND image %s", s->image_path);
            return NULL;
        }
        return cells;
    }
    cells = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (cells == MAP_FAILED) {
        error_setg_errno(errp, errno, "no memory for a blank NAND chip");
        return NULL;
    }
    memset(cells, 0xff, size);
    return cells;
}

static void xz_gpmi_counters(Object *obj, const char *prefix, const char *const *names,
                             uint32_t *counts, int kinds)
{
    for (int i = 0; i < kinds; i++) {
        g_autofree char *name = g_strdup_printf("%s-%s", prefix, names[i]);

        object_property_add_uint32_ptr(obj, name, &counts[i], OBJ_PROP_FLAG_READ);
    }
}

static void xz_gpmi_realize(DeviceState *dev, Error **errp)
{
    XzGpmiState *s = XZ_GPMI(dev);

    if (!s->apbh) {
        error_setg(errp, "the NAND controller needs its DMA engine (property \"apbh\")");
        return;
    }
    s->image = xz_gpmi_map_image(s, errp);
    if (!s->image) {
        return;
    }
    nand_power_on(&s->chip, &nand_mx30lf2g18ac, s->image);
    nand_attach_faults(&s->chip, &s->faults);
    gpmi_init(&s->gpmi, &xz_gpmi_host, s);
    gpmi_attach(&s->gpmi, 0, &s->chip);
    bch_init(&s->bch, &xz_guest_memory, s);
    gpmi_attach_bch(&s->gpmi, &s->bch);
    timer_init_ns(&s->ready_timer, QEMU_CLOCK_VIRTUAL, xz_gpmi_ready, s);
    xz_apbh_attach(s->apbh, 0, &gpmi_apbh_device, &s->gpmi);

    memory_region_init_io(&s->gpmi_mmio, OBJECT(dev), &xz_gpmi_ops, s, TYPE_XZ_GPMI, GPMI_REGION);
    memory_region_init_io(&s->bch_mmio, OBJECT(dev), &xz_bch_ops, s, TYPE_XZ_GPMI "-bch",
                          BCH_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->gpmi_mmio);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->bch_mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->bch_irq);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->gpmi_irq);

    xz_gpmi_counters(OBJECT(dev), "count", gpmi_count_name, s->gpmi.count, GPMI_COUNT_KINDS);
    xz_gpmi_counters(OBJECT(dev), "chip", nand_count_name, s->chip.count, NAND_COUNT_KINDS);
    xz_gpmi_counters(OBJECT(dev), "bch", bch_count_name, s->bch.count, BCH_COUNT_KINDS);
    xz_gpmi_counters(OBJECT(dev), "bch-stat", bch_stat_name, s->bch.stat, BCH_STAT_KINDS);
    object_property_add_uint32_ptr(OBJECT(dev), "chip-last-refused", &s->chip.last_refused,
                                   OBJ_PROP_FLAG_READ);
}

static const Property xz_gpmi_properties[] = {
    DEFINE_PROP_LINK("apbh", XzGpmiState, apbh, TYPE_XZ_APBH, DeviceState *),
    DEFINE_PROP_STRING("image", XzGpmiState, image_path),
};

static void xz_gpmi_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_gpmi_realize;
    device_class_set_legacy_reset(dc, xz_gpmi_reset);
    device_class_set_props(dc, xz_gpmi_properties);
    dc->desc = "i.MX6 NAND controller (GPMI and BCH) with the deck's NAND chip";
}

static const TypeInfo xz_gpmi_types[] = {
    {
        .name = TYPE_XZ_GPMI,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzGpmiState),
        .instance_init = xz_gpmi_init,
        .class_init = xz_gpmi_class_init,
    },
};

DEFINE_TYPES(xz_gpmi_types)
