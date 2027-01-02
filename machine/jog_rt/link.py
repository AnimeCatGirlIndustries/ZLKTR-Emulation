"""Replay a bounded RT trace through the SPI device core linked into QEMU."""

import os
import shlex
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

MACHINE = Path(__file__).resolve().parents[1]
REPLY = 24
LIMIT = 64


def replay(trace):
    if not 0 < len(trace) <= LIMIT * REPLY or len(trace) % REPLY:
        raise ValueError("expected 1 to 64 whole jog replies")
    with TemporaryDirectory() as folder:
        exe = Path(folder) / "replay"
        subprocess.run(
            [
                *shlex.split(os.getenv("CC") or "zig cc"),
                "-std=c11",
                "-Wall",
                "-Werror",
                "-DXZ_HOST_TEST",
                "-I",
                MACHINE,
                MACHINE / "jog.c",
                MACHINE / "mcu_check.c",
                MACHINE.parent / "tests/models/jog_rt/replay.c",
                "-o",
                exe,
            ],
            check=True,
            timeout=120,
        )
        # Flush the final two queued replies.
        return subprocess.run(
            [exe],
            input=trace + bytes(2 * REPLY),
            stdout=subprocess.PIPE,
            timeout=5,
            check=True,
        ).stdout


if __name__ == "__main__":
    sys.stdout.buffer.write(replay(sys.stdin.buffer.read(LIMIT * REPLY + 1)))
