"""Run original jog routines on a host-only QEMU Cortex-M7.

This is a function harness, not a jog-board or firmware boot emulator.
No firmware is embedded here. Inputs are the locally extracted official image
and the earlier reconstruction manifest. The ENC1 pointer and an SDRAM output buffer are
relocated to available MPS2 SRAM; original function instructions are unchanged.
"""
from pathlib import Path
import hashlib
import json
import re
import shutil
import struct
import subprocess
import time

from context import ROOT, IMAGE
WORKTREE = ROOT
OUT = ROOT / 'qemu-functions'
OUT.mkdir(exist_ok=True)
rows = json.loads((ROOT / 'rt-runtime-segments.json').read_text())
qemu = shutil.which('qemu-system-arm')
gdb = shutil.which('arm-none-eabi-gdb')
assert qemu and gdb
socket = Path('functions.sock')
assert not (WORKTREE / socket).exists(), 'another harness may be running'
FLASH = 0x60000000
PARAM = 0x00300000
STOP = 0x00200000
STACK = 0x203ff000
BUFFER = 0x20100000
CANARY = b'\xA5' * 16

def crc_x25(data):
    crc = 0xffff
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0x8408 if crc & 1 else 0)
    return crc ^ 0xffff

def saved(name, data):
    path = OUT / name
    path.write_bytes(data)
    return path

commands = [
    'set pagination off', 'set confirm off', 'set endian little',
    f'target remote {socket}', f'hbreak *{STOP:#x}',
]

def restore(path, address):
    commands.append(f'restore {path} binary {address:#x}')

def invoke(address, r0, r1=0):
    commands.extend([
        'set $xpsr = 0x01000000', f'set $sp = {STACK:#x}',
        f'set $lr = {STOP | 1:#x}', f'set $r0 = {r0:#x}',
        f'set $r1 = {r1:#x}', 'set $r9 = 0',
        f'set $pc = {address:#x}', 'continue',
        f'if $pc != {STOP:#x}', '  error unexpected stop', 'end',
        f'if $sp != {STACK:#x}', '  error stack not restored', 'end',
    ])

for i, row in enumerate(rows):
    start, end = int(row['input_start'], 16), int(row['input_end'], 16)
    destination = int(row['runtime_address'], 16)
    actual = BUFFER if destination == 0x80000000 else destination
    length = row['output_bytes']
    # The init handler takes a relative source offset, twice encoded length,
    # and the output address. Bit zero of the encoded length stays clear.
    params = struct.pack('<III', (FLASH + start - PARAM) & 0xffffffff,
                         (end - start) << 1, actual)
    restore(saved(f'params-{i:02d}.bin', params), PARAM)
    restore(saved(f'guarded-{i:02d}.bin', CANARY + b'\xCD' * length + CANARY), actual - 16)
    invoke(0x60022602, PARAM)
    commands.extend([
        f'if $r0 != {PARAM + 12:#x}', '  error unexpected init continuation', 'end',
        f'dump binary memory {OUT / f"result-{i:02d}.bin"} {actual - 16:#x} {actual + length + 16:#x}',
        f'printf "DECOMPLETE {i:02d}\\n"',
    ])

# Load the validated reconstruction for the separate CRC routine experiment.
restore(ROOT / 'rt-runtime-itcm.bin', 0)
restore(ROOT / 'rt-runtime-2000ac50.bin', 0x2000ac50)
cases = [
    ('empty', b''), ('standard', b'123456789'),
    ('zero-reply', bytes(20)), ('zero-request', bytes(144)),
    ('ff-reply', b'\xff' * 20), ('ff-request', b'\xff' * 144),
    ('ascending-reply', bytes(range(20))), ('ascending-request', bytes(range(144))),
    ('all-byte-values', bytes(range(256))),
    ('pattern-request', bytes((i * 37 + 11) & 255 for i in range(144))),
]
for i, (name, data) in enumerate(cases):
    restore(saved(f'crc-input-{i:02d}.bin', data or b'\0'), BUFFER)
    invoke(0x1a40e, BUFFER, len(data))
    expected = crc_x25(data)
    commands.extend([
        f'printf "CRC {name} %04x\\n", $r0',
        f'if $r0 != {expected:#x}', '  error CRC mismatch', 'end',
    ])
# Redirect only the ENC1 base literal to synthetic registers in SRAM.
# Execute the original upper/held-lower reads, sampler and direction logic.
encoder = json.loads((ROOT / 'encoder.json').read_text())
state = 0x2004692c
restore(saved('enc-pointer.bin', struct.pack('<I', BUFFER)), 0x1c640)
restore(saved('enc-state.bin', bytes(6)), state)
for i, (raw, count, direction_bit) in enumerate(encoder):
    restore(saved(f'enc-{i}.bin', struct.pack('<H4xH', raw >> 16, raw & 0xffff)), BUFFER + 0xe)
    invoke(0x1c5b8, 0)
    commands.extend([
        f'if *(unsigned short*){state + 2:#x} != {count} || *(unsigned char*){state:#x} != {1-direction_bit}',
        f'  printf "ENCFAIL {i}\\n"', '  quit 1', 'end',
        f'printf "ENCOK {i}\\n"',
    ])
commands.extend(['disconnect', 'quit'])
script = OUT / 'functions.gdb'
script.write_text('\n'.join(commands) + '\n')
command = [qemu, '-M', 'mps2-an500', '-cpu', 'cortex-m7',
           '-display', 'none', '-serial', 'none', '-monitor', 'none',
           '-nic', 'none', '-S', '-gdb', f'unix:{socket},server=on,wait=off',
           '-device', f'loader,file={IMAGE},addr={FLASH:#x},force-raw=on',
           '-d', 'guest_errors,unimp', '-D', str(OUT / 'qemu-guest.log')]
started = time.monotonic()
with (OUT / 'qemu.stderr').open('w') as err:
    process = subprocess.Popen(command, cwd=WORKTREE, stdout=err, stderr=err)
    try:
        deadline = time.monotonic() + 5
        while not (WORKTREE / socket).exists():
            assert process.poll() is None, (OUT / 'qemu.stderr').read_text()
            assert time.monotonic() < deadline, 'QEMU debug socket timeout'
            time.sleep(0.02)
        result = subprocess.run([gdb, '-nx', '-nh', '-q', '--batch', '-x', str(script)],
                                cwd=WORKTREE, capture_output=True, text=True, timeout=45)
        (OUT / 'gdb.stdout').write_text(result.stdout)
        (OUT / 'gdb.stderr').write_text(result.stderr)
        assert result.returncode == 0, result.stderr + '\n' + result.stdout[-2000:]
    finally:
        process.terminate()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        (WORKTREE / socket).unlink(missing_ok=True)

decompressed = []
for i, row in enumerate(rows):
    result_bytes = (OUT / f'result-{i:02d}.bin').read_bytes()
    assert result_bytes[:16] == CANARY and result_bytes[-16:] == CANARY, row
    actual = result_bytes[16:-16]
    expected = (ROOT / row['file']).read_bytes()
    assert actual == expected, row
    assert hashlib.sha256(actual).hexdigest() == row['sha256'], row
    decompressed.append({'runtime_address': row['runtime_address'],
                         'bytes': len(actual), 'sha256': row['sha256'],
                         'exact_match': True, 'adjacent_guards_intact': True,
                         'relocated_destination': row['runtime_address'] == '0x80000000'})
observed = dict(re.findall(r'^CRC (\S+) ([0-9a-f]{4})$', result.stdout, re.M))
assert re.findall(r'^ENCOK ([0-9]+)$', result.stdout, re.M) == [str(i) for i in range(len(encoder))]
assert len(observed) == len(cases)
assert len(re.findall(r'^DECOMPLETE ', result.stdout, re.M)) == len(rows)
assert not (OUT / 'qemu-guest.log').read_text(), 'unexpected MMIO or guest error'
report = {
    'scope': 'Original subroutines on generic Cortex-M7, not a board boot',
    'qemu_version': subprocess.check_output([qemu, '--version'], text=True).splitlines()[0],
    'gdb_version': subprocess.check_output([gdb, '--version'], text=True).splitlines()[0],
    'machine': 'mps2-an500', 'cpu': 'cortex-m7',
    'image_sha256': hashlib.sha256(IMAGE.read_bytes()).hexdigest(),
    'qemu_command': command, 'gdb_exit_status': result.returncode,
    'elapsed_seconds': round(time.monotonic() - started, 3),
    'decompressor_address': '0x60022602', 'crc_address': '0x1a40e',
    'decompressed': decompressed,
    'decompressed_bytes': sum(row['bytes'] for row in decompressed),
    'crc_cases': [{'name': name, 'length': len(data), 'expected': f'{crc_x25(data):04x}',
                   'observed': observed[name]} for name, data in cases],
    'guest_error_log_bytes': (OUT / 'qemu-guest.log').stat().st_size,
    'limitations': ['NXP peripherals and reset sequence not emulated',
                    'One SDRAM destination relocated to MPS2 SRAM',
                    'CRC routine loaded from independently reconstructed code',
                    'No RTOS tasks, SPI transactions, display or flash programming run'],
}
(OUT / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
print(json.dumps({key: report[key] for key in (
    'scope', 'qemu_version', 'gdb_exit_status', 'elapsed_seconds',
    'decompressed_bytes', 'crc_cases', 'guest_error_log_bytes')}, indent=2))
print(f'PASS: {len(rows)} original decompressions matched; {len(cases)} original CRC calls matched')
