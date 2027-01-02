"""Explicit private input/output paths, supplied by the emulator runner."""
import hashlib
import os
from pathlib import Path

from identity import EXPECTED_IMAGE

ROOT = Path(os.environ['JW_RUN_DIR']).resolve(strict=True)
IMAGE = Path(os.environ['JW_IMAGE']).resolve(strict=True)
if hashlib.sha256(IMAGE.read_bytes()).hexdigest() != EXPECTED_IMAGE:
    raise SystemExit('RT image hash mismatch; this harness requires the inspected 1.26 payload')
