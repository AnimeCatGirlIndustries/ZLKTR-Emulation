import unittest

from pxp import Pxp


class PxpTests(unittest.TestCase):
    def setUp(self):
        self.buf = bytearray(b"!" * 32)
        self.p = Pxp(lambda a, n: self.buf[a : a + n], self.write, (0, 32))
        for offset, value in [
            (0x20, 14),
            (0x30, 2),
            (0x40, 0),
            (0x50, 6),
            (0x60, 0x10001),
            (0x70, 0x10001),
            (0x80, 0),
            (0x90, 0x10001),
            (0xA0, 0),
            (0x100, 0xF81C08),
        ]:
            self.p.write(offset, value)

    def write(self, address, row):
        self.buf[address : address + len(row)] = row

    def test_fill_and_ack(self):
        self.p.write(4, 3)
        self.assertEqual(self.buf, b"!!" + (b"\xe1\xf8" * 2 + b"!!") * 2 + b"!" * 18)
        self.assertEqual(self.p.read(0), 2)
        self.assertEqual(self.p.read(16), 1)
        with self.assertRaises(ValueError):
            self.p.write(4, 1)
        self.p.write(24, 1)
        self.assertEqual(self.p.read(16), 0)

    def test_blit(self):
        self.buf[16:24] = bytes.fromhex("0000ffffff0000ff")
        self.buf[24:32] = bytes.fromhex("00ff00ffffffffff")
        for offset, value in [
            (0x90, 0),
            (0xA0, 0x20002),
            (0x150, 0xFF00),
            (0x160, 16),
            (0x170, 8),
            (4, 1),
        ]:
            self.p.write(offset, value)
        self.assertEqual(self.buf[:16], b"!!\x00\xf8\x1f\x00!!\xe0\x07\xff\xff!!!!")

    def test_bad_last_pixel_is_atomic(self):
        self.buf[16:] = b"\xff" * 15 + b"\x80"
        for k, v in [
            (0x90, 0),
            (0xA0, 0x20002),
            (0x150, 0xFF00),
            (0x160, 16),
            (0x170, 8),
        ]:
            self.p.write(k, v)
        with self.assertRaises(ValueError):
            self.p.write(4, 1)
        self.assertEqual(self.buf[:16], b"!" * 16)
        self.assertEqual(self.p.read(16), 0)

    def test_reject_before_write(self):
        for offset, value in [
            (0x50, 3),
            (0x100, 0x01000000),
            (0x20, 0),
            (0x60, 320 << 16),
            (0x70, 0),
            (0x90, 0),
            (0x30, 0xFFFFFFFF),
            (4, 5),
            (0x44, 1),
        ]:
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                self.p.write(offset, value)
                self.p.write(4, 1)
            self.assertEqual(self.buf, b"!" * 32)
            self.setUp()

    def test_reserved_pitch_bits(self):
        for offset in (0x50, 0x170):
            self.p.write(offset, 0xFFFF)
            with self.assertRaises(ValueError):
                self.p.write(offset, 0x10004)
            self.assertEqual(self.p.read(offset), 0xFFFF)
