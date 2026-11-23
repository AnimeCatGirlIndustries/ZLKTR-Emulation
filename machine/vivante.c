/*
 * Pioneer DJ XDJ-XZ machine: stand-ins for the SoC's Vivante graphics cores, the 2D core
 * (GC320) and the 3D core (GC2000). One model, two device types: the cores share the host
 * interface and the front end and differ in what they are and what they execute.
 * One device model per file in this directory; xdj-xz.h says how a model is added.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/arm/fsl-imx6.h"
#include "hw/sysbus.h"
#include "hw/core/cpu.h"
#include "hw/irq.h"
#include "hw/qdev-properties.h"
#include "hw/qdev-properties-system.h"
#include "chardev/char-fe.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qemu/thread.h"
#include "qemu/main-loop.h"
#include "qemu/rcu.h"
#include "qemu/atomic.h"
#include "system/address-spaces.h"
#include "xdj-xz.h"
#include "gc3d.h"

/* ---- the graphics cores: stand-ins for the SoC's Vivante GC320 and GC2000 ----------------
 *
 * QEMU's i.MX6 has no GPU. The deck's program draws through the kernel's etnaviv driver,
 * so this is enough of each core for that driver to bind and for the program's command
 * streams to be executed and checked. Both cores have:
 *
 *   - the host interface the driver touches: identity, clock control and reset, idle
 *     state, the interrupt registers, the version-1 MMU's page table and memory base;
 *   - the front end: it runs the driver's ring from FE_COMMAND_ADDRESS (LOAD_STATE, DRAW_2D,
 *     LINK, WAIT, END, NOP, STALL). The driver adds work by rewriting a WAIT in memory
 *     with no register write, so, as the core does, the front end looks at its WAIT again
 *     on a timer;
 *
 * The 2D core (GC320) has:
 *
 *   - the 2D pixel engine, for what the program emits: clear and bit-blit of 32-bit pixels,
 *     copy, or blended as the unit's core blends: factors zero, one, alpha and one minus
 *     alpha, where a source factor's alpha is the destination's and a destination factor's
 *     is the source's, with the source's colour first multiplied by its own alpha when the
 *     stream asks; clipped. It draws straight into guest memory through the MMU, so the picture the
 *     display stand-in shows is the one the stream made.
 *
 * The 3D core (GC2000) has:
 *
 *   - the 3D pipeline of gc3d.c, for what the program's 3D encoder emits: every state the
 *     stream loads goes to it, DRAW_PRIMITIVES draws, a load of the resolve engine's kicker
 *     resolves. It reads and writes guest memory through the MMU. What it refuses is an
 *     error here, with its reason.
 *
 * Anything else in a stream (another opcode, operation, format, raster operation, blend
 * factor, rotation, the other core's pipe, or a state outside the core's own and the control
 * ranges) is not executed: it is counted in "errors" and logged as a guest error. The
 * counters are QOM properties of /machine/gpu2d and /machine/gpu3d (streams ends are
 * "events"); with a chardev called gpu2d or gpu3d every operation of that core is also
 * written to it as a line of text, for a check that wants the commands themselves.
 *
 * Model, revision and the feature words are the unit's own, as its drivers read them (below),
 * and so are the 3D core's limit registers. What is not the unit's: the chip date and time,
 * which read zero, and the 2D core's limit registers, which read zero here and do not on the
 * unit. The blend's arithmetic is fitted to what the unit's core leaves for the probe's cases
 * (white at alpha 128 over 0x1e88e5 is 0x8ec3f1); other values are not measured
 * (emulator.gpu2d-values). docs/spec/parity.md has the row. The 2D state
 * layout is the etnaviv project's state_2d.xml.h, the one deck/gfx/viv2d.zig encodes from;
 * the rest is the kernel driver's
 * headers.
 */

#define TYPE_XZ_GC "xdj-xz-gc"
OBJECT_DECLARE_TYPE(XzGcState, XzGcClass, XZ_GC)

#define GC_HI_CLOCK_CONTROL     0x000
#define GC_HI_IDLE_STATE        0x004
#define GC_HI_INTR_ACKNOWLEDGE  0x010
#define GC_HI_INTR_ENBL         0x014
#define GC_HI_CHIP_FEATURE      0x01c
#define GC_HI_CHIP_MODEL        0x020
#define GC_HI_CHIP_REV          0x024
#define GC_HI_CHIP_MINOR_0      0x034
#define GC_HI_CHIP_SPECS        0x048
#define GC_HI_CHIP_SPECS_2      0x080
#define GC_HI_CHIP_MINOR_1      0x074
#define GC_HI_CHIP_MINOR_2      0x084
#define GC_HI_CHIP_MINOR_3      0x088
#define GC_MC_MMU_FE_PAGE_TABLE 0x400
#define GC_MC_MMU_PE_PAGE_TABLE 0x408
#define GC_MC_MEMORY_BASE_FE    0x41c
#define GC_MC_MEMORY_BASE_PE    0x428
#define GC_FE_COMMAND_ADDRESS   0x654
#define GC_FE_COMMAND_CONTROL   0x658
#define GC_FE_DMA_DEBUG_STATE   0x660
#define GC_FE_DMA_ADDRESS       0x664
/* the vector core's front end (its command format is another: "FE 2.0") */
#define GC_VG_COMMAND_ADDRESS   0x500
#define GC_VG_COMMAND_CONTROL   0x504
#define GC_VG_OP_END            0x0     /* bits 31..28; an END names an interrupt in bits 4..0 */
#define GC_VG_OP_STATE          0x3     /* count in bits 27..16, first state in bits 15..0, the values follow */
#define GC_VG_STATE_EVENT       0x0e01  /* the event state: its value's bits 4..0 name an interrupt */
#define GC_VG_MAX_COMMANDS      4096

#define GC_CLOCK_SOFT_RESET     0x00001000
#define GC_CLOCK_IDLE_3D        0x00010000
#define GC_CLOCK_IDLE_2D        0x00020000
#define GC_FE_CONTROL_ENABLE    0x00010000

/* What one core is. */
typedef struct XzGcCore {
    const char *type;               /* the device type's name, which messages carry */
    uint32_t model, revision, features, minor[4];
    uint32_t specs, specs_2;        /* the limit registers 0x48 and 0x80 */
    uint32_t pipe;                  /* the value of PIPE_SELECT that is this core's */
    bool has_2d;                    /* the 2D pixel engine, or the 3D pipeline */
    bool vector;                    /* the vector core: its own front end, nothing drawn */
} XzGcCore;

/* The identity of the unit's cores: what the kernel's etnaviv driver reads from each on the
 * unit, which is also what the stock driver records at its start and the etnaviv project's
 * record of the i.MX6 Quad's cores says. Until the board description generates
 * them (build.board-data) these words are declared here for C and in
 * xzii's tests/e2e/emulator/cases/gfx_probe.py and gpu3d.py for the check. */
static const XzGcCore xz_gc320 = {
    .type = TYPE_XZ_GC320,
    .model = 0x00000320,
    .revision = 0x00005007,
    .features = 0xe02c7eca,
    .minor = { 0xc1399eff, 0x020fb2db, 0x00000000, 0x00000000 },
    .pipe = 1,
    .has_2d = true,
};

/* The 3D core's limit registers: the words whose fields, as the kernel's driver decodes them,
 * give the limits that driver reads on the unit: 8 streams, 64 registers, 1024 threads, a vertex cache of 16,
 * 4 shader cores, 2 pixel pipes, a vertex output buffer of 512; 168 constants, and the
 * instruction-count field 0, which both drivers turn into 512 for this revision. */
/* The vector core: nothing of ours uses it and the kernel's etnaviv driver ignores it on the
 * unit ("Ignoring GPU with VG and FE2.0"). It is here because the stock kernel's Galcore
 * starts all three cores and waits on this one's idle register: with nothing at its
 * address every 3.0 kernel stopped in gpu_init (emulator.stock-gpu-stall). It answers its
 * identity, its clock control and idle as the others do after reset; no stream of a vector
 * core is executed. Identity as the unit's drivers read it, like the others'. */
static const XzGcCore xz_gc355 = {
    .type = TYPE_XZ_GC355,
    .model = 0x00000355,
    .revision = 0x00001215,
    .features = 0x1e2c7cc8,
    .minor = { 0x0024207f, 0x00000000, 0x00010104, 0x00000000 },
    .pipe = 2,
    .has_2d = false,
    .vector = true,
};

static const XzGcCore xz_gc2000 = {
    .type = TYPE_XZ_GC2000,
    .model = 0x00002000,
    .revision = 0x00005108,
    .features = 0xe0296cad,
    .minor = { 0xc9799eff, 0x2efbf2d9, 0x00000000, 0x00000000 },
    .specs = 0x94410a68,
    .specs_2 = 0x00a80000,
    .pipe = 0,
    .has_2d = false,
};

/* states, by address */
#define GC_DE_SRC_ADDRESS       0x1200
#define GC_DE_SRC_STRIDE        0x1204
#define GC_DE_SRC_ROTATION      0x1208
#define GC_DE_SRC_CONFIG        0x120c
#define GC_DE_SRC_ORIGIN        0x1210
#define GC_DE_DEST_ADDRESS      0x1228
#define GC_DE_DEST_STRIDE       0x122c
#define GC_DE_DEST_ROTATION     0x1230
#define GC_DE_DEST_CONFIG       0x1234
#define GC_DE_ROP               0x125c
#define GC_DE_CLIP_TOP_LEFT     0x1260
#define GC_DE_CLIP_BOTTOM_RIGHT 0x1264
#define GC_DE_ALPHA_CONTROL     0x127c
#define GC_DE_ALPHA_MODES       0x1280
#define GC_DE_ROT_ANGLE         0x12bc
#define GC_DE_CLEAR_VALUE32     0x12c0
#define GC_DE_COLOR_MULTIPLY    0x12d0
#define GC_MULTIPLY_SRC_PREMULTIPLY 0x00000001
#define GC_GL_PIPE_SELECT       0x3800
#define GC_GL_EVENT             0x3804
#define GC_GL_SEMAPHORE_TOKEN   0x3808
#define GC_GL_FLUSH_CACHE       0x380c
#define GC_GL_FLUSH_MMU         0x3810
#define GC_GL_STALL_TOKEN       0x3c00
#define GC_TS_FLUSH_CACHE       0x1650

#define GC_FORMAT_X8R8G8B8      0x05
#define GC_FORMAT_A8R8G8B8      0x06
#define GC_MMU_START            0x80000000u
#define GC_WAIT_MS              1           /* how often a waiting front end looks again */
#define GC_BURST                65536       /* commands per run, so a ring that never waits cannot hang QEMU */
#define GC_MAX_WIDTH            4096

struct XzGcClass {
    SysBusDeviceClass parent_class;
    const XzGcCore *core;
};

struct XzGcState {
    SysBusDevice parent_obj;
    const XzGcCore *core;
    MemoryRegion mmio;
    qemu_irq irq;
    CharFrontend chr;
    /*
     * The front end runs on a thread of its own, as the real core works beside the
     * processors: started by the register write, it executes the ring holding `lock` and not
     * QEMU's big lock, so a draw stops neither the main loop (the sound path's timer among
     * it) nor a processor. What must be done under the big lock, the interrupt line and the
     * log, it leaves to `bh` on the main loop. The thread touches guest RAM only, never a
     * device region, whose access would take the big lock (xz_gc_ram).
     */
    QemuThread thread;
    QemuMutex lock;
    QemuCond kick;
    bool kicked;
    QEMUBH *bh;
    QemuMutex log_lock;
    GString *log;
    uint32_t hi[0x800 / 4];         /* the host interface, by register */
    uint32_t de[0x100 / 4];         /* the 2D states 0x1200..0x12ff */
    uint32_t intr;                  /* raised by the thread, taken by the processors: atomic */
    uint32_t pc;
    bool running;                   /* started and not ended */
    bool waiting;
    /* the supply of the core's power domain: input line "powered". Without it the core
     * keeps nothing and answers nothing */
    bool powered;
    uint64_t draws, rects, events, errors, unpowered;
    Gc3d gc3d;                      /* the 3D core's pipeline */
};

/* A line for the core's log: kept here and written by the main loop (xz_gc_bh), from
 * whichever thread it comes. */
static void xz_gc_trace(XzGcState *s, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void xz_gc_trace(XzGcState *s, const char *fmt, ...)
{
    va_list ap;

    if (!qemu_chr_fe_backend_connected(&s->chr)) {
        return;
    }
    va_start(ap, fmt);
    qemu_mutex_lock(&s->log_lock);
    g_string_append_vprintf(s->log, fmt, ap);
    qemu_mutex_unlock(&s->log_lock);
    va_end(ap);
    qemu_bh_schedule(s->bh);
}

static void xz_gc_error(XzGcState *s, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void xz_gc_error(XzGcState *s, const char *fmt, ...)
{
    g_autofree char *what = NULL;
    va_list ap;

    va_start(ap, fmt);
    what = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    s->errors++;
    qemu_log_mask(LOG_GUEST_ERROR, "%s: %s\n", s->core->type, what);
    xz_gc_trace(s, "error %s\n", what);
}

/* Under the big lock. */
static void xz_gc_update_irq(XzGcState *s)
{
    qemu_set_irq(s->irq, (qatomic_read(&s->intr) & s->hi[GC_HI_INTR_ENBL / 4]) != 0);
}

/* The main loop's part of the front end's work: the interrupt line as the raised bits now
 * stand, and the log's lines. */
static void xz_gc_bh(void *opaque)
{
    XzGcState *s = opaque;
    g_autofree char *lines = NULL;
    gsize n;

    xz_gc_update_irq(s);
    qemu_mutex_lock(&s->log_lock);
    n = s->log->len;
    lines = g_string_free(s->log, FALSE);
    s->log = g_string_new(NULL);
    qemu_mutex_unlock(&s->log_lock);
    if (n && qemu_chr_fe_backend_connected(&s->chr)) {
        qemu_chr_fe_write_all(&s->chr, (const uint8_t *)lines, n);
    }
}

/* Guest RAM at a physical address, read or written: anything else is refused, so the
 * front end's thread never reaches a device region (whose access takes the big lock). */
static bool xz_gc_ram(hwaddr phys, void *buf, uint32_t len, bool write)
{
    hwaddr xlat, n = len;
    MemoryRegion *mr;

    RCU_READ_LOCK_GUARD();
    mr = address_space_translate(&address_space_memory, phys, &xlat, &n, write, MEMTXATTRS_UNSPECIFIED);
    if (!memory_region_is_ram(mr) || n < len || (write && mr->readonly)) {
        return false;
    }
    return address_space_rw(&address_space_memory, phys, MEMTXATTRS_UNSPECIFIED, buf, len, write) == MEMTX_OK;
}

/* A GPU address to a physical one: below 2 GiB it is an offset from the memory base,
 * above it goes through the single-level page table of physical page addresses. */
static bool xz_gc_translate(XzGcState *s, uint32_t addr, bool pixel, hwaddr *phys)
{
    if (addr < GC_MMU_START) {
        *phys = (hwaddr)s->hi[(pixel ? GC_MC_MEMORY_BASE_PE : GC_MC_MEMORY_BASE_FE) / 4] + addr;
        return true;
    } else {
        uint32_t table = s->hi[(pixel ? GC_MC_MMU_PE_PAGE_TABLE : GC_MC_MMU_FE_PAGE_TABLE) / 4];
        uint32_t pte;

        if (!xz_gc_ram((hwaddr)table + 4 * ((addr - GC_MMU_START) >> 12), &pte, 4, false)) {
            return false;
        }
        *phys = (hwaddr)(le32_to_cpu(pte) & ~0xfffu) + (addr & 0xfff);
        return true;
    }
}

static bool xz_gc_rw(XzGcState *s, uint32_t addr, void *buf, uint32_t len, bool pixel, bool write)
{
    uint8_t *p = buf;

    while (len) {
        uint32_t n = MIN(len, 0x1000 - (addr & 0xfff));
        hwaddr phys;

        if (!xz_gc_translate(s, addr, pixel, &phys) || !xz_gc_ram(phys, p, n, write)) {
            return false;
        }
        addr += n;
        p += n;
        len -= n;
    }
    return true;
}

/* The 3D pipeline's memory: the core's addresses, through the MMU. */
static bool xz_gc3d_read(void *opaque, uint32_t addr, void *buf, uint32_t len)
{
    return xz_gc_rw(opaque, addr, buf, len, true, false);
}

static bool xz_gc3d_write(void *opaque, uint32_t addr, const void *buf, uint32_t len)
{
    return xz_gc_rw(opaque, addr, (void *)buf, len, true, true);
}

static uint8_t *xz_gc3d_map(void *opaque, uint32_t page, bool write)
{
    XzGcState *s = opaque;
    hwaddr phys, xlat, len = 0x1000;
    MemoryRegion *mr;

    if (!xz_gc_translate(s, page, true, &phys)) {
        return NULL;
    }
    /* guest RAM only, a whole page of it: anything else goes through the read and write
     * callbacks. What the pipeline writes this way is its own target, which nothing
     * executes or scans out, so no page is marked dirty for it */
    RCU_READ_LOCK_GUARD();
    mr = address_space_translate(&address_space_memory, phys, &xlat, &len, write, MEMTXATTRS_UNSPECIFIED);
    if (!memory_region_is_ram(mr) || (write && mr->readonly) || len < 0x1000) {
        return NULL;
    }
    return (uint8_t *)memory_region_get_ram_ptr(mr) + xlat;
}

/* After the 3D pipeline ran something: what it refused or could not reach is an error. */
static void xz_gc3d_errors(XzGcState *s, const uint64_t before[GC3D_COUNT_KINDS], const char *what)
{
    if (s->gc3d.count[GC3D_COUNT_REFUSED] != before[GC3D_COUNT_REFUSED]) {
        xz_gc_error(s, "%s refused: %s", what, s->gc3d.reason);
    }
    if (s->gc3d.count[GC3D_COUNT_BUS_ERROR] != before[GC3D_COUNT_BUS_ERROR]) {
        xz_gc_error(s, "%s: an address that is not memory", what);
    }
}

static bool xz_gc_fetch(XzGcState *s, uint32_t addr, uint32_t *word)
{
    uint32_t w;

    if (!xz_gc_rw(s, addr, &w, 4, false, false)) {
        return false;
    }
    *word = le32_to_cpu(w);
    return true;
}

/* A blend factor. `alpha` is the other side's: on the unit's core a source factor is taken
 * from the destination's alpha and a destination factor from the source's (the bits that
 * choose otherwise belong to a feature this core does not have), as the unit's core does
 * (xzii's docs/components/deck/spec/display.md, The 2D core's command streams). */
static uint32_t xz_gc_factor(uint32_t mode, uint32_t alpha, bool *ok)
{
    switch (mode) {
    case 0: return 0;                   /* zero */
    case 1: return 255;                 /* one */
    case 2: return alpha;               /* "normal" */
    case 3: return 255 - alpha;         /* "inversed" */
    default:
        *ok = false;
        return 0;
    }
}

/* A colour times a fraction of 255, as the unit's core does it: the fraction widened so
 * that 255 is a whole, then a shift, with no rounding. Fitted to the unit's answers for the
 * probe's blend cases; the same reference. */
static uint32_t xz_gc_scale(uint32_t c, uint32_t f)
{
    return (c * (f + (f >> 7))) >> 8;
}

/* One rectangle of a DRAW_2D, with the states as they stand. */
static void xz_gc_draw_rect(XzGcState *s, uint32_t tl, uint32_t br)
{
#define DE(a) (s->de[((a) - 0x1200) / 4])
    uint32_t config = DE(GC_DE_DEST_CONFIG);
    uint32_t command = (config >> 12) & 0xf;
    uint32_t format = config & 0x1f;
    int x0 = tl & 0xffff, y0 = tl >> 16, x1 = br & 0xffff, y1 = br >> 16;
    int cx0 = DE(GC_DE_CLIP_TOP_LEFT) & 0x7fff, cy0 = (DE(GC_DE_CLIP_TOP_LEFT) >> 16) & 0x7fff;
    int cx1 = DE(GC_DE_CLIP_BOTTOM_RIGHT) & 0x7fff, cy1 = (DE(GC_DE_CLIP_BOTTOM_RIGHT) >> 16) & 0x7fff;
    uint32_t dst = DE(GC_DE_DEST_ADDRESS), dst_stride = DE(GC_DE_DEST_STRIDE) & 0x3ffff;
    int sx = (DE(GC_DE_SRC_ORIGIN) & 0xffff) - x0, sy = (DE(GC_DE_SRC_ORIGIN) >> 16) - y0;
    static uint32_t drow[GC_MAX_WIDTH], srow[GC_MAX_WIDTH];
    int w, x, y;

    s->rects++;
    if (format != GC_FORMAT_X8R8G8B8 && format != GC_FORMAT_A8R8G8B8) {
        xz_gc_error(s, "draw: destination format 0x%x", format);
        return;
    }
    if (DE(GC_DE_DEST_ROTATION) || DE(GC_DE_SRC_ROTATION) || DE(GC_DE_ROT_ANGLE)) {
        xz_gc_error(s, "draw: rotation");
        return;
    }
    /* the core clips to the clip rectangle */
    x0 = MAX(x0, cx0); y0 = MAX(y0, cy0); x1 = MIN(x1, cx1); y1 = MIN(y1, cy1);
    w = x1 - x0;
    if (w <= 0 || y1 <= y0) {
        return;
    }
    if (w > GC_MAX_WIDTH || (uint32_t)x1 * 4 > dst_stride) {
        xz_gc_error(s, "draw: %d..%d does not fit a row of %u bytes", x0, x1, dst_stride);
        return;
    }

    if (command == 0) {             /* clear */
        uint32_t value = cpu_to_le32(DE(GC_DE_CLEAR_VALUE32));

        for (x = 0; x < w; x++) {
            drow[x] = value;
        }
        for (y = y0; y < y1; y++) {
            if (!xz_gc_rw(s, dst + y * dst_stride + x0 * 4, drow, w * 4, true, true)) {
                xz_gc_error(s, "clear: destination 0x%08x is not memory", dst);
                return;
            }
        }
        xz_gc_trace(s, "clear %d %d %d %d %08x\n", x0, y0, x1, y1, DE(GC_DE_CLEAR_VALUE32));
    } else if (command == 2) {      /* bit blit */
        uint32_t src = DE(GC_DE_SRC_ADDRESS), src_stride = DE(GC_DE_SRC_STRIDE) & 0x3ffff;
        uint32_t src_format = (DE(GC_DE_SRC_CONFIG) >> 24) & 0x1f;
        bool blend = DE(GC_DE_ALPHA_CONTROL) & 1;
        uint32_t modes = DE(GC_DE_ALPHA_MODES);
        uint32_t multiply = DE(GC_DE_COLOR_MULTIPLY);
        bool dst_alpha = format == GC_FORMAT_A8R8G8B8;
        bool ok = true;

        if (src_format != GC_FORMAT_X8R8G8B8 && src_format != GC_FORMAT_A8R8G8B8) {
            xz_gc_error(s, "blit: source format 0x%x", src_format);
            return;
        }
        if ((DE(GC_DE_ROP) & 0xff) != 0xcc) {
            xz_gc_error(s, "blit: raster operation 0x%02x", DE(GC_DE_ROP) & 0xff);
            return;
        }
        if (blend && (modes & ~0x77000000u)) {
            xz_gc_error(s, "blit: alpha modes 0x%08x", modes);
            return;
        }
        /* what a multiply does to a blit that does not blend has not been seen on the unit */
        if ((multiply & ~GC_MULTIPLY_SRC_PREMULTIPLY) || (multiply && !blend)) {
            xz_gc_error(s, "blit: colour multiply modes 0x%08x%s", multiply, blend ? "" : " without a blend");
            return;
        }
        if (sx + x0 < 0 || sy + y0 < 0 || (uint32_t)(sx + x1) * 4 > src_stride) {
            xz_gc_error(s, "blit: source %d..%d does not fit a row of %u bytes", sx + x0, sx + x1, src_stride);
            return;
        }
        for (y = y0; y < y1 && ok; y++) {
            if (!xz_gc_rw(s, src + (sy + y) * src_stride + (sx + x0) * 4, srow, w * 4, true, false) ||
                (blend && !xz_gc_rw(s, dst + y * dst_stride + x0 * 4, drow, w * 4, true, false))) {
                xz_gc_error(s, "blit: source 0x%08x or destination 0x%08x is not memory", src, dst);
                return;
            }
            for (x = 0; x < w && blend; x++) {
                uint32_t from = le32_to_cpu(srow[x]), to = le32_to_cpu(drow[x]), out = 0;
                uint32_t as = src_format == GC_FORMAT_A8R8G8B8 ? from >> 24 : 255;
                uint32_t ad = dst_alpha ? to >> 24 : 255;
                uint32_t fs = xz_gc_factor((modes >> 24) & 7, ad, &ok);
                uint32_t fd = xz_gc_factor((modes >> 28) & 7, as, &ok);
                int shift;

                for (shift = 0; shift < 32; shift += 8) {
                    uint32_t cs = (from >> shift) & 0xff, c;

                    if (multiply & GC_MULTIPLY_SRC_PREMULTIPLY) {
                        cs = xz_gc_scale(cs, as);
                    }
                    c = xz_gc_scale(cs, fs) + xz_gc_scale((to >> shift) & 0xff, fd);
                    out |= MIN(c, 255u) << shift;
                }
                srow[x] = cpu_to_le32(out);
            }
            if (ok && !xz_gc_rw(s, dst + y * dst_stride + x0 * 4, srow, w * 4, true, true)) {
                xz_gc_error(s, "blit: destination 0x%08x is not memory", dst);
                return;
            }
        }
        if (!ok) {
            xz_gc_error(s, "blit: blend factors 0x%08x", modes);
            return;
        }
        xz_gc_trace(s, "blit %d %d %d %d from %d %d %s\n", x0, y0, x1, y1, sx + x0, sy + y0,
                    blend ? "blend" : "copy");
    } else {
        xz_gc_error(s, "draw: operation %u", command);
    }
#undef DE
}

static void xz_gc_load_state(XzGcState *s, uint32_t addr, uint32_t value)
{
    if (s->core->has_2d && addr >= 0x1200 && addr < 0x1300) {
        s->de[(addr - 0x1200) / 4] = value;
        return;
    }
    switch (addr) {
    case GC_GL_EVENT:
        if (value & 0x60) {         /* from the front end or the pixel engine */
            qatomic_or(&s->intr, 1u << (value & 0x1f));
            s->events++;
            xz_gc_trace(s, "event %u\n", value & 0x1f);
            qemu_bh_schedule(s->bh);
        }
        break;
    case GC_GL_PIPE_SELECT:
        if ((value & 1) != s->core->pipe) {
            xz_gc_error(s, "pipe %u selected on a %s core", value & 1, s->core->has_2d ? "2D" : "3D");
        }
        break;
    case GC_TS_FLUSH_CACHE:         /* the driver's, after a 3D stream */
        if (s->core->has_2d) {
            xz_gc_error(s, "state 0x%04x loaded (0x%08x)", addr, value);
        }
        break;
    case GC_GL_SEMAPHORE_TOKEN:
    case GC_GL_FLUSH_CACHE:
    case GC_GL_FLUSH_MMU:           /* the driver's, after it changes the page table */
    case GC_GL_STALL_TOKEN:
    case 0x0000:                    /* the empty loads the reference stream puts after a draw */
        break;
    default:
        if (s->core->has_2d) {
            xz_gc_error(s, "state 0x%04x loaded (0x%08x)", addr, value);
        } else {
            uint64_t before[GC3D_COUNT_KINDS];

            memcpy(before, s->gc3d.count, sizeof(before));
            if (!gc3d_load_state(&s->gc3d, addr, value)) {
                xz_gc_error(s, "state 0x%04x loaded (0x%08x)", addr, value);
            } else if (s->gc3d.count[GC3D_COUNT_RESOLVES] != before[GC3D_COUNT_RESOLVES]) {
                xz_gc_trace(s, "resolve\n");
            }
            xz_gc3d_errors(s, before, "resolve");
        }
    }
}

/* Run the front end from s->pc until it waits, ends or has done a burst. */
static void xz_gc_run(XzGcState *s)
{
    int budget = GC_BURST;

    s->waiting = false;
    while (s->running && budget--) {
        uint32_t w, v, i, n;

        if (!xz_gc_fetch(s, s->pc, &w)) {
            xz_gc_error(s, "front end: 0x%08x is not memory; stopped", s->pc);
            s->running = false;
            return;
        }
        switch (w >> 27) {
        case 1:                     /* LOAD_STATE */
            n = (w >> 16) & 0x3ff;
            n = n ? n : 1024;
            for (i = 0; i < n; i++) {
                if (!xz_gc_fetch(s, s->pc + 4 + 4 * i, &v)) {
                    break;
                }
                xz_gc_load_state(s, ((w & 0xffff) + i) << 2, v);
            }
            s->pc += 4 * ((1 + n + 1) & ~1u);
            break;
        case 2:                     /* END */
            s->running = false;
            return;
        case 3:                     /* NOP */
        case 9:                     /* STALL */
            s->pc += 8;
            break;
        case 4:                     /* DRAW_2D */
            n = (w >> 8) & 0xff;
            if (!s->core->has_2d) {
                xz_gc_error(s, "2D draw of %u rectangles on a 3D core", n);
                s->pc += 8 + 8 * n;
                break;
            }
            if ((w >> 16) & 0x7ff) {
                xz_gc_error(s, "draw with %u words of data", (w >> 16) & 0x7ff);
            }
            s->draws++;
            for (i = 0; i < n; i++) {
                uint32_t tl, br;

                if (!xz_gc_fetch(s, s->pc + 8 + 8 * i, &tl) || !xz_gc_fetch(s, s->pc + 12 + 8 * i, &br)) {
                    break;
                }
                xz_gc_draw_rect(s, tl, br);
            }
            s->pc += 8 + 8 * n;
            break;
        case 7:                     /* WAIT: stay on it and look again later (xz_gc_thread) */
            s->waiting = true;
            return;
        case 8:                     /* LINK */
            if (!xz_gc_fetch(s, s->pc + 4, &v)) {
                v = s->pc;
            }
            s->pc = v;
            break;
        case 5:                     /* DRAW_PRIMITIVES: header, type, start, count */
            if (!s->core->has_2d) {
                uint32_t type, start, count;
                uint64_t before[GC3D_COUNT_KINDS];

                if (!xz_gc_fetch(s, s->pc + 4, &type) || !xz_gc_fetch(s, s->pc + 8, &start) ||
                    !xz_gc_fetch(s, s->pc + 12, &count)) {
                    xz_gc_error(s, "front end: a draw at 0x%08x past memory; stopped", s->pc);
                    s->running = false;
                    return;
                }
                memcpy(before, s->gc3d.count, sizeof(before));
                s->draws++;
                gc3d_draw(&s->gc3d, type, start, count);
                xz_gc_trace(s, "draw3d %u %u %u %" PRIu64 " fragments\n", type, start, count,
                            s->gc3d.count[GC3D_COUNT_FRAGMENTS] - before[GC3D_COUNT_FRAGMENTS]);
                xz_gc3d_errors(s, before, "draw");
                s->pc += 16;
                break;
            }
            /* fall through */
        case 6:                     /* DRAW_INDEXED_PRIMITIVES: five words, padded to six */
        case 12:                    /* DRAW_INSTANCED: four words */
            if (!s->core->has_2d) {
                xz_gc_error(s, "3D draw 0x%08x not executed", w);
                s->pc += (w >> 27) == 6 ? 24 : 16;
                break;
            }
            /* fall through */
        default:
            xz_gc_error(s, "front end: command 0x%08x at 0x%08x; stopped", w, s->pc);
            s->running = false;
            return;
        }
    }
}

/* The front end's thread: it runs the ring while it is running, looks at a WAIT again every
 * millisecond (the driver adds work by rewriting a WAIT in memory with no register write),
 * and sleeps while the front end is stopped. */
static void *xz_gc_thread(void *opaque)
{
    XzGcState *s = opaque;

    rcu_register_thread();
    qemu_mutex_lock(&s->lock);
    for (;;) {
        if (!s->running) {
            if (!s->kicked) {
                qemu_cond_wait(&s->kick, &s->lock);
            }
        } else if (s->waiting && !s->kicked) {
            qemu_cond_timedwait(&s->kick, &s->lock, GC_WAIT_MS);
        }
        s->kicked = false;
        if (s->running) {
            xz_gc_run(s);
        }
    }
    qemu_mutex_unlock(&s->lock);
    rcu_unregister_thread();
    return NULL;
}

/* The vector core's front end, as far as the stock driver's start uses it: the driver points
 * it at a buffer and starts it; the buffer holds state loads, of which the event state raises
 * the interrupt its value names (the driver's start waits for one) and the rest are taken and
 * not acted on, and an END that names an interrupt, which is raised. The buffer's address is a
 * physical one. Anything else in a buffer is counted as an error and stops the run: no
 * vector drawing is modelled. */
static void xz_gc_run_vector(XzGcState *s)
{
    hwaddr addr = s->hi[GC_VG_COMMAND_ADDRESS / 4];
    int budget;

    for (budget = 0; budget < GC_VG_MAX_COMMANDS; budget++) {
        uint32_t word;

        if (address_space_read(&address_space_memory, addr, MEMTXATTRS_UNSPECIFIED, &word, 4) != MEMTX_OK) {
            s->errors++;
            return;
        }
        word = le32_to_cpu(word);
        switch (word >> 28) {
        case GC_VG_OP_STATE: {      /* the header and its values, to a 64-bit boundary */
            uint32_t count = (word >> 16) & 0xfff, first = word & 0xffff, i;

            for (i = 0; i < count; i++) {
                uint32_t value;

                if (first + i != GC_VG_STATE_EVENT) {
                    continue;
                }
                if (address_space_read(&address_space_memory, addr + 4 * (1 + i), MEMTXATTRS_UNSPECIFIED,
                                       &value, 4) != MEMTX_OK) {
                    s->errors++;
                    return;
                }
                qatomic_or(&s->intr, 1u << (le32_to_cpu(value) & 0x1f));
                s->events++;
                xz_gc_update_irq(s);
            }
            addr += 8 * ((1 + count + 1) / 2);
            break;
        }
        case GC_VG_OP_END:
            qatomic_or(&s->intr, 1u << (word & 0x1f));
            s->events++;
            xz_gc_update_irq(s);
            return;
        default:
            s->errors++;
            return;
        }
    }
    s->errors++;
}

/* The front end stopped and its work let go of: once the thread is out of a run (taking
 * its lock waits for that). Under the big lock. */
static void xz_gc_stop(XzGcState *s)
{
    qemu_mutex_lock(&s->lock);
    s->running = false;
    s->waiting = false;
    s->kicked = false;
    memset(s->de, 0, sizeof(s->de));
    qemu_mutex_unlock(&s->lock);
    qatomic_set(&s->intr, 0);
    xz_gc_update_irq(s);
}

/* An access while the core's supply is off: counted, and written to the core's log with
 * the register, the value written and the guest's program counter, so a check that finds
 * the count risen can say what touched the core and from where
 * (emulator.gpu-power-order). */
static void xz_gc_unpowered(XzGcState *s, const char *what, hwaddr addr, uint64_t value)
{
    s->unpowered++;
    xz_gc_trace(s, "unpowered %s 0x%03" PRIx64 " 0x%08" PRIx64 " pc 0x%08" PRIx64 "\n", what, (uint64_t)addr, value,
              current_cpu ? (uint64_t)current_cpu->cc->get_pc(current_cpu) : 0);
}

static uint64_t xz_gc_read(void *opaque, hwaddr addr, unsigned size)
{
    XzGcState *s = opaque;
    uint32_t v;

    if (!s->powered) {
        xz_gc_unpowered(s, "read", addr, 0);
        return 0;
    }
    switch (addr) {
    case GC_HI_CLOCK_CONTROL:
        return s->hi[addr / 4] | GC_CLOCK_IDLE_2D | GC_CLOCK_IDLE_3D;
    case GC_HI_IDLE_STATE:          /* every module idle; the front end only when it is not running */
        return qatomic_read(&s->running) ? 0x7ffffffe : 0x7fffffff;
    case GC_HI_INTR_ACKNOWLEDGE:    /* reading acknowledges */
        v = qatomic_xchg(&s->intr, 0);
        xz_gc_update_irq(s);
        return v;
    case GC_HI_CHIP_FEATURE:
        return s->core->features;
    case GC_HI_CHIP_MODEL:
        return s->core->model;
    case GC_HI_CHIP_REV:
        return s->core->revision;
    case GC_HI_CHIP_MINOR_0:
        return s->core->minor[0];
    case GC_HI_CHIP_MINOR_1:
        return s->core->minor[1];
    case GC_HI_CHIP_MINOR_2:
        return s->core->minor[2];
    case GC_HI_CHIP_MINOR_3:
        return s->core->minor[3];
    case GC_HI_CHIP_SPECS:
        return s->core->specs;
    case GC_HI_CHIP_SPECS_2:
        return s->core->specs_2;
    case GC_FE_DMA_ADDRESS:
        return qatomic_read(&s->pc);
    case GC_FE_DMA_DEBUG_STATE:
        return qatomic_read(&s->waiting) ? 0x12 : 0;
    default:
        return addr < sizeof(s->hi) ? s->hi[addr / 4] : 0;
    }
}

static void xz_gc_write(void *opaque, hwaddr addr, uint64_t value, unsigned size)
{
    XzGcState *s = opaque;

    if (!s->powered) {
        xz_gc_unpowered(s, "write", addr, value);
        return;
    }
    if (addr >= sizeof(s->hi)) {
        return;
    }
    s->hi[addr / 4] = value;
    switch (addr) {
    case GC_HI_CLOCK_CONTROL:
        if (value & GC_CLOCK_SOFT_RESET) {
            xz_gc_stop(s);
        }
        break;
    case GC_HI_INTR_ENBL:
        xz_gc_update_irq(s);
        break;
    case GC_VG_COMMAND_CONTROL:
        if (s->core->vector && value) {
            xz_gc_run_vector(s);
        }
        break;
    case GC_FE_COMMAND_CONTROL:
        if (value & GC_FE_CONTROL_ENABLE) {
            /* the thread takes it from here: the write returns, as on the core */
            qemu_mutex_lock(&s->lock);
            s->pc = s->hi[GC_FE_COMMAND_ADDRESS / 4];
            s->running = true;
            s->waiting = false;
            s->kicked = true;
            qemu_cond_signal(&s->kick);
            qemu_mutex_unlock(&s->lock);
        }
        break;
    }
}

static const MemoryRegionOps xz_gc_ops = {
    .read = xz_gc_read,
    .write = xz_gc_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void xz_gc_reset(DeviceState *dev)
{
    XzGcState *s = XZ_GC(dev);

    xz_gc_stop(s);
    qemu_mutex_lock(&s->lock);
    memset(s->hi, 0, sizeof(s->hi));
    gc3d_reset(&s->gc3d);
    qemu_mutex_unlock(&s->lock);
}

/* The domain's supply goes or comes. What the core held is lost when it goes. */
static void xz_gc_powered(void *opaque, int line, int level)
{
    XzGcState *s = opaque;

    if (s->powered && !level) {
        xz_gc_reset(DEVICE(s));
    }
    s->powered = level;
}

static void xz_gc_realize(DeviceState *dev, Error **errp)
{
    XzGcState *s = XZ_GC(dev);

    s->core = XZ_GC_GET_CLASS(dev)->core;
    /* powered until the power controller says otherwise */
    s->powered = true;
    qdev_init_gpio_in_named(dev, xz_gc_powered, "powered", 1);
    object_property_add_uint64_ptr(OBJECT(dev), "unpowered", &s->unpowered, OBJ_PROP_FLAG_READ);

    memory_region_init_io(&s->mmio, OBJECT(dev), &xz_gc_ops, s, s->core->type, FSL_IMX6_GPU_2D_SIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev), &s->irq);
    gc3d_init(&s->gc3d, s, xz_gc3d_read, xz_gc3d_write, xz_gc3d_map);
    qemu_mutex_init(&s->lock);
    qemu_cond_init(&s->kick);
    qemu_mutex_init(&s->log_lock);
    s->log = g_string_new(NULL);
    s->bh = qemu_bh_new(xz_gc_bh, s);
    qemu_thread_create(&s->thread, s->core->type, xz_gc_thread, s, QEMU_THREAD_DETACHED);
    object_property_add_uint64_ptr(OBJECT(dev), "draws", &s->draws, OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(OBJECT(dev), "rects", &s->rects, OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(OBJECT(dev), "events", &s->events, OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(OBJECT(dev), "errors", &s->errors, OBJ_PROP_FLAG_READ);
}

static const Property xz_gc_properties[] = {
    DEFINE_PROP_CHR("chardev", XzGcState, chr),
};

static void xz_gc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = xz_gc_realize;
    device_class_set_legacy_reset(dc, xz_gc_reset);
    device_class_set_props(dc, xz_gc_properties);
}

static void xz_gc_core_class_init(ObjectClass *klass, const void *data)
{
    XZ_GC_CLASS(klass)->core = data;
}

static const TypeInfo xz_gc_types[] = {
    {
        .name = TYPE_XZ_GC,
        .parent = TYPE_SYS_BUS_DEVICE,
        .abstract = true,
        .instance_size = sizeof(XzGcState),
        .class_size = sizeof(XzGcClass),
        .class_init = xz_gc_class_init,
    },
    {
        .name = TYPE_XZ_GC320,
        .parent = TYPE_XZ_GC,
        .class_init = xz_gc_core_class_init,
        .class_data = &xz_gc320,
    },
    {
        .name = TYPE_XZ_GC2000,
        .parent = TYPE_XZ_GC,
        .class_init = xz_gc_core_class_init,
        .class_data = &xz_gc2000,
    },
    {
        .name = TYPE_XZ_GC355,
        .parent = TYPE_XZ_GC,
        .class_init = xz_gc_core_class_init,
        .class_data = &xz_gc355,
    },
};

DEFINE_TYPES(xz_gc_types)
