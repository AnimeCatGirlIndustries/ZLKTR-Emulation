/*
 * The i.MX6's image processing unit (IPU), as far as a display that is already running is
 * told from one that is not, handed from a loader to a kernel, reset and set up again.
 *
 * This is the unit's registers alone, with no QEMU in it and no time. The first stage of a
 * model: every register of the unit's blocks holds what was written to it and reads it
 * back; nothing is drawn from them yet. What does more than hold a value:
 *   - IPU_MEM_RST: a memory reset asked for (bit 31) is done inside the write, so the bit
 *     reads clear at the first poll; both clients poll it with a one second limit;
 *   - the interrupt status registers: a bit is cleared by writing one to it;
 *   - the end of a frame on channel 23, the display's background plane, told by the caller
 *     once a frame: its status bit is set while the unit has a display interface enabled
 *     and the channel enabled, and the unit's line is raised while its control bit is set;
 *   - a display plane's two buffers (channels 23 and 27): a driver marks a buffer ready by
 *     writing a one to its ready register; a fixed time after a frame's end (IPU_TAKE_NS,
 *     in the blanking) the unit takes the buffer it is not scanning out if that one is
 *     ready, clears its ready bit and says in
 *     IPU_CHA_CUR_BUF which it now scans out. The kernel reads that at every page flip to
 *     write the next frame's address for the other buffer. A one written to IPU_CHA_CUR_BUF
 *     puts the channel back on buffer 0. While IPU_GPR selects it, a one written to a
 *     ready register clears the bit instead of setting it (the kernel writes 0xF0300000 to
 *     IPU_GPR around a channel's disable). The time is measured on the unit, not given by
 *     the reference manual (Rev. 2, 37.4.12 says only that the unit checks "at end of each
 *     frame" and updates CUR_BUF and BUF_RDY): on channel 23 of the deck's panel (800x480 in
 *     928x525 at 30 MHz, a frame 16.24 ms) a ready bit stayed set at the kernel's flip event
 *     and cleared, with CUR_BUF changing in the same step, 474 to 485 us after the event's
 *     timestamp, which the kernel takes in its end-of-frame handler some tens of
 *     microseconds after the interrupt; no flip was seen taken at the interrupt itself. A
 *     bit set between the frame's end and that instant is taken at it; one set after it waits
 *     for the next frame (xz-linux's display session, probe `xzt flips`, 2026-12-05);
 *   - a reset of the unit through the SoC's reset controller: every register to its reset
 *     value.
 * An address in the unit's window that is in none of its blocks reads zero, drops a write
 * and is counted: see IpuCount.
 *
 * Sources: the two clients as their owners wrote them down from their trees: the kernel's
 * hand-over (xz-linux, xz/docs/kernel/spec/README.md, "The display from loader B";
 * drivers/gpu/ipu-v3/ipu-common.c) and the loader's display set-up (xz-uboot,
 * drivers/video/imx/ipu_common.c and ipu_disp.c). The blocks' offsets are the kernel driver's
 * for this part (ipu-prv.h, IPUv3H).
 *
 * Not known, and so assumed (docs/spec/parity.md): every register's reset value is zero;
 * no register has bits that do not read back as written, but those above; which bit of
 * IPU_GPR turns which ready register to clearing (taken as 28 to 31 for BUF0 and BUF1,
 * low and high channels, and 20 and 21 for BUF2: the kernel sets all six together); a
 * channel not in double-buffer mode takes buffer 0 at a frame's end when it is ready.
 *
 * Copyright (c) 2026 Colin Jones
 * SPDX-License-Identifier: MIT
 */

#ifndef HW_ARM_XDJ_XZ_IPU_H
#define HW_ARM_XDJ_XZ_IPU_H

/* from a frame's end to the taking of a ready buffer: measured on the unit (above) */
#define IPU_TAKE_NS 480000u

#ifdef XZ_HOST_TEST
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#else
#include "qemu/osdep.h"
#endif

enum {
    IPU_REGION = 0x400000,
    IPU_WORDS = IPU_REGION / 4,
    /* the blocks, as offsets in the unit's window */
    IPU_CM = 0x200000,
    IPU_IDMAC = 0x208000,
    IPU_DP = 0x218000,
    IPU_IC = 0x220000,
    IPU_IRT = 0x228000,
    IPU_CSI0 = 0x230000,
    IPU_CSI1 = 0x238000,
    IPU_DI0 = 0x240000,
    IPU_DI1 = 0x248000,
    IPU_SMFC = 0x250000,
    IPU_DC = 0x258000,
    IPU_DMFC = 0x260000,
    IPU_VDI = 0x268000,
    IPU_CPMEM = 0x300000,
    IPU_LUT = 0x320000,
    IPU_SRM = 0x340000,
    IPU_TPM = 0x360000,
    IPU_DC_TEMPLATE = 0x380000,
    /* registers of the control block */
    IPU_CONF = IPU_CM + 0x000,
    IPU_INT_CTRL = IPU_CM + 0x03c,          /* fifteen: + 4 * n */
    IPU_DISP_GEN = IPU_CM + 0x0c4,
    IPU_MEM_RST = IPU_CM + 0x0dc,
    IPU_GPR = IPU_CM + 0x0e4,
    IPU_CHA_DB_MODE_SEL = IPU_CM + 0x150,   /* two, as IDMAC_CHA_EN */
    IPU_CHA_CUR_BUF = IPU_CM + 0x23c,       /* two */
    IPU_CHA_BUF0_RDY = IPU_CM + 0x268,      /* two */
    IPU_CHA_BUF1_RDY = IPU_CM + 0x270,      /* two */
    IPU_CHA_BUF2_RDY = IPU_CM + 0x288,      /* two */
    IPU_INT_STAT = IPU_CM + 0x200,          /* fifteen: + 4 * n */
    IPU_INT_REGISTERS = 15,
    IPU_IDMAC_CHA_EN = IPU_IDMAC + 0x004,   /* two: channels 0 to 31, 32 to 63 */
    /* the display's background plane, synchronous: channel 23 */
    IPU_CHANNEL_BG = 23,
    /* its foreground plane: channel 27 */
    IPU_CHANNEL_FG = 27,
};

#define IPU_CONF_DP_EN (1u << 5)
#define IPU_CONF_DI0_EN (1u << 6)
#define IPU_CONF_DI1_EN (1u << 7)
#define IPU_MEM_RST_START (1u << 31)
/* INT_STAT_15 (index 14): the display processor's synchronous flow started and ended */
#define IPU_INT_DP 14
#define IPU_INT_DP_SF_START (1u << 2)
#define IPU_INT_DP_SF_END (1u << 3)
/* the channels a running display has enabled: the two synchronous planes and the DC's */
#define IPU_DISPLAY_CHANNELS ((1u << 23) | (1u << 27) | (1u << 28))

typedef enum {
    IPU_COUNT_READS,
    IPU_COUNT_WRITES,
    /* an address in no block: reads zero, a write is dropped */
    IPU_COUNT_NO_REGISTER,
    /* memory resets asked for through IPU_MEM_RST */
    IPU_COUNT_MEM_RESETS,
    /* resets of the unit through the SoC's reset controller, and the machine's */
    IPU_COUNT_RESETS,
    /* frames ended on channel 23 while it was scanning out */
    IPU_COUNT_FRAMES,
    /* buffers taken at a frame's end: page flips */
    IPU_COUNT_FLIPS,
    /* a picture asked for in a format this model does not draw */
    IPU_COUNT_NO_PICTURE,
    IPU_COUNT_KINDS,
} IpuCount;

extern const char *const ipu_count_name[IPU_COUNT_KINDS];

typedef struct Ipu {
    /* IPU_WORDS words, the caller's */
    uint32_t *words;
    uint32_t count[IPU_COUNT_KINDS];
} Ipu;

void ipu_init(Ipu *s, uint32_t *words);
/* Every register to its reset value. */
void ipu_reset(Ipu *s);
uint32_t ipu_read(Ipu *s, uint32_t offset);
void ipu_write(Ipu *s, uint32_t offset, uint32_t value);
/* Whether a display is scanning out: an interface enabled and a display channel enabled,
 * which is what the kernel's hand-over looks at. */
bool ipu_scanning(const Ipu *s);
/* A frame of the display has ended; or n of them since the caller last said, of which only
 * the last can still be seen: n ends of frame counted and the status set. No buffer is taken
 * at a frame's end: the caller calls ipu_take IPU_TAKE_NS after it. */
void ipu_frames(Ipu *s, uint32_t n);
/* The instant after a frame's end when the unit takes a ready buffer (above). */
void ipu_take(Ipu *s);
/* The unit's two lines: its synchronous interrupts (registers 1 to 4 and 11 to 15) and
 * its errors (5 to 10): any status bit whose control bit is set. */
bool ipu_sync_line(const Ipu *s);
bool ipu_error_line(const Ipu *s);

/*
 * The picture: what channel 23 scans out, from its parameter memory (CPMEM, two words of
 * 160 bits a channel; the fields' places are the kernel driver's, ipu-cpmem.c). A pixel is
 * `bits` wide in memory, little-endian; each colour is `length` bits wide and begins
 * `offset` bits below the pixel's top bit: red, green, blue, then the unused or alpha part.
 */
typedef struct IpuPicture {
    uint32_t address;       /* of the buffer being scanned out: one of the channel's two */
    uint32_t width;
    uint32_t height;
    uint32_t stride;        /* bytes a line */
    uint32_t bits;          /* a pixel: 16, 24 or 32 */
    uint8_t length[4];
    uint8_t offset[4];
} IpuPicture;

/* What is scanned out now. False when no display runs on channel 23, or when its format is
 * one this model does not draw (not interleaved RGB of 16, 24 or 32 bits), which is
 * counted. */
bool ipu_picture(Ipu *s, IpuPicture *picture);
/* A pixel of that picture, as it lies in memory, to eight bits a colour: a colour of
 * eight bits is unchanged; a narrower one is widened by repeating its top bits. */
void ipu_pixel(const IpuPicture *picture, uint32_t pixel, uint8_t rgb[3]);

#endif
