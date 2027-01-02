"""Check the reply boundary using generated signals and an independent CRC."""

import subprocess
import sys
import unittest
from pathlib import Path

LINK = Path(__file__).resolve().parents[3] / "machine/jog_rt/link.py"


def sample(i):
    data = bytes(
        [1, 0, 0x44, 0, i & 1, 0, 1, 0, 0, i, 0, i + 1, 1, 0, 0, 0, 4, 8, 0, 0]
    )
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0x8408 if crc & 1 else 0)
    return data + (crc ^ 0xFFFF).to_bytes(2, "big") + bytes(2)


class LinkTest(unittest.TestCase):
    def test_wire(self):
        trace = b"".join(sample(i) for i in range(16))
        result = subprocess.run(
            [sys.executable, LINK], input=trace, capture_output=True, check=True
        )
        self.assertEqual(result.stdout, trace)
