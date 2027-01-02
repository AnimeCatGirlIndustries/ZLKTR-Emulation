"""Fixture generation and differential boot of a trusted local RT stream."""

import hashlib
import json
import sys
from pathlib import Path

import graphics
from bitmap import BASE, inventory, smiley, substitute
from rt import boot, initialize, require, run_to, stock_image

START, END = 0x2278C, 0xD7B70
LEFT, RIGHT = 0x6088, 0x6898
REGIONS = json.loads(Path(__file__).with_name("reference-regions.json").read_text())[
    "runtime"
]
(SDRAM,) = [row for row in REGIONS if int(row["runtime_address"], 16) == BASE]
SIZE = SDRAM["output_bytes"]


def exact(source, n):
    data = source.read(n + 1)
    require(len(data) == n, "wrong input length")
    return data


def logo(data):
    return next(a for a in inventory(data) if a.name == "pioneerdj_logo")


def fixture(data):
    require(hashlib.sha256(data).hexdigest() == SDRAM["sha256"], "wrong stock SDRAM")
    asset = logo(data)
    require((asset.descriptor - 24, asset.frames[0][1]) == (LEFT, RIGHT), "logo span")
    new = substitute(data, asset, smiley())
    require(
        data[:LEFT] == new[:LEFT] and data[RIGHT:] == new[RIGHT:], "unrelated change"
    )
    return new


def verify(stream):
    blob = stock_image()
    expected = fixture(boot(blob, 0, True).mem_read(BASE, SIZE))
    cpu, kind = initialize(blob[:START] + stream + blob[END:], 0, True)
    require(kind == "runtime" and len(REGIONS) == 13, "wrong startup")
    for row in REGIONS:
        addr = int(row["runtime_address"], 16)
        actual = cpu.mem_read(addr, row["output_bytes"])
        require(
            actual == expected
            if addr == BASE
            else hashlib.sha256(actual).hexdigest() == row["sha256"],
            f"guest region mismatch {addr:#x}",
        )
    graphics.prepare_gui(cpu)
    asset = logo(expected)
    decoded = graphics.unpack(cpu, run_to, asset.frames[0][0], asset.size)
    require(decoded == smiley(), "guest bitmap mismatch")
    bounds = graphics.rectangle(cpu, run_to, asset)
    require(bounds == (78, 108, 174, 204), "stock placement changed")
    print("PASS: 13 regions, guest decode, unchanged placement code returned", bounds)
    graphics.composite(cpu, run_to, decoded, bounds)


if __name__ == "__main__":
    if sys.argv[1] == "fixture":
        require(not sys.stdout.isatty(), "binary output requires a pipe")
        sys.stdout.buffer.write(fixture(exact(sys.stdin.buffer, SIZE))[LEFT:RIGHT])
    elif sys.argv[1] == "verify-stream":
        verify(exact(sys.stdin.buffer, END - START))
