"""A single-owner, volatile trial slot. No physical flash interface."""

import hashlib
import struct

capacity = 192 * 1024  # ITCM bytes
PAGE = 256
DTCM = 0x20000000
DTCM_SIZE = 320 * 1024


def validate(image):
    if not 66 <= len(image) <= capacity:
        raise ValueError("bad trial length")
    sp, reset = struct.unpack_from("<II", image)
    if sp % 8 or not DTCM + 4096 <= sp <= DTCM + DTCM_SIZE:
        raise ValueError("bad initial stack")
    if not reset & 1 or not 64 <= reset - 1 <= len(image) - 2:
        raise ValueError("bad Thumb entry")


class Trial:
    def __init__(self):
        self.flash = bytearray(capacity)
        self.pending = None

    def program(self, image, digest):
        """Only completion publishes."""
        self.pending = None
        validate(image)
        self.flash[:] = b"\xff" * capacity
        for start in range(0, len(image), PAGE):
            page = image[start : start + PAGE]
            self.flash[start : start + len(page)] = page
        if hashlib.sha256(self.flash[: len(image)]).digest() != digest:
            raise ValueError("trial readback failed")
        self.pending = len(image), digest

    def boot(self):
        ticket, self.pending = self.pending, None
        if ticket is None:
            return None
        length, digest = ticket
        image = bytes(self.flash[:length])
        if hashlib.sha256(image).digest() != digest:
            raise ValueError("trial changed after verification")
        validate(image)
        return image
