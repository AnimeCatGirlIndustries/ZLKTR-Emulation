import hashlib
import struct
import unittest

from trial import Trial, capacity, validate


class LosingFlash(bytearray):
    """Power lost at the access numbered `left`, counted from 1."""

    def __init__(self, data, left):
        super().__init__(data)
        self.left = left

    def access(self):
        self.left -= 1
        if not self.left:
            raise InterruptedError

    def __setitem__(self, key, value):
        self.access()
        super().__setitem__(key, value)

    def __getitem__(self, key):
        self.access()
        return super().__getitem__(key)


class TrialTests(unittest.TestCase):
    def setUp(self):
        self.app = struct.pack("<II", 0x20050000, 65) + bytes(800)
        self.digest = hashlib.sha256(self.app).digest()

    def test_bad_vectors_and_size(self):
        for sp, pc in [
            (0x20050008, 65),
            (0x20000000, 65),
            (0x20040001, 65),
            (0x20050000, 64),
            (0x20050000, 1),
            (0x20050000, 809),
        ]:
            with self.assertRaises(ValueError):
                validate(struct.pack("<II", sp, pc) + self.app[8:])
        for bad in (b"", self.app + bytes(capacity)):
            with self.assertRaises(ValueError):
                validate(bad)

    def test_interrupt_every_access_and_consume_once(self):
        t = Trial()
        for access in range(1, 7):  # the erase, four pages and the readback
            t.program(self.app, self.digest)
            t.flash = LosingFlash(t.flash, access)
            with self.assertRaises(InterruptedError):
                t.program(self.app, self.digest)
            self.assertIsNone(t.boot())
            t.flash = bytearray(capacity)
        t.program(self.app, self.digest)
        self.assertEqual(t.boot(), self.app)
        self.assertIsNone(t.boot())

    def test_failed_replacement_revokes_old_trial(self):
        t = Trial()
        t.program(self.app, self.digest)
        with self.assertRaises(ValueError):
            t.program(self.app, bytes(32))
        self.assertIsNone(t.boot())

    def test_recheck_after_corruption(self):
        t = Trial()
        t.program(self.app, self.digest)
        t.flash[100] ^= 1
        with self.assertRaises(ValueError):
            t.boot()
        self.assertIsNone(t.boot())
