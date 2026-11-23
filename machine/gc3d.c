/*
 * The 3D core's pipeline for the GC2000 stand-in: see gc3d.h for what it executes and what
 * it refuses.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "gc3d.h"

#include <math.h>
#ifdef XZ_HOST_TEST
#include <stdio.h>
#endif

/* States, by byte address (the register database's names). */
#define FE_VERTEX_ELEMENT_CONFIG    0x0600
#define FE_VERTEX_ELEMENTS          16
#define FE_VERTEX_STREAMS_BASE_ADDR 0x0680
#define FE_VERTEX_STREAMS_CONTROL   0x06a0
#define VS_OUTPUT_COUNT             0x0804
#define VS_INPUT_COUNT              0x0808
#define VS_OUTPUT                   0x0810
#define VS_INPUT                    0x0820
#define VS_RANGE                    0x085c
#define PA_VIEWPORT_SCALE_X         0x0a00
#define PA_VIEWPORT_SCALE_Y         0x0a04
#define PA_VIEWPORT_OFFSET_X        0x0a0c
#define PA_VIEWPORT_OFFSET_Y        0x0a10
#define PA_SYSTEM_MODE              0x0a28
#define PA_CONFIG                   0x0a34
#define SE_SCISSOR_LEFT             0x0c00
#define SE_SCISSOR_TOP              0x0c04
#define SE_SCISSOR_RIGHT            0x0c08
#define SE_SCISSOR_BOTTOM           0x0c0c
#define PS_OUTPUT_REG               0x1004
#define PS_INPUT_COUNT              0x1008
#define PS_RANGE                    0x101c
#define PE_DEPTH_CONFIG             0x1400
#define PE_STENCIL_CONFIG           0x141c
#define PE_ALPHA_OP                 0x1420
#define PE_ALPHA_CONFIG             0x1428
#define PE_COLOR_FORMAT             0x142c
#define PE_COLOR_STRIDE             0x1434
#define PE_PIPE_COLOR_ADDR          0x1460
#define PE_LOGIC_OP                 0x14a4
#define PE_DITHER                   0x14a8
#define RS_KICKER                   0x1600
#define RS_CONFIG                   0x1604
#define RS_SOURCE_STRIDE            0x160c
#define RS_DEST_STRIDE              0x1614
#define RS_WINDOW_SIZE              0x1620
#define RS_DITHER                   0x1630
#define RS_CLEAR_CONTROL            0x163c
#define RS_FILL_VALUE               0x1640
#define TS_MEM_CONFIG               0x1654
#define RS_EXTRA_CONFIG             0x16a0
#define RS_PIPE_SOURCE_ADDR         0x16c0
#define RS_PIPE_DEST_ADDR           0x16e0
#define RS_PIPE_OFFSET              0x1700
#define TE_SAMPLER_CONFIG0          0x2000
#define TE_SAMPLER_SIZE             0x2040
#define TE_SAMPLER_CONFIG1          0x21c0
#define TE_SAMPLER_LOD_ADDR         0x2400
#define TE_SAMPLER_LINEAR_STRIDE    0x2c00

/* Formats: the resolve engine's and the pixel engine's colour formats, and the texture
 * formats. */
#define FMT_R5G6B5   4
#define FMT_X8R8G8B8 5
#define FMT_A8R8G8B8 6
#define TEX_A8L8     4
#define TEX_A8R8G8B8 7

#define PIPES        2
#define MAX_ROW      4096
#define MAX_VARYINGS 8

typedef struct Vertex {
    float x, y, inv_w;              /* the window position and 1/w */
    float var[MAX_VARYINGS][4];     /* each varying divided by w */
} Vertex;

/* The draw's settings, read and checked once before any triangle. */
typedef struct Draw {
    uint32_t stride, base;
    uint32_t nelem, elem_comps[FE_VERTEX_ELEMENTS], elem_start[FE_VERTEX_ELEMENTS];
    uint32_t vs_first, vs_last, ps_first, ps_last;
    uint32_t vs_in_reg[FE_VERTEX_ELEMENTS], pos_reg, var_reg[MAX_VARYINGS], nvar;
    uint32_t ps_out_reg;
    float scale_x, scale_y, off_x, off_y;
    int32_t left, top, right, bottom;
    uint32_t color_format, color_stride, color_addr[PIPES];
    bool blend;
    /* the fragment shader reads its position (t0): its result can differ pixel to pixel
     * with the same varyings */
    bool reads_position;
    /* an opaque source replaces the destination exactly under this blend */
    bool opaque_replaces;
    /* a fully transparent source leaves the destination exactly as it is under this blend */
    bool transparent_keeps;
    /* The fragment shader is one the core runs without its interpreter: the texel at the
     * first varying (fast_texture), times a constant (fast_tint, its number in fast_constant) */
    bool fast_texture, fast_tint;
    uint32_t fast_constant;
    uint32_t src_color, dst_color, src_alpha, dst_alpha;
} Draw;

static uint32_t st(const Gc3d *g, uint32_t address)
{
    return g->state[address / 4];
}

static bool refuse(Gc3d *g, const char *why)
{
    g->count[GC3D_COUNT_REFUSED]++;
    snprintf(g->reason, sizeof(g->reason), "%s", why);
    return false;
}

static bool mem_read(Gc3d *g, uint32_t address, void *buffer, uint32_t length)
{
    if (!g->read(g->opaque, address, buffer, length)) {
        g->count[GC3D_COUNT_BUS_ERROR]++;
        return false;
    }
    return true;
}

static bool mem_write(Gc3d *g, uint32_t address, const void *buffer, uint32_t length)
{
    if (!g->write(g->opaque, address, buffer, length)) {
        g->count[GC3D_COUNT_BUS_ERROR]++;
        return false;
    }
    return true;
}

/* The host's bytes at `address` for `length` bytes within one page, or NULL. */
static uint8_t *host(Gc3d *g, uint32_t address, uint32_t length, bool write)
{
    uint32_t page = address & ~0xfffu;
    Gc3dPage *p = &g->pages[(address >> 12) % GC3D_PAGES];

    if ((address & 0xfff) + length > 0x1000) {
        return NULL;
    }
    if (p->host == NULL || p->tag != page || (write && !p->write)) {
        uint8_t *h = g->map(g->opaque, page, write);

        if (h == NULL) {
            return NULL;
        }
        p->tag = page;
        p->host = h;
        p->write = write;
    }
    return p->host + (address & 0xfff);
}

/* A read or a write of a few bytes: through the page kept mapped, else the callbacks. */
static bool small_read(Gc3d *g, uint32_t address, void *buffer, uint32_t length)
{
    uint8_t *h = host(g, address, length, false);

    if (h != NULL) {
        memcpy(buffer, h, length);
        return true;
    }
    return mem_read(g, address, buffer, length);
}

static bool small_write(Gc3d *g, uint32_t address, const void *buffer, uint32_t length)
{
    uint8_t *h = host(g, address, length, true);

    if (h != NULL) {
        memcpy(h, buffer, length);
        return true;
    }
    return mem_write(g, address, buffer, length);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_le32(uint8_t *p, uint32_t v)
{
    p[0] = v;
    p[1] = v >> 8;
    p[2] = v >> 16;
    p[3] = v >> 24;
}

static float as_float(uint32_t v)
{
    float f;

    memcpy(&f, &v, sizeof(f));
    return f;
}

/* ---- the resolve engine ---- */

static uint32_t format_bytes(uint32_t format)
{
    switch (format) {
    case FMT_R5G6B5:
        return 2;
    case FMT_X8R8G8B8:
    case FMT_A8R8G8B8:
        return 4;
    default:
        return 0;
    }
}

/* A pixel of `format` at `p` as 0xAARRGGBB. */
static uint32_t to_argb(uint32_t format, const uint8_t *p)
{
    uint32_t v, r, gr, b;

    switch (format) {
    case FMT_R5G6B5:
        v = (uint32_t)p[0] | (uint32_t)p[1] << 8;
        r = (v >> 11) & 31;
        gr = (v >> 5) & 63;
        b = v & 31;
        return 0xff000000u | ((r << 3 | r >> 2) << 16) | ((gr << 2 | gr >> 4) << 8) | (b << 3 | b >> 2);
    case FMT_X8R8G8B8:
        return le32(p) | 0xff000000u;
    default:
        return le32(p);
    }
}

/* 0xAARRGGBB as a pixel of `format`: channels truncated to the format's width, as the
 * unit's resolve engine converts XRGB8888 to RGB565. */
static void from_argb(uint32_t format, uint32_t c, uint8_t *p)
{
    uint32_t v;

    switch (format) {
    case FMT_R5G6B5:
        v = ((c >> 19) & 31) << 11 | ((c >> 10) & 63) << 5 | ((c >> 3) & 31);
        p[0] = v;
        p[1] = v >> 8;
        break;
    default:
        put_le32(p, c);
        break;
    }
}

/* Where a pixel of a drawn target is, in the model's layout (gc3d.h): each pipe holds every
 * other band of four rows, at its own base. */
static uint32_t target_address(const uint32_t base[PIPES], uint32_t stride, uint32_t x, uint32_t y, uint32_t bytes)
{
    uint32_t pipe = (y >> 2) & 1;
    uint32_t row = (y >> 3) * 4 + (y & 3);

    return base[pipe] + row * stride + x * bytes;
}

static void resolve(Gc3d *g)
{
    uint32_t config = st(g, RS_CONFIG), sstride = st(g, RS_SOURCE_STRIDE), dstride = st(g, RS_DEST_STRIDE);
    uint32_t sformat = config & 0x1f, dformat = (config >> 8) & 0x1f;
    uint32_t sbytes = format_bytes(sformat), dbytes = format_bytes(dformat);
    bool stiled = (config >> 7) & 1, smulti = (sstride >> 30) & 1;
    uint32_t window = st(g, RS_WINDOW_SIZE), w = window & 0xffff, h = window >> 16;
    uint32_t clear = st(g, RS_CLEAR_CONTROL), mode = (clear >> 16) & 3;
    uint32_t srow, sbase[PIPES] = { st(g, RS_PIPE_SOURCE_ADDR), st(g, RS_PIPE_SOURCE_ADDR + 4) };
    uint32_t dbase = st(g, RS_PIPE_DEST_ADDR);
    uint8_t in[MAX_ROW * 4], out[MAX_ROW * 4];
    uint32_t p, r, x;

    if (!sbytes || !dbytes) {
        refuse(g, "resolve: a format other than R5G6B5, X8R8G8B8, A8R8G8B8");
        return;
    }
    if (config & (3u << 5 | 1u << 14 | 1u << 29 | 1u << 30)) {
        refuse(g, "resolve: downsampling, a tiled destination, a red-blue swap or a flip");
        return;
    }
    if (stiled != ((sstride >> 31) & 1) || (smulti && !stiled) || (sstride & (1u << 27))) {
        refuse(g, "resolve: a source tiling the model does not take");
        return;
    }
    if (dstride >> 18) {
        refuse(g, "resolve: a tiled or multi-pipe destination");
        return;
    }
    if (mode > 1 || (mode == 1 && (clear & 0xffff) != 0xffff)) {
        refuse(g, "resolve: a clear of some channels or tiles only");
        return;
    }
    if (st(g, RS_EXTRA_CONFIG) || st(g, RS_DITHER) != 0xffffffffu || st(g, RS_DITHER + 4) != 0xffffffffu) {
        refuse(g, "resolve: anti-aliasing, an endian swap or dithering");
        return;
    }
    if (w > MAX_ROW) {
        refuse(g, "resolve: a window wider than 4096");
        return;
    }
    srow = (sstride & 0x3ffff) >> (stiled ? 2 : 0);
    dstride &= 0x3ffff;
    g->count[GC3D_COUNT_RESOLVES]++;
    for (p = 0; p < PIPES; p++) {
        uint32_t offset = st(g, RS_PIPE_OFFSET + 4 * p), ox = offset & 0xffff, oy = offset >> 16;

        for (r = 0; r < h; r++) {
            uint32_t y = oy + r;

            if (mode == 0) {
                uint32_t from = smulti ? target_address(sbase, srow, ox, y, sbytes) : sbase[0] + y * srow + ox * sbytes;

                if (!mem_read(g, from, in, w * sbytes)) {
                    return;
                }
            }
            /* a copy that keeps every byte: the row as it is */
            if (mode == 0 && dbytes == 4 && (sformat == dformat || sformat == FMT_A8R8G8B8)) {
                if (!mem_write(g, dbase + y * dstride + ox * dbytes, in, w * dbytes)) {
                    return;
                }
                continue;
            }
            for (x = 0; x < w; x++) {
                uint32_t c = mode == 1 ? st(g, RS_FILL_VALUE) : to_argb(sformat, in + x * sbytes);

                if (mode == 1 && dbytes == 2) {
                    out[2 * x] = c;
                    out[2 * x + 1] = c >> 8;
                } else {
                    from_argb(dformat, c, out + x * dbytes);
                }
            }
            if (!mem_write(g, dbase + y * dstride + ox * dbytes, out, w * dbytes)) {
                return;
            }
        }
    }
}

/* ---- shaders ---- */

static void fetch(float t[GC3D_TEMPS][4], const uint32_t *uniform, const Gc3dOperand *o, float v[4])
{
    int c;

    for (c = 0; c < 4; c++) {
        uint32_t comp = (o->swiz >> (2 * c)) & 3;
        float x = o->rgroup == 2 ? as_float(uniform[o->reg * 4 + comp]) : t[o->reg][comp];

        if (o->abs) {
            x = fabsf(x);
        }
        v[c] = o->neg ? -x : x;
    }
}

static void wrap_coord(int32_t i, uint32_t n, uint32_t mode, int32_t *out)
{
    if (mode == 0) {
        *out = ((i % (int32_t)n) + (int32_t)n) % (int32_t)n;
    } else {
        *out = i < 0 ? 0 : i >= (int32_t)n ? (int32_t)n - 1 : i;
    }
}

/* A byte as the sampler's value: the same quotients as b / 255.0f, worked out once. */
static float unit(uint8_t b)
{
    static float table[256];
    static bool made;

    if (!made) {
        int i;

        for (i = 0; i < 256; i++) {
            table[i] = i / 255.0f;
        }
        made = true;
    }
    return table[b];
}

static void decode(uint32_t format, const uint8_t *b, float out[4])
{
    if (format == TEX_A8L8) {
        out[0] = out[1] = out[2] = unit(b[0]);
        out[3] = unit(b[1]);
    } else {
        out[0] = unit(b[2]);
        out[1] = unit(b[1]);
        out[2] = unit(b[0]);
        out[3] = unit(b[3]);
    }
}

/* Texels x0 and x1 of row y: one lookup when they are neighbours on one page. */
static bool texel_pair(Gc3d *g, uint32_t format, int32_t x0, int32_t x1, int32_t y, float a[4], float b[4])
{
    uint32_t bytes = format == TEX_A8L8 ? 2 : 4;
    uint32_t row = g->sampler.base + (uint32_t)y * g->sampler.stride;
    uint8_t raw[8], *h = x1 == x0 + 1 ? host(g, row + (uint32_t)x0 * bytes, 2 * bytes, false) : NULL;

    if (h != NULL) {
        decode(format, h, a);
        decode(format, h + bytes, b);
        return true;
    }
    if (!small_read(g, row + (uint32_t)x0 * bytes, raw, bytes) || !small_read(g, row + (uint32_t)x1 * bytes, raw + 4, bytes)) {
        return false;
    }
    decode(format, raw, a);
    decode(format, raw + 4, b);
    return true;
}

static bool texel(Gc3d *g, uint32_t format, int32_t x, int32_t y, float out[4])
{
    uint32_t bytes = format == TEX_A8L8 ? 2 : 4;
    uint8_t b[4];

    if (!small_read(g, g->sampler.base + (uint32_t)y * g->sampler.stride + (uint32_t)x * bytes, b, bytes)) {
        return false;
    }
    decode(format, b, out);
    return true;
}

/* Sampler 0 at (u, v): the checks are made once per draw, in check_sampler. */
static bool sample(Gc3d *g, float u, float v, float out[4])
{
    const Gc3dSampler *sm = &g->sampler;
    uint32_t w = sm->w, h = sm->h, uwrap = sm->uwrap, vwrap = sm->vwrap, filter = sm->filter, format = sm->format;
    int32_t ix, iy;
    int c;

    if (filter == 1) {
        wrap_coord((int32_t)floorf(u * w), w, uwrap, &ix);
        wrap_coord((int32_t)floorf(v * h), h, vwrap, &iy);
        return texel(g, format, ix, iy, out);
    } else {
        float fu = u * w - 0.5f, fv = v * h - 0.5f, a = fu - floorf(fu), b = fv - floorf(fv);
        int32_t x0 = (int32_t)floorf(fu), y0 = (int32_t)floorf(fv), x1, y1;
        float t00[4], t10[4], t01[4], t11[4];

        wrap_coord(x0, w, uwrap, &ix);
        wrap_coord(x0 + 1, w, uwrap, &x1);
        wrap_coord(y0, h, vwrap, &iy);
        wrap_coord(y0 + 1, h, vwrap, &y1);
        if (!texel_pair(g, format, ix, x1, iy, t00, t10) || !texel_pair(g, format, ix, x1, y1, t01, t11)) {
            return false;
        }
        for (c = 0; c < 4; c++) {
            out[c] = (t00[c] * (1 - a) + t10[c] * a) * (1 - b) + (t01[c] * (1 - a) + t11[c] * a) * b;
        }
        return true;
    }
}

/* Check every instruction of a program once per draw: only NOP, MOV, ADD, MUL and, in a
 * fragment shader, TEXLD of sampler 0, with plain operands. */
static bool check_program(Gc3d *g, uint32_t first, uint32_t last, bool fragment, bool *uses_texture)
{
    uint32_t i;

    if (last < first || last >= GC3D_INSTRUCTIONS) {
        return refuse(g, "shader: a range outside the instruction memory");
    }
    for (i = first; i <= last; i++) {
        const uint32_t *w = &g->inst[4 * i];
        uint32_t op = w[0] & 0x3f;

        if (((w[0] >> 6) & 0x1f) || ((w[0] >> 13) & 7) || ((w[2] >> 16) & 1)) {
            return refuse(g, "shader: a condition, a relative destination or an opcode above 63");
        }
        if ((w[1] & 7) || (w[2] & 7) || ((w[2] >> 27) & 7) || ((w[3] >> 25) & 7)) {
            return refuse(g, "shader: a relative operand");
        }
        {
            Gc3dInstruction *d = &g->code[i];
            int k;

            d->op = op;
            d->dreg = (w[0] >> 16) & 0x7f;
            d->comps = (w[0] >> 23) & 0xf;
            d->saturate = (w[0] >> 11) & 1;
            d->tswiz = (w[1] >> 3) & 0xff;
            d->src[0] = (Gc3dOperand){ (w[1] >> 11) & 1, (w[1] >> 30) & 1, (w[1] >> 31) & 1,
                                       (w[1] >> 12) & 0x1ff, (w[1] >> 22) & 0xff, (w[2] >> 3) & 7 };
            d->src[1] = (Gc3dOperand){ (w[2] >> 6) & 1, (w[2] >> 25) & 1, (w[2] >> 26) & 1,
                                       (w[2] >> 7) & 0x1ff, (w[2] >> 17) & 0xff, w[3] & 7 };
            d->src[2] = (Gc3dOperand){ (w[3] >> 3) & 1, (w[3] >> 22) & 1, (w[3] >> 23) & 1,
                                       (w[3] >> 4) & 0x1ff, (w[3] >> 14) & 0xff, (w[3] >> 28) & 7 };
            if (op != 0x00 && d->dreg >= GC3D_TEMPS) {
                return refuse(g, "shader: a destination register above 63");
            }
            for (k = 0; k < 3; k++) {
                const Gc3dOperand *o = &d->src[k];

                if (op != 0x00 && o->use &&
                    ((o->rgroup != 0 && o->rgroup != 2) || (o->rgroup == 0 && o->reg >= GC3D_TEMPS) ||
                     (o->rgroup == 2 && o->reg >= GC3D_UNIFORMS))) {
                    return refuse(g, "shader: an operand other than a temporary or a constant below 168");
                }
            }
        }
        switch (op) {
        case 0x00:
        case 0x01:
        case 0x03:
        case 0x09:
            break;
        case 0x18:
            if (!fragment || (w[0] >> 27)) {
                return refuse(g, "shader: TEXLD outside a fragment shader or of a sampler other than 0");
            }
            *uses_texture = true;
            break;
        default:
            return refuse(g, "shader: an instruction other than NOP, MOV, ADD, MUL, TEXLD");
        }
    }
    return true;
}

static bool run_program(Gc3d *g, uint32_t first, uint32_t last, const uint32_t *uniform, float t[GC3D_TEMPS][4])
{
    uint32_t i;

    for (i = first; i <= last; i++) {
        const Gc3dInstruction *d = &g->code[i];
        float a[4], b[4], r[4];
        int c;

        switch (d->op) {
        case 0x00:
            continue;
        case 0x09:
            fetch(t, uniform, &d->src[2], r);
            break;
        case 0x01:
            fetch(t, uniform, &d->src[0], a);
            fetch(t, uniform, &d->src[2], b);
            for (c = 0; c < 4; c++) {
                r[c] = a[c] + b[c];
            }
            break;
        case 0x03:
            fetch(t, uniform, &d->src[0], a);
            fetch(t, uniform, &d->src[1], b);
            for (c = 0; c < 4; c++) {
                r[c] = a[c] * b[c];
            }
            break;
        default:                    /* TEXLD: sampler 0 at src0.xy, the texel swizzled */
            fetch(t, uniform, &d->src[0], a);
            if (!sample(g, a[0], a[1], b)) {
                return false;
            }
            for (c = 0; c < 4; c++) {
                r[c] = b[(d->tswiz >> (2 * c)) & 3];
            }
            break;
        }
        if (d->saturate) {
            for (c = 0; c < 4; c++) {
                r[c] = r[c] < 0 ? 0 : r[c] > 1 ? 1 : r[c];
            }
        }
        for (c = 0; c < 4; c++) {
            if (d->comps & (1u << c)) {
                t[d->dreg][c] = r[c];
            }
        }
    }
    return true;
}

/* ---- the draw ---- */

static bool check_sampler(Gc3d *g)
{
    uint32_t c0 = st(g, TE_SAMPLER_CONFIG0), size = st(g, TE_SAMPLER_SIZE);
    uint32_t uwrap = (c0 >> 3) & 3, vwrap = (c0 >> 5) & 3, min = (c0 >> 7) & 3, mip = (c0 >> 9) & 3;
    uint32_t mag = (c0 >> 11) & 3, format = (c0 >> 13) & 0x1f;

    if ((c0 & 7) != 2 || ((c0 >> 20) & 3) != 3) {
        return refuse(g, "texture: not 2D in linear layout");
    }
    if ((uwrap != 0 && uwrap != 2) || (vwrap != 0 && vwrap != 2)) {
        return refuse(g, "texture: a wrap other than repeat or clamp to the edge");
    }
    if (mip || min != mag || (mag != 1 && mag != 2)) {
        return refuse(g, "texture: mip levels, or minification unlike magnification");
    }
    if (format != TEX_A8L8 && format != TEX_A8R8G8B8) {
        return refuse(g, "texture: a format other than A8L8 and A8R8G8B8");
    }
    if ((st(g, TE_SAMPLER_CONFIG1) & 0x00777700u) != 0x00321000u) {
        return refuse(g, "texture: a swizzle other than the identity");
    }
    if (!(size & 0xffff) || !(size >> 16)) {
        return refuse(g, "texture: no size");
    }
    return true;
}

static bool blend_factor(uint32_t f)
{
    return f == 0 || f == 1 || f == 4 || f == 5;
}

static bool setup(Gc3d *g, Draw *d)
{
    uint32_t i, nin = st(g, VS_INPUT_COUNT) & 0xff, nout = st(g, VS_OUTPUT_COUNT) & 0xff;
    uint32_t vs_range = st(g, VS_RANGE), ps_range = st(g, PS_RANGE), pa_config = st(g, PA_CONFIG);
    uint32_t format = st(g, PE_COLOR_FORMAT), alpha = st(g, PE_ALPHA_CONFIG);
    bool uses_texture = false, vs_texture = false;

    memset(d, 0, sizeof(*d));
    for (i = 0; i < FE_VERTEX_ELEMENTS; i++) {
        uint32_t e = st(g, FE_VERTEX_ELEMENT_CONFIG + 4 * i), n = (e >> 12) & 3;

        if ((e & 0xf) != 8) {
            return refuse(g, "vertex: an element that is not 32-bit floats");
        }
        d->elem_comps[i] = n ? n : 4;
        d->elem_start[i] = (e >> 16) & 0xff;
        d->nelem = i + 1;
        if (e & 0x80) {
            break;
        }
    }
    if (d->nelem != nin || nin == 0 || nin > FE_VERTEX_ELEMENTS) {
        return refuse(g, "vertex: the elements do not match the vertex shader's inputs");
    }
    d->base = st(g, FE_VERTEX_STREAMS_BASE_ADDR);
    d->stride = st(g, FE_VERTEX_STREAMS_CONTROL) & 0xff;
    for (i = 0; i < nin; i++) {
        d->vs_in_reg[i] = (st(g, VS_INPUT + 4 * (i / 4)) >> (8 * (i % 4))) & 0xff;
    }
    if (nout < 1 || nout - 1 > MAX_VARYINGS) {
        return refuse(g, "vertex shader: no position, or more than eight varyings");
    }
    d->pos_reg = st(g, VS_OUTPUT) & 0xff;
    d->nvar = nout - 1;
    for (i = 0; i < d->nvar; i++) {
        d->var_reg[i] = (st(g, VS_OUTPUT + 4 * ((i + 1) / 4)) >> (8 * ((i + 1) % 4))) & 0xff;
    }
    if ((st(g, PS_INPUT_COUNT) & 0x1f) != nout) {
        return refuse(g, "fragment shader: its inputs do not match the vertex shader's outputs");
    }
    d->vs_first = vs_range & 0xffff;
    d->vs_last = vs_range >> 16;
    d->ps_first = ps_range & 0xffff;
    d->ps_last = ps_range >> 16;
    d->ps_out_reg = st(g, PS_OUTPUT_REG) & 0x3f;
    if (!check_program(g, d->vs_first, d->vs_last, false, &vs_texture) ||
        !check_program(g, d->ps_first, d->ps_last, true, &uses_texture)) {
        return false;
    }
    if (uses_texture && !check_sampler(g)) {
        return false;
    }
    if (uses_texture) {
        uint32_t c0 = st(g, TE_SAMPLER_CONFIG0), size = st(g, TE_SAMPLER_SIZE);

        g->sampler = (Gc3dSampler){ size & 0xffff, size >> 16, (c0 >> 3) & 3, (c0 >> 5) & 3, (c0 >> 11) & 3,
                                    (c0 >> 13) & 0x1f, st(g, TE_SAMPLER_LINEAR_STRIDE), st(g, TE_SAMPLER_LOD_ADDR) };
    }
    if ((st(g, PA_SYSTEM_MODE) & 0x11) != 0x11) {
        return refuse(g, "rasteriser: not pixel centres at half a pixel");
    }
    if (((pa_config >> 12) & 3) != 2 || ((pa_config >> 8) & 3) != 0) {
        return refuse(g, "rasteriser: not solid fill, or culling on");
    }
    if ((st(g, PE_DEPTH_CONFIG) & 3) || (st(g, PE_STENCIL_CONFIG) & 3) || st(g, PE_ALPHA_OP) || st(g, TS_MEM_CONFIG)) {
        return refuse(g, "pixel engine: depth, stencil, alpha test or tile status on");
    }
    if ((st(g, PE_LOGIC_OP) & 0xf) != 0xc || st(g, PE_DITHER) != 0xffffffffu || st(g, PE_DITHER + 4) != 0xffffffffu) {
        return refuse(g, "pixel engine: a logic operation other than copy, or dithering");
    }
    d->color_format = format & 0xf;
    if ((d->color_format != FMT_A8R8G8B8 && d->color_format != FMT_X8R8G8B8) || ((format >> 8) & 0xf) != 0xf ||
        !((format >> 20) & 1)) {
        return refuse(g, "pixel engine: a target that is not 32-bit, supertiled, every channel written");
    }
    d->blend = alpha & 1;
    if (d->blend) {
        d->src_color = (alpha >> 4) & 0xf;
        d->dst_color = (alpha >> 8) & 0xf;
        d->src_alpha = (alpha >> 1) & 1 ? (alpha >> 20) & 0xf : d->src_color;
        d->dst_alpha = (alpha >> 1) & 1 ? (alpha >> 24) & 0xf : d->dst_color;
        if (((alpha >> 12) & 7) || ((alpha >> 28) & 7)) {
            return refuse(g, "pixel engine: a blend equation other than add");
        }
        if (!blend_factor(d->src_color) || !blend_factor(d->dst_color) || !blend_factor(d->src_alpha) ||
            !blend_factor(d->dst_alpha) || ((format >> 16) & 1)) {
            return refuse(g, "pixel engine: a blend factor other than zero, one, source alpha and one minus it");
        }
    }
    d->transparent_keeps = (d->src_color == 0 || d->src_color == 4) && (d->src_alpha == 0 || d->src_alpha == 4) &&
                           (d->dst_color == 1 || d->dst_color == 5) && (d->dst_alpha == 1 || d->dst_alpha == 5);
    d->opaque_replaces = (d->src_color == 1 || d->src_color == 4) && (d->src_alpha == 1 || d->src_alpha == 4) &&
                         (d->dst_color == 0 || d->dst_color == 5) && (d->dst_alpha == 0 || d->dst_alpha == 5);
    for (i = d->ps_first; i <= d->ps_last; i++) {
        const Gc3dInstruction *in = &g->code[i];
        int k;

        for (k = 0; k < 3; k++) {
            if (in->op != 0x00 && in->src[k].use && in->src[k].rgroup == 0 && in->src[k].reg == 0) {
                d->reads_position = true;
            }
        }
    }
    {
        const Gc3dInstruction *a = &g->code[d->ps_first], *b = &g->code[d->ps_last];
        const Gc3dOperand *uv = &a->src[0];
        bool texld = a->op == 0x18 && a->comps == 0xf && !a->saturate && a->tswiz == 0xe4 && uv->use &&
                     uv->rgroup == 0 && uv->reg == 1 && (uv->swiz & 0xf) == 0x4 && !uv->neg && !uv->abs &&
                     d->nvar >= 1;

        if (texld && d->ps_last == d->ps_first && a->dreg == d->ps_out_reg) {
            d->fast_texture = true;
        } else if (texld && d->ps_last == d->ps_first + 1 && b->op == 0x03 && b->comps == 0xf && !b->saturate &&
                   b->dreg == d->ps_out_reg && b->src[0].use && b->src[0].rgroup == 0 &&
                   b->src[0].reg == a->dreg && b->src[0].swiz == 0xe4 && !b->src[0].neg && !b->src[0].abs &&
                   b->src[1].use && b->src[1].rgroup == 2 && b->src[1].swiz == 0xe4 && !b->src[1].neg &&
                   !b->src[1].abs) {
            d->fast_tint = true;
            d->fast_constant = b->src[1].reg;
        }
    }
    d->color_stride = st(g, PE_COLOR_STRIDE);
    d->color_addr[0] = st(g, PE_PIPE_COLOR_ADDR);
    d->color_addr[1] = st(g, PE_PIPE_COLOR_ADDR + 4);
    d->scale_x = (int32_t)st(g, PA_VIEWPORT_SCALE_X) / 65536.0f;
    d->scale_y = (int32_t)st(g, PA_VIEWPORT_SCALE_Y) / 65536.0f;
    d->off_x = (int32_t)st(g, PA_VIEWPORT_OFFSET_X) / 65536.0f;
    d->off_y = (int32_t)st(g, PA_VIEWPORT_OFFSET_Y) / 65536.0f;
    d->left = (int32_t)st(g, SE_SCISSOR_LEFT) >> 16;
    d->top = (int32_t)st(g, SE_SCISSOR_TOP) >> 16;
    d->right = (int32_t)st(g, SE_SCISSOR_RIGHT) >> 16;
    d->bottom = (int32_t)st(g, SE_SCISSOR_BOTTOM) >> 16;
    return true;
}

static bool vertex(Gc3d *g, const Draw *d, uint32_t index, Vertex *v)
{
    float t[GC3D_TEMPS][4] = { { 0 } };
    uint8_t raw[256];
    uint32_t i, c;
    float w;

    if (!small_read(g, d->base + index * d->stride, raw, d->stride)) {
        return false;
    }
    for (i = 0; i < d->nelem; i++) {
        float in[4] = { 0, 0, 0, 1 };

        for (c = 0; c < d->elem_comps[i]; c++) {
            if (d->elem_start[i] + 4 * c + 4 > d->stride) {
                return refuse(g, "vertex: an element past the vertex's stride");
            }
            in[c] = as_float(le32(raw + d->elem_start[i] + 4 * c));
        }
        if (d->vs_in_reg[i] >= GC3D_TEMPS) {
            return refuse(g, "vertex: an input register above 63");
        }
        memcpy(t[d->vs_in_reg[i]], in, sizeof(in));
    }
    if (!run_program(g, d->vs_first, d->vs_last, g->vs_uniform, t)) {
        return false;
    }
    if (d->pos_reg >= GC3D_TEMPS) {
        return refuse(g, "vertex: a position register above 63");
    }
    w = t[d->pos_reg][3];
    if (!(w > 0)) {
        return refuse(g, "vertex: a position with w not above 0 (no clipping is modelled)");
    }
    v->inv_w = 1 / w;
    v->x = t[d->pos_reg][0] * v->inv_w * d->scale_x + d->off_x;
    v->y = t[d->pos_reg][1] * v->inv_w * d->scale_y + d->off_y;
    for (i = 0; i < d->nvar; i++) {
        if (d->var_reg[i] >= GC3D_TEMPS) {
            return refuse(g, "vertex: a varying register above 63");
        }
        for (c = 0; c < 4; c++) {
            v->var[i][c] = t[d->var_reg[i]][c] * v->inv_w;
        }
    }
    return true;
}

static float edge_from(const Vertex *a, const Vertex *b, float px, float py)
{
    return (px - a->x) * (b->y - a->y) - (py - a->y) * (b->x - a->x);
}

/* Which side of the edge from a to b the point is on: always worked from the same end of the
 * edge (the upper, then the left), and negated for the other direction. Two triangles that
 * share an edge list it in opposite directions; worked from each one's own first vertex the
 * two values are not exact opposites in single precision (nor with the compiler's fused
 * multiply-adds), so for a pixel centre on the edge both could fall below zero and neither
 * triangle draw it. Worked from one end they are exact opposites, and the rule below gives
 * the pixel to exactly one. */
static float edge(const Vertex *a, const Vertex *b, float px, float py)
{
    if (a->y > b->y || (a->y == b->y && a->x > b->x)) {
        return -edge_from(b, a, px, py);
    }
    return edge_from(a, b, px, py);
}

/* An edge is drawn where a pixel centre lies on it only on one side of it: of two triangles
 * that share it, exactly one draws the pixel. */
static bool owns(const Vertex *a, const Vertex *b)
{
    float dx = b->x - a->x, dy = b->y - a->y;

    return dy < 0 || (dy == 0 && dx > 0);
}

/* The pixel whose centre is px + 0.5, py + 0.5 is the triangle's (counter-clockwise, area
 * above 0), by the same test and rule as one pixel at a time. */
static bool covers(const Vertex *v0, const Vertex *v1, const Vertex *v2, int32_t px, int32_t py)
{
    float cx = px + 0.5f, cy = py + 0.5f;
    float e0 = edge(v1, v2, cx, cy), e1 = edge(v2, v0, cx, cy), e2 = edge(v0, v1, cx, cy);

    return !(e0 < 0 || e1 < 0 || e2 < 0 || (e0 == 0 && !owns(v1, v2)) || (e1 == 0 && !owns(v2, v0)) ||
             (e2 == 0 && !owns(v0, v1)));
}

static uint32_t unorm8(float c)
{
    c = c < 0 ? 0 : c > 1 ? 1 : c;
    return (uint32_t)floorf(c * 255.0f + 1.0f / 512.0f);
}

static uint32_t factor(uint32_t f, uint32_t sa)
{
    switch (f) {
    case 0:
        return 0;
    case 1:
        return 255;
    case 4:
        return sa;
    default:
        return 255 - sa;
    }
}

/* The fragment shader's colour for the pixel at px, py with these varyings, as bytes. */
static bool shade(Gc3d *g, const Draw *d, int32_t px, int32_t py, const float var[MAX_VARYINGS][4], uint32_t out[4])
{
    float (*t)[4] = g->temps;       /* zeroed once a draw: registers a shader reads before it writes them keep the last fragment's */
    uint32_t i;

    if (d->fast_texture || d->fast_tint) {
        float texel4[4];

        if (!sample(g, var[0][0], var[0][1], texel4)) {
            return false;
        }
        for (i = 0; i < 4; i++) {
            float c = d->fast_tint ? texel4[i] * as_float(g->ps_uniform[d->fast_constant * 4 + i]) : texel4[i];

            out[i] = unorm8(c);
        }
        return true;
    }
    t[0][0] = px + 0.5f;
    t[0][1] = py + 0.5f;
    t[0][3] = 1;
    for (i = 0; i < d->nvar; i++) {
        memcpy(t[i + 1], var[i], sizeof(t[i + 1]));
    }
    if (!run_program(g, d->ps_first, d->ps_last, g->ps_uniform, t)) {
        return false;
    }
    for (i = 0; i < 4; i++) {
        out[i] = unorm8(t[d->ps_out_reg][i]);
    }
    return true;
}

/* A shaded colour into the target at px, py, blended as the draw says. */
static bool store(Gc3d *g, const Draw *d, int32_t px, int32_t py, const uint32_t colour[4])
{
    uint32_t i, s[4], addr = target_address(d->color_addr, d->color_stride, (uint32_t)px, (uint32_t)py, 4);
    uint8_t px4[4];

    memcpy(s, colour, sizeof(s));
    if (d->blend && s[3] == 0 && d->transparent_keeps) {
        g->count[GC3D_COUNT_FRAGMENTS]++;
        return true;
    }
    if (d->blend && !(s[3] == 255 && d->opaque_replaces)) {
        uint32_t dst, dc[4];

        if (!small_read(g, addr, px4, 4)) {
            return false;
        }
        dst = le32(px4);
        dc[0] = (dst >> 16) & 0xff;
        dc[1] = (dst >> 8) & 0xff;
        dc[2] = dst & 0xff;
        dc[3] = dst >> 24;
        for (i = 0; i < 4; i++) {
            uint32_t fs = factor(i == 3 ? d->src_alpha : d->src_color, s[3]);
            uint32_t fd = factor(i == 3 ? d->dst_alpha : d->dst_color, s[3]);
            uint32_t v = (s[i] * fs + dc[i] * fd + 127) / 255;

            s[i] = v > 255 ? 255 : v;
        }
    }
    put_le32(px4, s[3] << 24 | s[0] << 16 | s[1] << 8 | s[2]);
    g->count[GC3D_COUNT_FRAGMENTS]++;
    return small_write(g, addr, px4, 4);
}

/* `n` pixels of one colour from px, py along a row of the target: a run of a row of one pipe,
 * written a page at a time. */
static bool store_run(Gc3d *g, const Draw *d, int32_t px, int32_t py, uint32_t n, const uint32_t colour[4])
{
    uint32_t addr = target_address(d->color_addr, d->color_stride, (uint32_t)px, (uint32_t)py, 4);
    uint32_t value = colour[3] << 24 | colour[0] << 16 | colour[1] << 8 | colour[2];
    uint8_t px4[4];

    put_le32(px4, value);
    g->count[GC3D_COUNT_FRAGMENTS] += n;
    while (n) {
        uint32_t room = (0x1000 - (addr & 0xfff)) / 4, k = n < room ? n : room, i;
        uint8_t *h = room ? host(g, addr, k * 4, true) : NULL;

        if (h == NULL) {
            if (!mem_write(g, addr, px4, 4)) {
                return false;
            }
            k = 1;
        } else {
            for (i = 0; i < k; i++) {
                memcpy(h + 4 * i, px4, 4);
            }
        }
        addr += 4 * k;
        n -= k;
    }
    return true;
}

/* The three vertices carry the same varyings, so every pixel of the triangle gets them. */
static bool same_varyings(const Draw *d, const Vertex *v0, const Vertex *v1, const Vertex *v2)
{
    uint32_t i, c;

    if (v0->inv_w != v1->inv_w || v0->inv_w != v2->inv_w) {
        return false;
    }
    for (i = 0; i < d->nvar; i++) {
        for (c = 0; c < 4; c++) {
            if (v0->var[i][c] != v1->var[i][c] || v0->var[i][c] != v2->var[i][c]) {
                return false;
            }
        }
    }
    return true;
}

static bool triangle(Gc3d *g, const Draw *d, const Vertex *v0, const Vertex *v1, const Vertex *v2)
{
    float area = edge(v0, v1, v2->x, v2->y);
    int32_t x0, y0, x1, y1, px, py;
    uint32_t i, c, colour[4];
    bool constant, runs, affine;

    g->count[GC3D_COUNT_TRIANGLES]++;
    if (area == 0) {
        return true;
    }
    if (area < 0) {                 /* the same triangle wound the other way */
        const Vertex *swap = v1;

        v1 = v2;
        v2 = swap;
        area = -area;
    }
    x0 = (int32_t)floorf(fminf(v0->x, fminf(v1->x, v2->x)));
    y0 = (int32_t)floorf(fminf(v0->y, fminf(v1->y, v2->y)));
    x1 = (int32_t)ceilf(fmaxf(v0->x, fmaxf(v1->x, v2->x)));
    y1 = (int32_t)ceilf(fmaxf(v0->y, fmaxf(v1->y, v2->y)));
    x0 = x0 < d->left ? d->left : x0;
    y0 = y0 < d->top ? d->top : y0;
    x1 = x1 > d->right ? d->right : x1;
    y1 = y1 > d->bottom ? d->bottom : y1;
    /* a triangle whose varyings do not vary, under a shader that does not read its position,
     * has one colour: it is shaded once */
    constant = !d->reads_position && same_varyings(d, v0, v1, v2);
    affine = v0->inv_w == 1.0f && v1->inv_w == 1.0f && v2->inv_w == 1.0f;
    if (constant) {
        float var[MAX_VARYINGS][4];

        for (i = 0; i < d->nvar; i++) {
            for (c = 0; c < 4; c++) {
                var[i][c] = v0->var[i][c] / v0->inv_w;
            }
        }
        if (!shade(g, d, x0, y0, var, colour)) {
            return false;
        }
    }
    /* one colour that replaces what is below: each row's covered pixels, which are one run
     * (a triangle is convex), are written as a run */
    runs = constant && (!d->blend || (colour[3] == 255 && d->opaque_replaces));
    for (py = y0; py < y1 && runs; py++) {
        int32_t first = x1, last = x0 - 1;

        for (px = x0; px < x1 && first == x1; px++) {
            if (covers(v0, v1, v2, px, py)) {
                first = px;
            }
        }
        for (px = x1 - 1; px >= first && last < first; px--) {
            if (covers(v0, v1, v2, px, py)) {
                last = px;
            }
        }
        if (last >= first && !store_run(g, d, first, py, (uint32_t)(last - first + 1), colour)) {
            return false;
        }
    }
    for (py = y0; py < y1 && !runs; py++) {
        for (px = x0; px < x1; px++) {
            float cx = px + 0.5f, cy = py + 0.5f;
            float e0 = edge(v1, v2, cx, cy), e1 = edge(v2, v0, cx, cy), e2 = edge(v0, v1, cx, cy);
            float var[MAX_VARYINGS][4], inv_w;

            if (e0 < 0 || e1 < 0 || e2 < 0 || (e0 == 0 && !owns(v1, v2)) || (e1 == 0 && !owns(v2, v0)) ||
                (e2 == 0 && !owns(v0, v1))) {
                continue;
            }
            if (!constant) {
                e0 /= area;
                e1 /= area;
                e2 /= area;
                /* all corners at one depth: the interpolation is affine and the divide is by 1 */
                inv_w = affine ? 1.0f : e0 * v0->inv_w + e1 * v1->inv_w + e2 * v2->inv_w;
                for (i = 0; i < d->nvar; i++) {
                    for (c = 0; c < 4; c++) {
                        var[i][c] = (e0 * v0->var[i][c] + e1 * v1->var[i][c] + e2 * v2->var[i][c]) / inv_w;
                    }
                }
                if (!shade(g, d, px, py, var, colour)) {
                    return false;
                }
            }
            if (!store(g, d, px, py, colour)) {
                return false;
            }
        }
    }
    return true;
}

void gc3d_draw(Gc3d *g, uint32_t type, uint32_t start, uint32_t count)
{
    Draw d;
    uint32_t i;

    g->count[GC3D_COUNT_DRAWS]++;
    if (type != 4 && type != 5) {
        refuse(g, "draw: a primitive other than triangles and a triangle strip");
        return;
    }
    /* the page tables may have changed since the last draw */
    memset(g->pages, 0, sizeof(g->pages));
    memset(g->temps, 0, sizeof(g->temps));
    if (!setup(g, &d)) {
        return;
    }
    for (i = 0; i < count; i++) {
        uint32_t a = type == 4 ? start + 3 * i : start + i;
        Vertex v[3];

        if (!vertex(g, &d, a, &v[0]) || !vertex(g, &d, a + 1, &v[1]) || !vertex(g, &d, a + 2, &v[2]) ||
            !triangle(g, &d, &v[0], &v[1], &v[2])) {
            return;
        }
    }
}

/* ---- states ---- */

bool gc3d_load_state(Gc3d *g, uint32_t address, uint32_t value)
{
    if (address < GC3D_STATE_WORDS * 4) {
        g->state[address / 4] = value;
        if (address == RS_KICKER) {
            resolve(g);
        }
        return true;
    }
    if (address >= GC3D_INST_BASE && address < GC3D_INST_BASE + sizeof(g->inst)) {
        g->inst[(address - GC3D_INST_BASE) / 4] = value;
        return true;
    }
    if (address >= GC3D_VS_UNIFORMS && address < GC3D_VS_UNIFORMS + sizeof(g->vs_uniform)) {
        g->vs_uniform[(address - GC3D_VS_UNIFORMS) / 4] = value;
        return true;
    }
    if (address >= GC3D_PS_UNIFORMS && address < GC3D_PS_UNIFORMS + sizeof(g->ps_uniform)) {
        g->ps_uniform[(address - GC3D_PS_UNIFORMS) / 4] = value;
        return true;
    }
    g->count[GC3D_COUNT_NO_STATE]++;
    return false;
}

void gc3d_reset(Gc3d *g)
{
    memset(g->state, 0, sizeof(g->state));
    memset(g->inst, 0, sizeof(g->inst));
    memset(g->vs_uniform, 0, sizeof(g->vs_uniform));
    memset(g->ps_uniform, 0, sizeof(g->ps_uniform));
    g->reason[0] = 0;
}

void gc3d_init(Gc3d *g, void *opaque, Gc3dRead read, Gc3dWrite write, Gc3dMap map)
{
    memset(g, 0, sizeof(*g));
    g->opaque = opaque;
    g->read = read;
    g->write = write;
    g->map = map;
}
