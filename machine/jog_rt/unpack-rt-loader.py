"""Offline reconstruction of the RT resident loader; no firmware execution."""
from pathlib import Path
import hashlib
import json
import struct

from context import ROOT as root, IMAGE
data = IMAGE.read_bytes()

def u32(at):
    return struct.unpack_from('<I', data, at)[0]

def unpack(start, end):
    pos = start
    out = bytearray()
    def get():
        nonlocal pos
        assert pos < end
        value = data[pos]
        pos += 1
        return value
    while pos < end:
        tag = get()
        literal = tag & 3
        if literal == 0:
            literal = get() + 3
        match = tag >> 4
        if match == 15:
            match += get()
        for _ in range(literal - 1):
            out.append(get())
        if match:
            low = get()
            high = (tag >> 2) & 3
            if high == 3:
                high = get()
            distance = low + (high << 8)
            assert 0 < distance <= len(out)
            for _ in range(match + 2):
                out.append(out[-distance])
        assert len(out) < 16 * 1024 * 1024
    assert pos == end
    return bytes(out)

rows = []
parts = []
for entry in range(0x26d8, 0x2768, 16):
    assert (entry + u32(entry)) & 0xffffffff == 0x262f
    params = entry + 4
    start = params + u32(params)
    encoded = u32(params + 4)
    dest = u32(params + 8)
    assert encoded & 1 == 0
    end = start + (encoded >> 1)
    out = unpack(start, end)
    name = f'rt-loader-{dest:08x}.bin'
    (root / name).write_bytes(out)
    parts.append((dest, out))
    rows.append({'entry': hex(entry), 'input_start': hex(start), 'input_end': hex(end),
                 'runtime_address': hex(dest), 'runtime_end': hex(dest + len(out)),
                 'output_bytes': len(out), 'file': name,
                 'sha256': hashlib.sha256(out).hexdigest()})
itcm = [(at, buf) for at, buf in parts if at < 0x20000]
joined = bytearray(max(at + len(buf) for at, buf in itcm))
used = set()
for at, buf in itcm:
    cells = set(range(at, at + len(buf)))
    assert not cells & used
    used |= cells
    joined[at:at + len(buf)] = buf
(root / 'rt-loader-itcm.bin').write_bytes(joined)
(root / 'rt-loader-segments.json').write_text(json.dumps(rows, indent=2) + '\n')
print(f'PASS: reconstructed {len(rows)} loader regions')
