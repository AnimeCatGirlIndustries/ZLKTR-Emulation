import random
import struct
import unittest

from bitmap import BASE, decode, encode, inventory, smiley, substitute


def sample():
    # Two one-pixel frames with separate offsets and a trailing resource link.
    first = encode(bytes(4))
    second = encode(bytes(range(4))) + bytes(4)  # final lookahead word
    pixels = 48 + 52
    end = pixels + len(first) + len(second)
    data = bytearray(end + 20)
    name = b"GuiResourcesg_img_demo\0"
    data.extend(name)
    struct.pack_into("<I", data, 40, len(first))
    struct.pack_into(
        "<13I",
        data,
        48,
        0x626D7064,
        1,
        1,
        1,
        0,
        2,
        0,
        BASE,
        BASE + pixels,
        BASE + pixels,
        BASE + end,
        1,
        BASE + end + 20,
    )
    data[pixels:end] = first + second
    struct.pack_into("<II", data, end + 8, BASE + 48, BASE + end + 4)
    return data


class BitmapTests(unittest.TestCase):
    def test_width_changes_and_resets(self):
        for source in (
            b"A" * 1024,
            bytes(range(255)),  # END is the first ten-bit code
            bytes(range(256)),
            random.Random(7).randbytes(25000),
        ):
            self.assertEqual(decode(encode(source), len(source)), source)

    def test_bad_streams(self):
        for data, size in [
            (b"", 4),
            (bytes(8), 4),
            (encode(b"data"), 3),
            (encode(b"data"), 5),
            (encode(b"data")[:3], 4),
        ]:
            with self.assertRaises(ValueError):
                decode(data, size)

    def test_frame_offsets(self):
        data = sample()
        (asset,) = inventory(data)
        self.assertEqual(asset.name, "demo")
        self.assertEqual(
            [decode(data[start:end], 4) for start, end in asset.frames],
            [bytes(4), bytes(range(4))],
        )
        for offset, value in [
            (40, 0),
            (48 + 28, BASE - 1),
            (48 + 40, BASE + 9999),
            (48 + 8, 321),
        ]:
            bad = data.copy()
            struct.pack_into("<I", bad, offset, value)
            with self.assertRaises(ValueError):
                inventory(bad)

    def test_reject_multi_frame_replacement(self):
        data = sample()
        before = bytes(data)
        with self.assertRaises(ValueError):
            substitute(data, inventory(data)[0], smiley())
        self.assertEqual(data, before)

    def test_fixture(self):
        art = smiley()
        self.assertEqual(len(art), 96 * 96 * 4)
        self.assertLessEqual(len(encode(art)) + 4, 1988)
        self.assertEqual(decode(encode(art), len(art)), art)

    def test_preview_bounds_and_colour(self):
        import zlib

        from bitmap import preview

        png = preview(smiley(), (112, 72, 208, 168))
        size = struct.unpack_from(">I", png, 33)[0]
        raster = zlib.decompress(png[41 : 41 + size])
        self.assertEqual(len(raster), 240 * 961)
        self.assertEqual(raster[75 * 961 + 481 : 75 * 961 + 484], bytes([255, 225, 0]))
        self.assertEqual(raster[120 * 961 + 481 : 120 * 961 + 484], bytes(3))
        with self.assertRaises(ValueError):
            preview(smiley(), (-1, 72, 95, 168))

    def test_oversize_replacement(self):
        from dataclasses import replace

        data = sample()
        (a,) = inventory(data)
        with self.assertRaisesRegex(ValueError, "exceeds"):
            substitute(data, replace(a, frames=a.frames[:1]), smiley())
