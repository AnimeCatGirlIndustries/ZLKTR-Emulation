"""Boot our ELF and optionally compare it with a locally supplied RT image."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

TOOLS = Path(__file__).resolve().parent
PASS_LINE = b'PASS: bare-metal startup, RAM and CRC-16/X-25'
SAMPLES = [1, 2, 3, 0, 0xffffffff, 0x20000, 0x10000, 0, 0x10002, 0]


def smoke(elf, run):
    result = subprocess.run([
        'qemu-system-arm', '-M', 'mps2-an500', '-cpu', 'cortex-m7',
        '-display', 'none', '-serial', 'none', '-monitor', 'none', '-nic', 'none',
        '-semihosting-config', 'enable=on,target=native', '-kernel', str(elf),
        '-d', 'guest_errors,unimp', '-D', str(run / 'guest.log')
    ], capture_output=True, timeout=15, check=True)
    output = result.stdout + result.stderr
    if PASS_LINE not in output or (run / 'guest.log').stat().st_size:
        raise RuntimeError('bare-metal startup or guest access failed')
    rows = re.findall(rb'^ENC ([0-9a-f]{8}) ([0-9a-f]{4}) ([01])$', output, re.M)
    trace = [[int(x, 16) for x in row] for row in rows]
    if [row[0] for row in trace] != SAMPLES:
        raise RuntimeError('missing or unexpected encoder samples')
    (run / 'encoder.json').write_text(json.dumps(trace))
    print(PASS_LINE.decode(), flush=True)


def stock(image, run):
    env = dict(os.environ, JW_RUN_DIR=str(run), JW_IMAGE=str(image))

    def execute(script):
        result = subprocess.run([sys.executable, '-B', str(TOOLS / script)],
                                env=env, capture_output=True)
        if result.returncode:
            # Expose only the synthetic sample number, never debugger output.
            log = run / 'qemu-functions/gdb.stdout'
            if script == 'emulate-rt-functions.py' and log.exists():
                failure = re.search(rb'^ENCFAIL ([0-9]+)$', log.read_bytes(), re.M)
                if failure and int(failure[1]) < len(SAMPLES):
                    raise RuntimeError(f'encoder mismatch at zero-based sample {int(failure[1])}')
            raise RuntimeError(f'{script} failed. Private output suppressed.')

    baseline = json.loads((TOOLS / 'reference-regions.json').read_text())
    for kind in ['runtime', 'loader']:
        execute(f'unpack-rt-{kind}.py')
        rows = json.loads((run / f'rt-{kind}-segments.json').read_text())
        actual = [{'runtime_address': r['runtime_address'], 'output_bytes': r['output_bytes'],
                   'sha256': hashlib.sha256((run / r['file']).read_bytes()).hexdigest()}
                  for r in rows]
        if actual != baseline[kind]:
            raise RuntimeError(f'{kind} reconstruction differs from baseline')
    print('PASS: 13 application and 9 loader region hashes', flush=True)
    for kind in ['functions', 'loader']:
        execute(f'emulate-rt-{kind}.py')
    print(f'PASS: {len(SAMPLES)} encoder comparisons, 22 decompressions, 15 CRC cases, '
          '18 packet cases, 8192 intake blocks and 4 flash-worker cases')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=['firmware', 'smoke'])
    parser.add_argument('--elf', type=Path, required=True)
    args = parser.parse_args()
    if sys.flags.optimize:
        parser.error('Python optimization disables harness assertions')
    required = ['qemu-system-arm']
    if args.mode == 'firmware':
        from identity import EXPECTED_IMAGE
        image = Path(os.environ.get('JOG_RT_IMAGE', '')).resolve()
        if not image.is_file() or image.stat().st_size != 8 << 20 or (
                hashlib.sha256(image.read_bytes()).hexdigest() != EXPECTED_IMAGE):
            parser.error('set JOG_RT_IMAGE to the inspected 1.26 LCD_RT.bin (missing or hash mismatch)')
        required += ['arm-none-eabi-gdb', 'arm-none-eabi-as', 'arm-none-eabi-ld', 'arm-none-eabi-nm']
    for command in required:
        if not shutil.which(command):
            parser.error(f'required executable not found: {command}')
    with tempfile.TemporaryDirectory(prefix='jog-') as directory:
        run = Path(directory).resolve()
        smoke(args.elf.resolve(), run)
        if args.mode == 'firmware':
            stock(image, run)


if __name__ == '__main__':
    main()
