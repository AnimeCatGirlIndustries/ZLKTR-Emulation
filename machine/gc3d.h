/*
 * The 3D core's pipeline as the stand-in for the GC2000 executes it: the states a stream
 * loads, the resolve engine, and a draw of triangles through shaders into a render target.
 *
 * This is the pipeline alone: states in, memory read and written through two callbacks
 * that take the core's own addresses (the caller translates them through its MMU). It knows
 * nothing of QEMU, the front end or interrupts. It executes the subset the program's 3D
 * encoder emits (deck/gfx/viv3d): the resolve engine's clear and copy between linear
 * buffers and the resolve of a drawn target; a draw of a triangle list or strip from one
 * vertex stream of floats; shaders of NOP, MOV, ADD and MUL, the fragment shader's also of
 * TEXLD; one 2D texture in linear layout, A8R8G8B8 or A8L8, nearest or
 * bilinear, clamped or repeating; source-alpha blending; an A8R8G8B8 or X8R8G8B8 target.
 * Anything else a draw or a resolve depends on is refused: counted, its reason kept, and the
 * operation not done. A state the subset does not use is stored and otherwise ignored.
 *
 * How the core lays out a drawn target in memory is not modelled. The model keeps one of
 * its own, the same for its pixel engine and its resolve engine, so what a resolve writes
 * to a linear buffer is right; nothing else reads a drawn target. In that layout each of
 * the two pixel pipes holds every other band of four rows, at the address the pixel engine
 * is given for that pipe, one padded row after another.
 *
 * Sources: the etnaviv project's register database and Mesa's etnaviv driver, as digested
 * in docs/reference/gpu-drivers.md and used by deck/gfx/viv3d; the
 * rounding of a multiply and of a blend as the unit's core showed them
 * (../xzii/docs/components/deck/spec/display.md, the retired project's, The 3D core's command
 * streams).
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_GC3D_H
#define HW_ARM_XDJ_XZ_GC3D_H

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

/* Read or write `length` bytes at a core address. False: the address is not memory. */
typedef bool (*Gc3dRead)(void *opaque, uint32_t address, void *buffer, uint32_t length);
typedef bool (*Gc3dWrite)(void *opaque, uint32_t address, const void *buffer, uint32_t length);
/* The host's bytes of the 4 KiB page at core address `page`, to be read, or written when
 * `write`; NULL when the page is not plain memory, and the pipeline uses the two above. The
 * pipeline keeps what this gives until the next draw: a draw's textels and pixels then cost a
 * memory access each, not a translation. */
typedef uint8_t *(*Gc3dMap)(void *opaque, uint32_t page, bool write);

enum {
    /* the states kept by address: 0x0000 to 0x3fff */
    GC3D_STATE_WORDS = 0x1000,
    /* shader instructions, four words each, from 0xc000: 512 on this core */
    GC3D_INST_BASE = 0xc000,
    GC3D_INSTRUCTIONS = 512,
    /* constants, four words each: the vertex shader's from 0x5000, the fragment shader's
     * from 0x7000 */
    GC3D_VS_UNIFORMS = 0x5000,
    GC3D_PS_UNIFORMS = 0x7000,
    GC3D_UNIFORMS = 168,
    GC3D_TEMPS = 64,
    GC3D_REASON = 96,
    /* pages a draw keeps mapped, by page number */
    GC3D_PAGES = 64,
};

/* One shader operand and one instruction, decoded once a draw. */
typedef struct Gc3dOperand {
    bool use, neg, abs;
    uint32_t reg, swiz, rgroup;
} Gc3dOperand;

typedef struct Gc3dInstruction {
    uint32_t op, dreg, comps, tswiz;
    bool saturate;
    Gc3dOperand src[3];
} Gc3dInstruction;

/* Sampler 0 as a draw found it, read once a draw. */
typedef struct Gc3dSampler {
    uint32_t w, h, uwrap, vwrap, filter, format, stride, base;
} Gc3dSampler;

typedef struct Gc3dPage {
    uint32_t tag;
    bool write;
    uint8_t *host;
} Gc3dPage;

typedef enum Gc3dCount {
    GC3D_COUNT_DRAWS,
    GC3D_COUNT_TRIANGLES,
    GC3D_COUNT_FRAGMENTS,
    GC3D_COUNT_RESOLVES,
    /* an operation not done because something it depends on is outside the subset */
    GC3D_COUNT_REFUSED,
    /* a load of a state address the core does not have */
    GC3D_COUNT_NO_STATE,
    /* a read or write of memory that is not there */
    GC3D_COUNT_BUS_ERROR,
    GC3D_COUNT_KINDS,
} Gc3dCount;

typedef struct Gc3d {
    uint32_t state[GC3D_STATE_WORDS];
    uint32_t inst[GC3D_INSTRUCTIONS * 4];
    uint32_t vs_uniform[GC3D_UNIFORMS * 4];
    uint32_t ps_uniform[GC3D_UNIFORMS * 4];
    uint64_t count[GC3D_COUNT_KINDS];
    /* why the last refused operation was refused */
    char reason[GC3D_REASON];
    void *opaque;
    Gc3dRead read;
    Gc3dWrite write;
    Gc3dMap map;
    /* a draw's own: its pages, its decoded instructions, the fragment shader's registers */
    Gc3dPage pages[GC3D_PAGES];
    Gc3dInstruction code[GC3D_INSTRUCTIONS];
    float temps[GC3D_TEMPS][4];
    Gc3dSampler sampler;
} Gc3d;

void gc3d_init(Gc3d *g, void *opaque, Gc3dRead read, Gc3dWrite write, Gc3dMap map);
/* Every state to its value after reset; the counters are kept. */
void gc3d_reset(Gc3d *g);
/* A state load at byte address `address`. A load of the resolve engine's kicker runs a
 * resolve. False when the core has no state there (counted). */
bool gc3d_load_state(Gc3d *g, uint32_t address, uint32_t value);
/* DRAW_PRIMITIVES: `type` 4 triangles or 5 a strip, from vertex `start`, `count` primitives. */
void gc3d_draw(Gc3d *g, uint32_t type, uint32_t start, uint32_t count);

#endif
