"""The speed probe's initramfs: /init (the static program) and /dev/console, as a newc cpio.

    uv run python -I tests/speed/cpio.py INIT OUT
"""
import sys

def entry(name, mode, data=b"", rdev=(0, 0)):
    name = name.encode() + b"\0"
    head = b"070701" + b"".join(b"%08X" % v for v in (
        0, mode, 0, 0, 1, 0, len(data), 0, 0, rdev[0], rdev[1], len(name), 0))
    out = head + name
    out += b"\0" * ((4 - len(out) % 4) % 4)
    out += data
    out += b"\0" * ((4 - len(out) % 4) % 4)
    return out

init, out = sys.argv[1], sys.argv[2]
body = entry("dev", 0o040755) + entry("dev/console", 0o020600, rdev=(5, 1))
body += entry("init", 0o100755, open(init, "rb").read()) + entry("TRAILER!!!", 0)
open(out, "wb").write(body)
