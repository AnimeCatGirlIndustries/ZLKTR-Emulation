/*
 * The i.MX6's fuse controller as a QEMU device: the controller of ocotp.c behind a register
 * window. The fuses are a part's own: without property "fuses" the part is the one below;
 * with it, the words come from the file it names, so a unit's values stay outside the tree.
 *
 * The file is text, one word a line: the word's index and its value, both as C integers
 * ("0x0e 0x5dc5287d"); a '#' starts a comment. Words not named are zero.
 *
 * Every counter the controller keeps is a read-only QOM property, "count-<name>"
 * (ocotp_count_name). A reset keeps the fuses and what was programmed into them since the
 * machine started.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/sysbus.h"
#include "hw/qdev-properties.h"
#include "qemu/module.h"
#include "xdj-xz.h"
#include "ocotp.h"

OBJECT_DECLARE_SIMPLE_TYPE(XzOcotpState, XZ_OCOTP)

struct XzOcotpState {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    char *fuses_path;
    Ocotp controller;
};

/*
 * The machine's own part: the words that are the same on every deck, as read off the unit
 * (xz-linux's xz docs, kernel/notes/board-values.md#fuses), and a calibration word that is no
 * unit's (the fuses digest's made-up one, section 4.2: room count 1500, hot count 1320 at
 * 125 C). It has no unique ID, no keys and no Ethernet address, as the unit's fuses hold
 * no address either. MEM1 and MEM2, the memory trims (read on the unit, nonzero), are left 0:
 * a trim may be the part's own, and no client reads them.
 */
static const struct {
    uint8_t word;
    uint32_t value;
} xz_fuses[] = {
    { 0x00, 0x20220003 }, /* LOCK: the tester words locked */
    { 0x03, 0x2002001f }, /* CFG2: silicon revision field 2, four cores */
    { 0x04, 0x00620302 }, /* CFG3: speed grade 2 (996 MHz) */
    { 0x08, 0x000000c0 }, /* MEM0: temperature grade 11, automotive (-40 to 125 C) */
    { 0x0e, 0x5dc5287d }, /* ANA1: temperature calibration, made up */
};

static bool xz_ocotp_load(XzOcotpState *s, uint32_t fuse[OCOTP_WORDS], Error **errp)
{
    g_autofree char *text = NULL;
    g_auto(GStrv) lines = NULL;
    GError *error = NULL;

    memset(fuse, 0, sizeof(uint32_t) * OCOTP_WORDS);
    if (!s->fuses_path) {
        for (size_t i = 0; i < ARRAY_SIZE(xz_fuses); i++) {
            fuse[xz_fuses[i].word] = xz_fuses[i].value;
        }
        return true;
    }
    if (!g_file_get_contents(s->fuses_path, &text, NULL, &error)) {
        error_setg(errp, "fuses: %s", error->message);
        g_error_free(error);
        return false;
    }
    lines = g_strsplit(text, "\n", -1);
    for (int i = 0; lines[i]; i++) {
        char *hash = strchr(lines[i], '#');
        g_auto(GStrv) words = NULL;
        guint64 index, value;

        if (hash) {
            *hash = 0;
        }
        words = g_strsplit_set(g_strstrip(lines[i]), " \t", -1);
        if (!words[0] || !*words[0]) {
            continue;
        }
        /* two words a line, with any run of blanks between them */
        int last = g_strv_length(words) - 1;
        if (last < 1 || !*words[last] ||
            !g_ascii_string_to_unsigned(words[0], 0, 0, OCOTP_WORDS - 1, &index, NULL) ||
            !g_ascii_string_to_unsigned(words[last], 0, 0, UINT32_MAX, &value, NULL)) {
            error_setg(errp, "fuses: %s line %d is not \"<word 0 to 127> <value>\"",
                       s->fuses_path, i + 1);
            return false;
        }
        for (int k = 1; k < last; k++) {
            if (*words[k]) {
                error_setg(errp, "fuses: %s line %d has more than a word and a value",
                           s->fuses_path, i + 1);
                return false;
            }
        }
        fuse[index] = value;
    }
    return true;
}

static uint64_t xz_ocotp_read(void *opaque, hwaddr offset, unsigned size)
{
    XzOcotpState *s = opaque;

    return ocotp_read(&s->controller, offset);
}

static void xz_ocotp_write(void *opaque, hwaddr offset, uint64_t value, unsigned size)
{
    XzOcotpState *s = opaque;

    ocotp_write(&s->controller, offset, value);
}

static const MemoryRegionOps xz_ocotp_ops = {
    .read = xz_ocotp_read,
    .write = xz_ocotp_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void xz_ocotp_reset(DeviceState *dev)
{
    ocotp_reset(&XZ_OCOTP(dev)->controller);
}

static void xz_ocotp_realize(DeviceState *dev, Error **errp)
{
    XzOcotpState *s = XZ_OCOTP(dev);
    uint32_t fuse[OCOTP_WORDS];

    if (!xz_ocotp_load(s, fuse, errp)) {
        return;
    }
    ocotp_power_on(&s->controller, fuse);
    memory_region_init_io(&s->mmio, OBJECT(dev), &xz_ocotp_ops, s, TYPE_XZ_OCOTP, OCOTP_REGION);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    for (int i = 0; i < OCOTP_COUNT_KINDS; i++) {
        g_autofree char *name = g_strdup_printf("count-%s", ocotp_count_name[i]);

        object_property_add_uint32_ptr(OBJECT(dev), name, &s->controller.count[i],
                                       OBJ_PROP_FLAG_READ);
    }
}

static const Property xz_ocotp_properties[] = {
    DEFINE_PROP_STRING("fuses", XzOcotpState, fuses_path),
};

static void xz_ocotp_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_ocotp_realize;
    device_class_set_legacy_reset(dc, xz_ocotp_reset);
    device_class_set_props(dc, xz_ocotp_properties);
    dc->desc = "i.MX6 fuse controller (OCOTP)";
}

static const TypeInfo xz_ocotp_types[] = {
    {
        .name = TYPE_XZ_OCOTP,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(XzOcotpState),
        .class_init = xz_ocotp_class_init,
    },
};

DEFINE_TYPES(xz_ocotp_types)
