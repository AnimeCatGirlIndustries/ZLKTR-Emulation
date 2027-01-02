"""Stock decoder and rectangle probes after normal application reset."""

import os
import struct

import pxp
from bitmap import (
    BASE,
    HEIGHT,
    SIDE,
    WIDTH,
    decode,
    encode,
    inventory,
    preview,
    smiley,
    substitute,
)
from unicorn import UC_PROT_EXEC, UC_PROT_READ
from unicorn.arm_const import (
    UC_ARM_REG_LR,
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R2,
    UC_ARM_REG_R3,
    UC_ARM_REG_R4,
    UC_ARM_REG_SP,
)

# Scratch ranges in the harness's SDRAM window, outside initialized memory.
DICTIONARY = 0x80800000
OUTPUT = 0x80900000
WIDGET = 0x80A00000
GUARD = bytes([0xA5]) * 16


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def unpack(cpu, run_to, start, size):
    sp = cpu.reg_read(UC_ARM_REG_SP)
    cpu.mem_write(OUTPUT - 16, GUARD + bytes([0xCC]) * size + GUARD)
    cpu.reg_write(UC_ARM_REG_R0, BASE + start)
    cpu.reg_write(UC_ARM_REG_R1, OUTPUT)
    cpu.reg_write(UC_ARM_REG_R2, 0)
    cpu.reg_write(UC_ARM_REG_R3, 0)
    cpu.reg_write(UC_ARM_REG_LR, 0x2F001)
    run_to(cpu, 0x800BBDCE, 0x2F000, size * 80 + 5000)
    check(cpu.reg_read(UC_ARM_REG_SP) == sp, "decoder stack imbalance")
    data = cpu.mem_read(OUTPUT - 16, size + 32)
    check(data[:16] == data[-16:] == GUARD, "decoder guard changed")
    return bytes(data[16:-16])


def rectangle(cpu, run_to, asset, *, center=False):
    # Enter after the bitmap setter. Supply only its size and a zero rectangle.
    sp = cpu.reg_read(UC_ARM_REG_SP)
    frame = sp - 64
    cpu.reg_write(UC_ARM_REG_SP, frame)
    cpu.mem_write(frame, bytes(32))
    cpu.reg_write(UC_ARM_REG_R4, WIDGET)
    cpu.mem_write(WIDGET + 156, struct.pack("<I", WIDGET + 256))
    cpu.mem_write(WIDGET + 256 + 32, struct.pack("<II", asset.width, asset.height))
    if center:
        # The second stop lies inside a translated block from the stock case.
        cpu.ctl_flush_tb()
        # Replace just the two placement arguments in live registers.
        cpu.reg_write(UC_ARM_REG_R0, (WIDTH - asset.width) // 2)
        run_to(cpu, 0x800C9ADA, 0x800C9AFA)
        cpu.reg_write(UC_ARM_REG_R0, (HEIGHT - asset.height) // 2)
        run_to(cpu, 0x800C9AFA, 0x800C9BFA)
    else:
        run_to(cpu, 0x800C9AD8, 0x800C9BFA)
    check(cpu.reg_read(UC_ARM_REG_SP) == frame, "layout stack imbalance")
    cpu.reg_write(UC_ARM_REG_SP, sp)
    return struct.unpack("<4I", cpu.mem_read(frame + 8, 16))


def prepare_gui(cpu):
    # Enable execution of the GUI code only. Provide the original allocator's
    # cached 15,610-byte workspace in unused simulated SDRAM.
    cpu.mem_protect(0x800A2000, 0x2C000, UC_PROT_READ | UC_PROT_EXEC)
    cpu.mem_write(0x8034C918, struct.pack("<I", DICTIONARY))


def verify(cpu, run_to):
    prepare_gui(cpu)
    data = bytes(cpu.mem_read(BASE, 842623))
    assets = inventory(data)
    count = 0
    for asset in assets:
        for i, (start, end) in enumerate(asset.frames):
            packed = data[start:end]
            pixels = decode(packed, asset.size)
            padding = bytes(4) if i == len(asset.frames) - 1 else b""
            check(
                encode(pixels) + padding == packed,
                f"frame {count}: compression mismatch",
            )
            check(
                unpack(cpu, run_to, start, asset.size) == pixels,
                f"frame {count}: ARM decode mismatch",
            )
            count += 1
    check((len(assets), count) == (136, 216), "unexpected stock inventory")
    print(
        f"PASS: {len(assets)} bitmaps, {count} byte-exact encodes and stock ARM decodes",
        flush=True,
    )
    logo = next(a for a in assets if a.name == "pioneerdj_logo")
    start, end = logo.frames[0]
    check(struct.unpack_from("<I", data, 0xC9D18)[0] == BASE + end + 12, "logo link")
    check(rectangle(cpu, run_to, logo) == (78, 108, 242, 132), "stock logo placement")
    pixels = smiley()
    changed = substitute(data, logo, pixels)
    updated = inventory(changed)
    new = updated[assets.index(logo)]
    check(
        new.frames == logo.frames and (new.width, new.height) == (SIDE, SIDE),
        "replacement geometry",
    )
    left = logo.descriptor - 24
    check(
        changed[:left] == data[:left] and changed[end:] == data[end:],
        "unrelated change",
    )
    cpu.mem_write(BASE + left, bytes(changed[left:end]))
    try:
        decoded = unpack(cpu, run_to, start, new.size)
        check(decoded == pixels, "fixture decode")
        bounds = rectangle(cpu, run_to, new, center=True)
        check(bounds == (112, 72, 208, 168), f"fixture layout {bounds}")
    finally:
        cpu.mem_write(BASE + left, data[left:end])
        check(cpu.mem_read(BASE, len(data)) == data, "resource restoration")
    print(
        f"PASS: smiley at {bounds}, {len(encode(pixels))}/{end - start} bytes, resource restored"
    )
    composite(cpu, run_to, decoded, bounds)
    if path := os.environ.get("JOG_PREVIEW"):
        with open(path, "xb") as output:
            output.write(preview(decoded, bounds))


def composite(cpu, run_to, rgba, bounds):
    # Use separate simulated DMA scratch for a synthetic BGRA staging buffer.
    src, dst = 0x80B00000, 0x80C00000
    pitch = WIDTH * 2
    size = pitch * HEIGHT
    model = pxp.Pxp(cpu.mem_read, cpu.mem_write, (src, dst + size))
    writes = []

    def write(_, offset, width, value, data):
        writes.append((offset, value))
        model.write(offset, value, width)

    cpu.mmio_map(
        pxp.BASE, 4096, lambda _, off, n, data: model.read(off, n), None, write, None
    )
    saved = cpu.context_save()

    def probe(start, skip, stop, args, expected):
        writes.clear()
        cpu.reg_write(UC_ARM_REG_SP, 0x20007000)
        for i, v in enumerate(args[:4]):
            cpu.reg_write(UC_ARM_REG_R0 + i, v)
        cpu.mem_write(0x20007000, struct.pack(f"<{len(args) - 4}I", *args[4:]))
        run_to(cpu, start, skip)
        run_to(cpu, skip + 4, stop)
        check(writes == expected and model.read(16) == 1, f"PxP submit {writes}")
        run_to(cpu, 0x199DC, 0x199F6)
        check(writes == expected + [(24, 1)] and model.read(16) == 0, "PxP completion")
        cpu.context_restore(saved)

    def output(address, w, h):
        return [
            (0x20, 14),
            (0x30, address),
            (0x40, 0),
            (0x50, pitch),
            (0x60, (w - 1) << 16 | (h - 1)),
            (4, 1),
        ]

    cpu.mem_write(dst - 16, GUARD + b"\xcc" * size + GUARD)
    probe(
        0x19732,
        0x19752,
        0x197B0,
        [dst, pitch, WIDTH, HEIGHT, 14, 0],
        [(0x90, 0x10001), (0xA0, 0), (0x100, 0), (0x70, 0x10001), (0x80, 0)]
        + output(dst, WIDTH, HEIGHT),
    )
    check(cpu.mem_read(dst, size) == bytes(size), "PxP fill")
    x, y, right, bottom = bounds
    w, h = right - x, bottom - y
    target = dst + y * pitch + x * 2
    bgra = bytearray(rgba)
    bgra[::4], bgra[2::4] = rgba[2::4], rgba[::4]
    cpu.mem_write(src, bytes(bgra))
    probe(
        0x197C2,
        0x197EE,
        0x198F4,
        [target, src, pitch, w * 4, w, h, 14, 0, 0xFF000000],
        [
            (0x150, 0),
            (0x160, src),
            (0x170, w * 4),
            (0x150, 0xFF00),
            (0x90, 0),
            (0xA0, w << 16 | h),
            (0x100, 0),
            (0x70, 0x10001),
            (0x80, 0),
        ]
        + output(target, w, h),
    )
    expected = bytearray(size)
    for i, (r, g, b, a) in enumerate(struct.iter_unpack("4B", rgba)):
        pos = (y + i // w) * pitch + (x + i % w) * 2
        struct.pack_into("<H", expected, pos, (r // 8) * 2048 + (g // 4) * 32 + b // 8)
    check(
        cpu.mem_read(dst - 16, size + 32) == GUARD + expected + GUARD, "PxP framebuffer"
    )
    print(
        "PASS: stock PxP fill, opaque blit and two IRQ acknowledgments, guarded RGB565 frame"
    )
