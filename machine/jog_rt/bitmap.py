"""Offline RT 4.08 bitmap resources. All offsets are relative to initialized SDRAM."""

import re
import struct
from dataclasses import dataclass

BASE = 0x80000000
WIDTH, HEIGHT = 320, 240
MAX_BYTES = WIDTH * HEIGHT * 4
CLEAR, END, FIRST, LIMIT = 256, 257, 258, 4096
SIDE = 96


def decode(data, size):
    """Little-endian LZW. Require both the terminator and the declared pixel count."""
    if not 0 < size <= MAX_BYTES:
        raise ValueError("invalid bitmap size")
    result = bytearray()
    width = 9
    bit = 0
    table = []
    previous = b""
    while bit + width <= len(data) * 8:
        offset = bit // 8
        code = (int.from_bytes(data[offset : offset + 3], "little") >> (bit % 8)) & (
            (1 << width) - 1
        )
        bit += width
        if code == CLEAR:
            table = [bytes([i]) for i in range(256)] + [None, None]
            width = 9
            previous = b""
            continue
        if code == END:
            if len(result) != size:
                raise ValueError("wrong output length")
            return bytes(result)
        if (
            not table
            or len(table) == LIMIT
            or code > len(table)
            or (code == len(table) and not previous)
        ):
            raise ValueError("invalid LZW code")
        entry = table[code] if code < len(table) else previous + previous[:1]
        if len(result) + len(entry) > size:
            raise ValueError("pixel overrun")
        result.extend(entry)
        if previous:
            table.append(previous + entry[:1])
            if len(table) == 1 << width and width < 12:
                width += 1
        previous = entry
    raise ValueError("missing LZW terminator")


def encode(pixels):
    """Emit word-aligned frames. The resource has one extra lookahead word at its end."""
    if not 0 < len(pixels) <= MAX_BYTES:
        raise ValueError("invalid bitmap size")
    output = bytearray()
    bits = pending = 0
    width = 9

    def emit(code):
        nonlocal pending, bits
        pending |= code << bits
        bits += width
        while bits >= 8:
            output.append(pending & 255)
            pending >>= 8
            bits -= 8

    emit(CLEAR)
    table = {}
    prefix = pixels[0]
    for byte in pixels[1:]:
        pair = prefix, byte
        if pair in table:
            prefix = table[pair]
            continue
        emit(prefix)
        # The decoder adds the previous pair when it reads this code.
        index = FIRST + len(table)
        if index == LIMIT:
            emit(CLEAR)
            table.clear()
            width = 9
        else:
            if index == 1 << width:
                width += 1
            table[pair] = index
        prefix = byte
    emit(prefix)
    if FIRST + len(table) == 1 << width and width < 12:
        width += 1
    emit(END)
    if bits:
        output.append(pending)
    return bytes(output) + bytes(-len(output) % 4)


@dataclass(frozen=True)
class Bitmap:
    name: str
    descriptor: int
    width: int
    height: int
    frames: tuple

    @property
    def size(self):
        return self.width * self.height * 4


def inventory(data):
    assets = []
    previous_end = 0
    for match in re.finditer(rb"dpmb\x01\x00\x00\x00", data):
        at = match.start()
        if at % 4 or at + 52 > len(data):
            raise ValueError("invalid descriptor")
        _, _, w, h, _, count, _, meta, first, start, end, kind, name = (
            struct.unpack_from("<13I", data, at)
        )
        meta -= BASE
        start -= BASE
        end -= BASE
        name -= BASE
        if not (
            1 <= w <= WIDTH
            and 1 <= h <= HEIGHT
            and 1 <= count <= 16
            and kind == 1
            and previous_end <= meta == at - 24 * count
            and first == BASE + start
            and start == at + 52
            and start < end <= len(data) - 20
            and end % 4 == 0
            and 0 <= name < len(data)
        ):
            raise ValueError("invalid bitmap geometry or pointer")
        label = re.compile(rb"GuiResourcesg_img_(\w{1,80})\0").match(data, name)
        if not label or struct.unpack_from("<II", data, end + 8) != (
            BASE + at,
            BASE + end + 4,
        ):
            raise ValueError("invalid bitmap name or resource link")
        offsets = [
            start + struct.unpack_from("<I", data, m + 16)[0]
            for m in range(meta, at, 24)
        ]
        bounds = tuple(zip(offsets, offsets[1:] + [end]))
        if offsets[0] != start or any(a % 4 or a >= b for a, b in bounds):
            raise ValueError("invalid frame offsets")
        assets.append(Bitmap(label[1].decode(), at, w, h, bounds))
        previous_end = end + 20
    if not assets or len({a.name for a in assets}) != len(assets):
        raise ValueError("empty or ambiguous inventory")
    return assets


def smiley():
    """Original two-colour fixture, with integer pixel centres in half-pixels."""
    pixels = bytearray()
    for y in range(1 - SIDE, SIDE, 2):
        for x in range(1 - SIDE, SIDE, 2):
            rim = 83**2 <= x * x + y * y <= 93**2
            eye = (abs(x) - 28) ** 2 * 19**2 + (y + 26) ** 2 * 8**2 <= (8 * 19) ** 2
            arc = y >= 14 and 51**2 <= x * x + (y + 3) ** 2 <= 61**2
            cap = (abs(x) - 53) ** 2 + (y - 15) ** 2 <= 6**2
            pixels.extend(
                (255, 225, 0, 255) if rim or eye or arc or cap else (0, 0, 0, 255)
            )
    return bytes(pixels)


def substitute(data, asset, pixels):
    """Return a separate SDRAM snapshot. Preserve every pointer and adjacent resource."""
    if len(asset.frames) != 1 or len(pixels) != SIDE * SIDE * 4:
        raise ValueError("expected a single frame and a square fixture")
    start, end = asset.frames[0]
    packed = encode(pixels)
    if len(packed) + 4 > end - start:
        raise ValueError("replacement exceeds slot")
    copy = bytearray(data)
    struct.pack_into("<II", copy, asset.descriptor + 8, SIDE, SIDE)
    # Probe with four zero metadata words. Their semantics are still unknown.
    struct.pack_into("<4I", copy, asset.descriptor - 24, 0, 0, 0, 0)
    copy[start:end] = packed + bytes(end - start - len(packed))
    return copy


def preview(rgba, bounds):
    """Host-side PNG of the opaque fixture in the measured rectangle on black."""
    import zlib

    x, y, right, bottom = bounds
    if not (
        0 <= x < right <= WIDTH
        and 0 <= y < bottom <= HEIGHT
        and right - x == bottom - y == SIDE
        and len(rgba) == SIDE * SIDE * 4
    ):
        raise ValueError("invalid fixture rectangle")
    stride = 1 + WIDTH * 3  # PNG filter byte 0, then RGB
    frame = bytearray(stride * HEIGHT)
    for row in range(SIDE):
        pos = (y + row) * stride + 1 + x * 3
        for col in range(SIDE):
            offset = (row * SIDE + col) * 4
            frame[pos : pos + 3] = rgba[offset : offset + 3]
            pos += 3

    def chunk(tag, data):
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data))
        )

    header = struct.pack(">IIBBBBB", WIDTH, HEIGHT, 8, 2, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(frame))
        + chunk(b"IEND", b"")
    )
