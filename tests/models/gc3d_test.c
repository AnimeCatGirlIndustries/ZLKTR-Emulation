/*
 * Host tests of the 3D core's pipeline (machine/gc3d.c): the states the deck's 3D
 * encoder (deck/gfx/viv3d/Stream.zig) loads, with the values it loads, and what the core
 * must leave in memory for them: the cases gfx-probe --3d judges on the unit, and what the
 * model refuses.
 *
 * Copyright (c) the xzii authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "gc3d.h"
#include "check.h"

enum {
    MEM_BASE = 0x20000000,
    MEM_SIZE = 1024 * 1024,
    SIDE = 64,
    /* the target: 64 by 64, padded to 128 rows, split over two pipes */
    TARGET = MEM_BASE,
    TARGET_STRIDE = SIDE * 4,
    TARGET_BYTES = TARGET_STRIDE * 128,
    OUT = TARGET + TARGET_BYTES,
    BASE_TEX = OUT + SIDE * SIDE * 4,
    OVER_TEX = BASE_TEX + SIDE * SIDE * 4,
    ATLAS = OVER_TEX + SIDE * SIDE * 4,
    VERTICES = ATLAS + SIDE * SIDE * 2,
    RGB565 = VERTICES + 0x4000,
    FMT_RGB565 = 4,
    FMT_XRGB = 5,
    FMT_ARGB = 6,
    TEX_A8L8 = 4,
    TEX_ARGB = 7,
};

static uint8_t mem[MEM_SIZE];
/* PE_DEPTH_CONFIG as the encoder loads it: no depth test; a test changes it to be refused */
static uint32_t depth_config = 0x01000700;
/* where a draw renders and how its viewport maps: the 64-pixel target, unless a case puts
 * the screen's own in its place */
static struct {
    uint32_t pipe0, pipe1, stride, right, bottom, scale_x, scale_y, offset_x, offset_y;
} view = { TARGET, TARGET + TARGET_BYTES / 2, TARGET_STRIDE, SIDE, SIDE,
           (SIDE << 16) / 2, (SIDE << 16) / 2, (SIDE << 16) / 2, (SIDE << 16) / 2 };

static bool mem_read(void *opaque, uint32_t address, void *buffer, uint32_t length)
{
    (void)opaque;
    if (address < MEM_BASE || address - MEM_BASE > MEM_SIZE - length) {
        return false;
    }
    memcpy(buffer, mem + (address - MEM_BASE), length);
    return true;
}

static bool mem_write(void *opaque, uint32_t address, const void *buffer, uint32_t length)
{
    (void)opaque;
    if (address < MEM_BASE || address - MEM_BASE > MEM_SIZE - length) {
        return false;
    }
    memcpy(mem + (address - MEM_BASE), buffer, length);
    return true;
}

static uint8_t *mem_map(void *opaque, uint32_t page, bool write)
{
    (void)opaque;
    (void)write;
    if (page < MEM_BASE || page - MEM_BASE >= MEM_SIZE) {
        return NULL;
    }
    return mem + (page - MEM_BASE);
}

static void put32(uint32_t address, uint32_t v)
{
    memcpy(mem + (address - MEM_BASE), &v, 4);
}

static void put16(uint32_t address, uint16_t v)
{
    memcpy(mem + (address - MEM_BASE), &v, 2);
}

static uint32_t get32(uint32_t address)
{
    uint32_t v;

    memcpy(&v, mem + (address - MEM_BASE), 4);
    return v;
}

static uint16_t get16(uint32_t address)
{
    uint16_t v;

    memcpy(&v, mem + (address - MEM_BASE), 2);
    return v;
}

static uint32_t fbits(float f)
{
    uint32_t v;

    memcpy(&v, &f, 4);
    return v;
}

static void load(Gc3d *g, uint32_t address, uint32_t value)
{
    CHECK(gc3d_load_state(g, address, value));
}

/* ---- the probe's textures and formulas (deck/gfx_probe/three_d.zig) ---- */

static uint32_t base_texel(uint32_t x, uint32_t y)
{
    return 0xff000055u | (x * 4) << 16 | (y * 4) << 8;
}

static uint32_t over_texel(uint32_t x)
{
    return x < SIDE / 2 ? 0x80ff8000u : 0x00ffffffu;
}

static uint16_t atlas_texel(uint32_t x, uint32_t y)
{
    uint32_t ox = x % 8, oy = y % 8, value = 255 - ox * 24;
    bool edge = ox == 0 || oy == 0 || ox == 7 || oy == 7;

    return (uint16_t)(value | (edge ? 128u : 255u) << 8);
}

static uint32_t blend_channel(uint32_t s, uint32_t d, uint32_t a)
{
    return (s * a + d * (255 - a) + 127) / 255;
}

static uint32_t blended(uint32_t src, uint32_t dst)
{
    uint32_t a = src >> 24, r = 0, shift;

    for (shift = 0; shift < 24; shift += 8) {
        r |= blend_channel((src >> shift) & 0xff, (dst >> shift) & 0xff, a) << shift;
    }
    return r;
}

static uint32_t worst_channel(uint32_t a, uint32_t b)
{
    uint32_t worst = 0, shift;

    for (shift = 0; shift < 24; shift += 8) {
        uint32_t x = (a >> shift) & 0xff, y = (b >> shift) & 0xff, off = x > y ? x - y : y - x;

        worst = off > worst ? off : worst;
    }
    return worst;
}

/* ---- the streams, as the encoder writes them ---- */

typedef struct Texture {
    uint32_t address, stride, width, height, format;
    bool repeat_v, bilinear;
} Texture;

/* Stream.resolve: a clear of a linear buffer, `bytes` a pixel. */
static void clear(Gc3d *g, uint32_t dst, uint32_t format, uint32_t bytes, uint32_t value)
{
    int i;

    load(g, 0x1604, format | format << 8);
    load(g, 0x160c, SIDE * bytes);
    load(g, 0x1614, SIDE * bytes);
    load(g, 0x16c0, dst);
    load(g, 0x16e0, dst);
    load(g, 0x1700, 0);
    load(g, 0x1704, (SIDE / 2) << 16);
    load(g, 0x1620, SIDE | (SIDE / 2) << 16);
    load(g, 0x1630, 0xffffffff);
    load(g, 0x1634, 0xffffffff);
    load(g, 0x163c, 0xffff | 1 << 16);
    for (i = 0; i < 4; i++) {
        load(g, 0x1640 + 4 * (uint32_t)i, value);
    }
    load(g, 0x16a0, 0);
    load(g, 0x1600, 0xbeebbeeb);
}

/* Stream.resolve: a copy between linear buffers. */
static void copy(Gc3d *g, uint32_t src, uint32_t sformat, uint32_t sbytes, uint32_t dst, uint32_t dformat,
                 uint32_t dbytes)
{
    load(g, 0x1604, sformat | dformat << 8);
    load(g, 0x160c, SIDE * sbytes);
    load(g, 0x1614, SIDE * dbytes);
    load(g, 0x16c0, src);
    load(g, 0x16e0, dst);
    load(g, 0x1700, 0);
    load(g, 0x1704, (SIDE / 2) << 16);
    load(g, 0x1620, SIDE | (SIDE / 2) << 16);
    load(g, 0x1630, 0xffffffff);
    load(g, 0x1634, 0xffffffff);
    load(g, 0x163c, 0);
    load(g, 0x16a0, 0);
    load(g, 0x1600, 0xbeebbeeb);
}

/* Stream.resolveTarget: the drawn target to OUT, A8R8G8B8. */
static void resolve_target(Gc3d *g)
{
    load(g, 0x380c, 0x3);
    load(g, 0x1654, 0);
    load(g, 0x1604, FMT_ARGB | 1 << 7 | FMT_ARGB << 8);
    load(g, 0x160c, (TARGET_STRIDE << 2) | 1u << 31 | 1u << 30);
    load(g, 0x1614, SIDE * 4);
    load(g, 0x16c0, TARGET);
    load(g, 0x16c4, TARGET + TARGET_BYTES / 2);
    load(g, 0x16e0, OUT);
    load(g, 0x1700, 0);
    load(g, 0x1704, (SIDE / 2) << 16);
    load(g, 0x1620, SIDE | (SIDE / 2) << 16);
    load(g, 0x1630, 0xffffffff);
    load(g, 0x1634, 0xffffffff);
    load(g, 0x163c, 0);
    load(g, 0x16a0, 0);
    load(g, 0x1600, 0xbeebbeeb);
}

/* Stream.draw's states, every one the model reads with the value the encoder gives it, and
 * the instructions; then DRAW_PRIMITIVES. */
static void draw(Gc3d *g, const Texture *t, const float *tint, bool blend, uint32_t type, uint32_t first,
                 uint32_t count)
{
    static const uint32_t vs_pass[4] = { 0, 0, 0, 0 };
    static const uint32_t ps_texture[4] = { 0x07811018, 0x15001f20, 0, 0 };
    static const uint32_t ps_tint[4] = { 0x07811003, 0x39001800, 0x01c80040, 0x00000002 };
    uint32_t i, c0;

    for (i = 0; i < 16; i++) {
        load(g, 0x0600 + 4 * i, 0);
    }
    load(g, 0x0600, 0x8 | 16 << 24);
    load(g, 0x0604, 0x8 | 0x80 | 2 << 12 | 16 << 16 | 24 << 24);
    load(g, 0x0680, VERTICES);
    load(g, 0x06a0, 24);
    load(g, 0x0804, 2);
    load(g, 0x0808, 0x102);
    load(g, 0x0a00, view.scale_x);
    load(g, 0x0a04, view.scale_y);
    load(g, 0x0a0c, view.offset_x);
    load(g, 0x0a10, view.offset_y);
    load(g, 0x0a28, 0x11);
    load(g, 0x0a34, 0x00412000);
    load(g, 0x0c00, 0);
    load(g, 0x0c04, 0);
    load(g, 0x0c08, (view.right << 16) + 0x1119);
    load(g, 0x0c0c, (view.bottom << 16) + 0x1111);
    load(g, 0x1004, 1);
    load(g, 0x1008, 0x1f02);
    load(g, 0x1400, depth_config);
    load(g, 0x141c, 0xffff0000);
    load(g, 0x1420, 0);
    load(g, 0x1428, blend ? 0x05400541 : 0);
    load(g, 0x142c, 0x00100f06 | (blend ? 0 : 1u << 16));
    load(g, 0x1434, view.stride);
    load(g, 0x1460, view.pipe0);
    load(g, 0x1464, view.pipe1);
    load(g, 0x14a4, 0x000e400c);
    load(g, 0x14a8, 0xffffffff);
    load(g, 0x14ac, 0xffffffff);
    load(g, 0x1654, 0);
    load(g, 0x0810, 0x100);
    load(g, 0x0820, 0x100);
    c0 = 0x2 | 3u << 20 | 2u << 3 | (t->repeat_v ? 0 : 2u << 5) |
         (t->bilinear ? (2u << 7 | 2u << 11 | 1u << 19) : (1u << 7 | 1u << 11)) | t->format << 13;
    load(g, 0x2000, c0);
    load(g, 0x2040, t->width | t->height << 16);
    load(g, 0x21c0, 0x04321000);
    load(g, 0x2400, t->address);
    load(g, 0x2c00, t->stride);
    load(g, 0x085c, 0);
    load(g, 0x101c, (tint ? 2u : 1u) << 16 | 1);
    load(g, 0x0860, 0);
    for (i = 0; i < 4; i++) {
        load(g, 0xc000 + 4 * i, vs_pass[i]);
    }
    load(g, 0x0860, 1);
    for (i = 0; i < 4; i++) {
        load(g, 0xc010 + 4 * i, ps_texture[i]);
    }
    if (tint) {
        for (i = 0; i < 4; i++) {
            load(g, 0xc020 + 4 * i, ps_tint[i]);
        }
        load(g, 0x0860, 0x10);
        for (i = 0; i < 4; i++) {
            load(g, 0x7000 + 4 * i, fbits(tint[i]));
        }
    }
    load(g, 0x0860, 0);
    load(g, 0x3814, type == 5 ? 0x11 : 0x01);
    gc3d_draw(g, type, first, count);
}

/* A vertex given as the stream holds it: x and y as their bits, z 0.5, w 1. */
static void vertex_bits(uint32_t index, uint32_t x, uint32_t y)
{
    uint32_t a = VERTICES + index * 24;

    put32(a, x);
    put32(a + 4, y);
    put32(a + 8, 0x3f000000);
    put32(a + 12, 0x3f800000);
    put32(a + 16, fbits(0.5f));
    put32(a + 20, fbits(0.5f));
}

/* A vertex: clip-space x, y, z, w, then u, v. */
static void vertex(uint32_t index, float x, float y, float u, float v)
{
    uint32_t a = VERTICES + index * 24;

    put32(a, fbits(x));
    put32(a + 4, fbits(y));
    put32(a + 8, fbits(0.5f));
    put32(a + 12, fbits(1));
    put32(a + 16, fbits(u));
    put32(a + 20, fbits(v));
}

/* The strip over the whole target, as the probe's: vertices 0 to 3. */
static void whole_quad(float v0, float v1)
{
    vertex(0, -1, -1, 0, v0);
    vertex(1, 1, -1, 1, v0);
    vertex(2, -1, 1, 0, v1);
    vertex(3, 1, 1, 1, v1);
}

static const Texture base_tex = { BASE_TEX, SIDE * 4, SIDE, SIDE, TEX_ARGB, false, false };
static const Texture over_tex = { OVER_TEX, SIDE * 4, SIDE, SIDE, TEX_ARGB, false, false };
static const Texture atlas_tex = { ATLAS, SIDE * 2, SIDE, SIDE, TEX_A8L8, false, false };

static void power_on(Gc3d *g)
{
    uint32_t x, y;

    memset(mem, 0, sizeof(mem));
    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            put32(BASE_TEX + (y * SIDE + x) * 4, base_texel(x, y));
            put32(OVER_TEX + (y * SIDE + x) * 4, over_texel(x));
            put16(ATLAS + (y * SIDE + x) * 2, atlas_texel(x, y));
        }
    }
    gc3d_init(g, NULL, mem_read, mem_write, mem_map);
}

static uint32_t out(uint32_t x, uint32_t y)
{
    return get32(OUT + (y * SIDE + x) * 4);
}

static bool nothing_refused(const Gc3d *g)
{
    if (g->count[GC3D_COUNT_REFUSED] || g->count[GC3D_COUNT_BUS_ERROR] || g->count[GC3D_COUNT_NO_STATE]) {
        fprintf(stderr, "refused %llu, bus errors %llu, no state %llu: %s\n",
                (unsigned long long)g->count[GC3D_COUNT_REFUSED], (unsigned long long)g->count[GC3D_COUNT_BUS_ERROR],
                (unsigned long long)g->count[GC3D_COUNT_NO_STATE], g->reason);
        return false;
    }
    return true;
}

/* ---- the cases ---- */

static void a_clear_fills_every_pixel_of_both_halves(void)
{
    static Gc3d g;
    uint32_t i, wrong = 0;

    power_on(&g);
    clear(&g, OUT, FMT_XRGB, 4, 0x00204060);
    for (i = 0; i < SIDE * SIDE; i++) {
        wrong += get32(OUT + 4 * i) != 0x00204060;
    }
    CHECK(wrong == 0);
    CHECK(g.count[GC3D_COUNT_RESOLVES] == 1);
    CHECK(nothing_refused(&g));
}

static void a_copy_to_rgb565_truncates_each_channel(void)
{
    static Gc3d g;

    power_on(&g);
    copy(&g, BASE_TEX, FMT_ARGB, 4, RGB565, FMT_RGB565, 2);
    /* 0xff_fc_fc_55 at 63,63: red fc>>3 = 31, green fc>>2 = 63, blue 55>>3 = 10 */
    CHECK(get16(RGB565 + (63 * SIDE + 63) * 2) == (31 << 11 | 63 << 5 | 10));
    /* 0xff_04_08_55 at 1,2: red 0, green 2, blue 10 */
    CHECK(get16(RGB565 + (2 * SIDE + 1) * 2) == (0 << 11 | 2 << 5 | 10));
    CHECK(nothing_refused(&g));
}

static void a_quad_lands_every_texel_on_its_pixel_upright(void)
{
    static Gc3d g;
    uint32_t x, y, wrong = 0;

    power_on(&g);
    whole_quad(0, 1);
    draw(&g, &base_tex, NULL, false, 5, 0, 2);
    resolve_target(&g);
    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            wrong += out(x, y) != base_texel(x, y);
        }
    }
    CHECK(wrong == 0);
    /* the strip's two triangles share their diagonal: each pixel drawn once */
    CHECK(g.count[GC3D_COUNT_FRAGMENTS] == SIDE * SIDE);
    CHECK(g.count[GC3D_COUNT_TRIANGLES] == 2);
    CHECK(nothing_refused(&g));
}

static void a_blended_quad_is_the_formula_over_the_first(void)
{
    static Gc3d g;
    uint32_t x, y, wrong = 0;

    power_on(&g);
    whole_quad(0, 1);
    draw(&g, &base_tex, NULL, false, 5, 0, 2);
    draw(&g, &over_tex, NULL, true, 5, 0, 2);
    resolve_target(&g);
    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            wrong += (out(x, y) & 0xffffff) != blended(over_texel(x), base_texel(x, y));
        }
    }
    CHECK(wrong == 0);
    CHECK((out(8, 8) & 0xffffff) == blended(0x80ff8000, base_texel(8, 8)));
    CHECK(nothing_refused(&g));
}

static void an_a8l8_texel_is_the_value_in_colour_and_the_coverage_in_alpha(void)
{
    static Gc3d g;
    static const uint32_t at[3][2] = { { 10, 20 }, { 40, 5 }, { 63, 63 } };
    uint32_t x, y, i;

    power_on(&g);
    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            put16(ATLAS + (y * SIDE + x) * 2, (uint16_t)((x * 4) | (y * 4) << 8));
        }
    }
    whole_quad(0, 1);
    draw(&g, &atlas_tex, NULL, false, 5, 0, 2);
    resolve_target(&g);
    for (i = 0; i < 3; i++) {
        uint32_t v = at[i][0] * 4, c = at[i][1] * 4;

        CHECK(out(at[i][0], at[i][1]) == (c << 24 | v << 16 | v << 8 | v));
    }
    CHECK(nothing_refused(&g));
}

static void tinted_glyphs_in_one_draw_are_within_two_of_the_formula(void)
{
    static Gc3d g;
    static const float tint[4] = { 1.0f, 0.5f, 0.0f, 1.0f };
    uint32_t i, ox, oy, worst = 0;

    power_on(&g);
    whole_quad(0, 1);
    /* sixteen quads of a cell, two triangles each, as the probe places them */
    for (i = 0; i < 16; i++) {
        float x0 = 4 + (i % 4) * 14, y0 = 4 + (i / 4) * 14, cx = (float)(i % 8), cy = (float)((i * 3) % 8);
        float l = x0 / 32 - 1, r = (x0 + 8) / 32 - 1, t = y0 / 32 - 1, b = (y0 + 8) / 32 - 1;
        float u0 = cx / 8, u1 = (cx + 1) / 8, v0 = cy / 8, v1 = (cy + 1) / 8;
        uint32_t f = 4 + 6 * i;

        vertex(f, l, t, u0, v0);
        vertex(f + 1, r, t, u1, v0);
        vertex(f + 2, l, b, u0, v1);
        vertex(f + 3, r, t, u1, v0);
        vertex(f + 4, r, b, u1, v1);
        vertex(f + 5, l, b, u0, v1);
    }
    draw(&g, &base_tex, NULL, false, 5, 0, 2);
    draw(&g, &atlas_tex, tint, true, 4, 4, 32);
    resolve_target(&g);
    for (i = 0; i < 16; i++) {
        uint32_t x0 = 4 + (i % 4) * 14, y0 = 4 + (i / 4) * 14, cx = i % 8, cy = (i * 3) % 8;

        for (oy = 0; oy < 8; oy++) {
            for (ox = 0; ox < 8; ox++) {
                uint16_t texel = atlas_texel(cx * 8 + ox, cy * 8 + oy);
                uint32_t value = texel & 0xff, coverage = texel >> 8;
                uint32_t src = coverage << 24 | value << 16 | (uint32_t)(0.5f * value + 0.5f) << 8;
                uint32_t want = blended(src, base_texel(x0 + ox, y0 + oy));
                uint32_t off = worst_channel(out(x0 + ox, y0 + oy), want);

                worst = off > worst ? off : worst;
            }
        }
    }
    CHECK(worst <= 2);
    /* between the glyphs the background is untouched */
    CHECK((out(1, 1) & 0xffffff) == (base_texel(1, 1) & 0xffffff));
    CHECK(g.count[GC3D_COUNT_FRAGMENTS] == SIDE * SIDE + 16 * 64);
    CHECK(nothing_refused(&g));
}

static void a_repeating_filtered_texture_between_rows_is_their_mean_round_the_ring(void)
{
    static Gc3d g;
    Texture ring = { OVER_TEX, SIDE * 4, SIDE, SIDE, TEX_ARGB, true, true };
    uint32_t x, y, j, wrong = 0;

    power_on(&g);
    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            put32(OVER_TEX + (y * SIDE + x) * 4, 0xff000000u | (y * 4) * 0x010101u);
        }
    }
    /* half a texel off and half the texture down: pixel row j samples between rows j+32
     * and j+33 */
    whole_quad(0.5f + 0.5f / SIDE, 1.5f + 0.5f / SIDE);
    draw(&g, &ring, NULL, false, 5, 0, 2);
    resolve_target(&g);
    for (j = 0; j < SIDE; j++) {
        uint32_t want = (((j + 32) % SIDE) * 4 + ((j + 33) % SIDE) * 4) / 2;

        wrong += (out(SIDE / 2, j) & 0xff) != want;
    }
    CHECK(wrong == 0);
    CHECK(nothing_refused(&g));
}

static void a_fill_whose_corners_sample_one_texel_is_its_tint_everywhere(void)
{
    static Gc3d g;
    static const float tint[4] = { 1.0f, 0.5f, 0.0f, 1.0f };
    uint32_t x, y, wrong = 0;

    power_on(&g);
    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            put16(ATLAS + (y * SIDE + x) * 2, 0xffff);
        }
    }
    /* every corner at the texture's middle: the shader runs once for the triangle */
    vertex(0, -1, -1, 0.5f, 0.5f);
    vertex(1, 1, -1, 0.5f, 0.5f);
    vertex(2, -1, 1, 0.5f, 0.5f);
    vertex(3, 1, 1, 0.5f, 0.5f);
    draw(&g, &base_tex, NULL, false, 5, 0, 2);
    draw(&g, &atlas_tex, tint, true, 5, 0, 2);
    resolve_target(&g);
    for (y = 0; y < SIDE; y++) {
        for (x = 0; x < SIDE; x++) {
            wrong += out(x, y) != 0xffff7f00u;
        }
    }
    CHECK(wrong == 0);
    CHECK(g.count[GC3D_COUNT_FRAGMENTS] == 2 * SIDE * SIDE);
    CHECK(nothing_refused(&g));
}

/* The screen's two deck bands as zlktr-xz's program drew them (2026-11-23): each a list of
 * two triangles, top left, top right, bottom left; top right, bottom right, bottom left; the
 * corners' floats as the stream holds them, made as pixel * 2 / 800 - 1 across and pixel * 2 /
 * 480 - 1 down; the viewport 400 and 240 about the middle of an 800 by 480 screen. Their
 * shared diagonals pass through pixel centres (x = 397 - 5y on the left). Every pixel of each
 * 280 by 56 band is drawn exactly once: the model left the five centres on the diagonal in
 * rows 0 to 4 to neither triangle. */
static void the_screens_bands_are_whole(void)
{
    static Gc3d g;
    static const uint32_t bands[2][2] = { { 0xbf333333, 0x00000000 }, { 0x00000000, 0x3f333334 } };
    const uint32_t top = 0xbf800000, bottom = 0xbf444444;
    uint32_t b;

    view.pipe0 = TARGET;
    view.pipe1 = TARGET + 800 * 4 * 32;
    view.stride = 800 * 4;
    view.right = 800;
    view.bottom = 56;
    view.scale_x = view.offset_x = 400 << 16;
    view.scale_y = view.offset_y = 240 << 16;
    for (b = 0; b < 2; b++) {
        uint32_t left = bands[b][0], right = bands[b][1];

        power_on(&g);
        vertex_bits(0, left, top);
        vertex_bits(1, right, top);
        vertex_bits(2, left, bottom);
        vertex_bits(3, right, top);
        vertex_bits(4, right, bottom);
        vertex_bits(5, left, bottom);
        draw(&g, &base_tex, NULL, false, 4, 0, 2);
        CHECK(g.count[GC3D_COUNT_FRAGMENTS] == 280 * 56);
        CHECK(nothing_refused(&g));
    }
    view.pipe0 = TARGET;
    view.pipe1 = TARGET + TARGET_BYTES / 2;
    view.stride = TARGET_STRIDE;
    view.right = view.bottom = SIDE;
    view.scale_x = view.scale_y = view.offset_x = view.offset_y = (SIDE << 16) / 2;
}

static void a_draw_with_depth_on_is_refused_and_writes_nothing(void)
{
    static Gc3d g;
    uint32_t i, written = 0;

    power_on(&g);
    whole_quad(0, 1);
    depth_config = 0x01000701;
    draw(&g, &base_tex, NULL, false, 5, 0, 2);
    depth_config = 0x01000700;
    CHECK(g.count[GC3D_COUNT_REFUSED] == 1);
    CHECK(strstr(g.reason, "depth") != NULL);
    for (i = 0; i < TARGET_BYTES; i += 4) {
        written += get32(TARGET + i) != 0;
    }
    CHECK(written == 0);
    CHECK(g.count[GC3D_COUNT_FRAGMENTS] == 0);
}

static void a_resolve_with_a_flip_is_refused(void)
{
    static Gc3d g;

    power_on(&g);
    load(&g, 0x1604, FMT_XRGB | FMT_XRGB << 8 | 1u << 30);
    load(&g, 0x1630, 0xffffffff);
    load(&g, 0x1634, 0xffffffff);
    load(&g, 0x1620, SIDE | 1 << 16);
    load(&g, 0x1600, 0xbeebbeeb);
    CHECK(g.count[GC3D_COUNT_REFUSED] == 1 && g.count[GC3D_COUNT_RESOLVES] == 0);
}

static void a_load_outside_the_core_is_counted(void)
{
    static Gc3d g;

    power_on(&g);
    CHECK(!gc3d_load_state(&g, 0x4000, 1));
    CHECK(g.count[GC3D_COUNT_NO_STATE] == 1);
    CHECK(gc3d_load_state(&g, 0x3c00, 0x0705));
}

static void a_texture_outside_memory_is_a_bus_error(void)
{
    static Gc3d g;
    Texture far = base_tex;

    power_on(&g);
    whole_quad(0, 1);
    far.address = 0x10000000;
    draw(&g, &far, NULL, false, 5, 0, 2);
    CHECK(g.count[GC3D_COUNT_BUS_ERROR] >= 1);
    CHECK(g.count[GC3D_COUNT_FRAGMENTS] == 0);
}

int main(void)
{
    RUN(a_clear_fills_every_pixel_of_both_halves);
    RUN(a_copy_to_rgb565_truncates_each_channel);
    RUN(a_quad_lands_every_texel_on_its_pixel_upright);
    RUN(the_screens_bands_are_whole);
    RUN(a_blended_quad_is_the_formula_over_the_first);
    RUN(an_a8l8_texel_is_the_value_in_colour_and_the_coverage_in_alpha);
    RUN(tinted_glyphs_in_one_draw_are_within_two_of_the_formula);
    RUN(a_repeating_filtered_texture_between_rows_is_their_mean_round_the_ring);
    RUN(a_fill_whose_corners_sample_one_texel_is_its_tint_everywhere);
    RUN(a_draw_with_depth_on_is_refused_and_writes_nothing);
    RUN(a_resolve_with_a_flip_is_refused);
    RUN(a_load_outside_the_core_is_counted);
    RUN(a_texture_outside_memory_is_a_bus_error);
    return check_report("gc3d");
}
