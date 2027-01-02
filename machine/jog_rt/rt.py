"""Bounded Cortex-M7 trial runner and in-place stock comparison."""

import hashlib
import json
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from graphics import verify
from identity import EXPECTED_IMAGE
from motion import COMPARE, Motion
from trial import DTCM, DTCM_SIZE, Trial, capacity, validate
from unicorn import (
    UC_ARCH_ARM,
    UC_ERR_INSN_INVALID,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    UC_PROT_EXEC,
    UC_PROT_READ,
    UC_PROT_WRITE,
    Uc,
    UcError,
)
from unicorn.arm_const import (
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R5,
    UC_ARM_REG_R6,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M7,
)

FLASH = 0x60000000
TMR = 0x401DC000
ENC = 0x403C8000
HOST = 0x50000000
# Raw encoder, captured ticks (None = no edge), channel 2 compare pending.
EVENTS = [
    (0, None, False),
    (4, 25, False),
    (8, 37, False),
    (12, 14467, False),
    (16, 14468, False),
    (20, 65535, False),
    (16, 31, True),
    (16, None, True),
    (12, 48, False),
    (8, 0, False),
    (0xFFFFFFFF, 7, False),
    (0, 8, False),
]
# A continuous phase step, stop just short of compare, timeout, reverse.
motion = Motion()
EVENTS.extend(
    [
        motion.advance(20, 1),
        motion.advance(COMPARE - 1),
        motion.advance(1),
        motion.advance(1, -1),
    ]
)
# Packed as period:16, armed:8, valid:8.
EXPECTED = [
    0,
    0x100,
    0x250101,
    0x38830101,
    0xFFFF0100,
    0xFFFF0100,
    0x1F0101,
    0xFFFF0000,
    0xFFFF0100,
    0x101,
    0x70101,
    0x80101,
    0x140101,
    0x140101,
    0xFFFF0000,
    0xFFFF0100,
]


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def machine():
    cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M7)
    cpu.mem_map(0, capacity)
    cpu.mem_map(DTCM, DTCM_SIZE, UC_PROT_READ | UC_PROT_WRITE)
    for page in [TMR, ENC]:
        cpu.mem_map(page, 4096, UC_PROT_READ | UC_PROT_WRITE)
    return cpu


def put(cpu, address, value, width=2):
    cpu.mem_write(address, value.to_bytes(width, "little"))


def get(cpu, address, width=2):
    return int.from_bytes(cpu.mem_read(address, width), "little")


def inject(cpu, event):
    raw, ticks, timeout = event
    put(cpu, ENC + 14, raw >> 16)
    put(cpu, ENC + 20, raw & 65535)
    put(cpu, TMR + 0x24, ticks or 0)
    put(cpu, TMR + 0x2E, 0x480 | (0x800 if ticks is not None else 0))
    put(cpu, TMR + 0x4A, 123)
    put(cpu, TMR + 0x4E, 0x4000 | (0x8000 if timeout else 0))


def check_flags(cpu, event):
    require(
        get(cpu, TMR + 0x2E) == 0x480 and get(cpu, TMR + 0x4E) == 0x4000,
        "uncleared timer flag",
    )
    require(get(cpu, TMR + 0x4A) == (123 if event[1] is None else 0), "counter reset")


def flat(elf):
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder) / "trial.bin"
        subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", elf, out], check=True)
        return out.read_bytes()


def execute(image, *, limit=100000, raw=False):
    validate(image)
    cpu = machine()
    cpu.mem_map(HOST, 4096, UC_PROT_READ | UC_PROT_WRITE)
    cpu.mem_write(0, image)
    cpu.reg_write(UC_ARM_REG_SP, get(cpu, 0, 4))
    trace = []
    done = False
    cursor = 0

    def next_event(cpu, access, address, size, value, data):
        nonlocal cursor
        require(
            address == HOST and size == 4 and cursor <= len(EVENTS), "bad event read"
        )
        if cursor:
            check_flags(cpu, EVENTS[cursor - 1])
        put(cpu, HOST, (16 | cursor) if cursor < len(EVENTS) else 0, 4)
        if cursor < len(EVENTS):
            inject(cpu, EVENTS[cursor])
        cursor += 1

    def output(cpu, access, address, size, value, data):
        nonlocal done
        require(size == 4, "bad mailbox width")
        if address == HOST + 8:
            cpu.emu_stop()
            require(value == 0, "guest fault")
            done = True
            return
        require(address == HOST + 4 and len(trace) < 128, "bad or excessive log")
        trace.append(value)
        if raw:
            print(f"log[{len(trace) - 1}] 0x{value:08x}", flush=True)
        elif value == 0x524459 and len(trace) == 1:
            print("recovery: ready", flush=True)
        elif len(trace) % 8 == 0:
            enc, timer = trace[-8:-6]
            print(
                f"event {cursor - 1:02} count={enc >> 16:5} period={timer >> 16:5} "
                f"armed={timer >> 8 & 1} valid={timer & 1}",
                flush=True,
            )

    cpu.hook_add(UC_HOOK_MEM_READ, next_event, begin=HOST, end=HOST + 4095)
    cpu.hook_add(UC_HOOK_MEM_WRITE, output, begin=HOST, end=HOST + 4095)
    cpu.emu_start(get(cpu, 4, 4), 0xFFFFFFFF, count=limit)
    if not done:
        raise TimeoutError("trial instruction budget exhausted")
    return trace


def trial(app, recovery, *, limit=100000, corrupt=False, raw=False):
    slot = Trial()
    slot.program(app, hashlib.sha256(app).digest())
    if corrupt:
        slot.flash[0] ^= 1
    try:
        candidate = slot.boot()
        require(candidate is not None, "missing trial")
        print("reset: trial", flush=True)
        return execute(candidate, limit=limit, raw=raw)
    finally:
        require(slot.boot() is None, "trial repeated")
        print("reset: recovery", flush=True)
        require(execute(recovery) == [0x524459], "recovery failed")


def demo(app, recovery):
    try:
        trial(app, recovery, corrupt=True)
    except ValueError as error:
        require(
            str(error) == "trial changed after verification", "unexpected rejection"
        )
        print("PASS: corrupt trial rejected")
    else:
        raise RuntimeError("accepted corrupt trial")
    try:
        trial(app, recovery, limit=1)
    except TimeoutError:
        print("PASS: expired trial recovered")
    else:
        raise RuntimeError("instruction limit ignored")
    fault = bytearray(app)
    pc = struct.unpack_from("<I", app, 4)[0] - 1
    fault[pc : pc + 2] = struct.pack("<H", 0xDE00)  # Thumb UDF
    try:
        trial(bytes(fault), recovery)
    except UcError as error:
        if error.errno != UC_ERR_INSN_INVALID:
            raise
        print("PASS: faulted trial recovered")
    else:
        raise RuntimeError("invalid instruction accepted")
    trace = trial(app, recovery)
    require(trace[1::8] == EXPECTED and len(trace) == 8 * len(EVENTS), "timer trace")
    from link import replay

    replies = b"".join(
        struct.pack("<6I", *trace[i + 2 : i + 8]) for i in range(0, len(trace), 8)
    )
    require(replay(replies) == replies, "board link differs from MCU trace")
    print(f"PASS: {len(EVENTS)} MCU replies through the XDJ-XZ jog model at N+2")
    print("PASS: normal rollback and timer trace", flush=True)
    return trace


def run_to(cpu, start, stop, budget=5000):
    cpu.emu_start(start | 1, stop, count=budget)
    require(cpu.reg_read(UC_ARM_REG_PC) == stop, f"budget exhausted before {stop:#x}")


def initialize(blob, gpio, marker):
    cpu = machine()
    cpu.mem_map(FLASH, len(blob), UC_PROT_READ | UC_PROT_EXEC)
    cpu.mem_write(FLASH, blob)
    if not marker:
        put(cpu, FLASH + 0x20000, 0, 4)
    # Post-ROM initial state. SDRAM is ready, cache operations have no timing.
    cpu.mem_map(0x80000000, 16 << 20, UC_PROT_READ | UC_PROT_WRITE)
    for page in [
        0x401B8000,
        0x400AC000,
        0x400B8000,
        0x400BC000,
        0x400D0000,
        0xE000E000,
    ]:
        cpu.mem_map(page, 4096, UC_PROT_READ | UC_PROT_WRITE)
    put(cpu, 0x401B8000, gpio << 18, 4)
    vector = get(cpu, FLASH + 0x1004, 4)
    # Seed VTOR so a missing relocation cannot pass on zero-filled memory.
    put(cpu, 0xE000ED08, vector, 4)
    cpu.reg_write(UC_ARM_REG_SP, get(cpu, vector, 4))
    loader = gpio or not marker
    target = FLASH + (0x243A if loader else 0x22408)
    run_to(cpu, get(cpu, vector + 4, 4), target)
    require(cpu.reg_read(UC_ARM_REG_SP) == 0x20008000, "entry stack")
    run_to(cpu, target, 0x828, 50000000)
    require(get(cpu, 0x400AC044, 4) == 0xAAAFFFAA, "FlexRAM bank selection")
    return cpu, "loader" if loader else "runtime"


def boot(blob, gpio, marker):
    cpu, kind = initialize(blob, gpio, marker)
    rows = json.loads(Path(__file__).with_name("reference-regions.json").read_text())[
        kind
    ]
    for row in rows:
        buf = cpu.mem_read(int(row["runtime_address"], 16), row["output_bytes"])
        require(
            hashlib.sha256(buf).hexdigest() == row["sha256"], "startup region mismatch"
        )
    print(
        f"PASS: GPIO={gpio} marker={marker} -> {kind} ITCM, {len(rows)} regions",
        flush=True,
    )
    return cpu


def call(cpu, address):
    sp = cpu.reg_read(UC_ARM_REG_SP)
    cpu.reg_write(UC_ARM_REG_LR, 0x2F001)
    run_to(cpu, address, 0x2F000)
    require(cpu.reg_read(UC_ARM_REG_SP) == sp, "unbalanced stack")


def stock_reply(cpu, keys):
    # Start after the pool allocation, stop before queueing. Stamp the CRC
    # separately using the stock sender. No SPI or kernel queue substitutes.
    sp = cpu.reg_read(UC_ARM_REG_SP)
    out, header = 0x80800000, 0x80800100
    cpu.mem_write(header, bytes([1, 0, 0x44, 0]))
    cpu.mem_write(out, bytes(24))
    put(cpu, 0x2004687C, keys & 1, 1)
    put(cpu, 0x2004687D, keys >> 1 & 1, 1)
    put(cpu, 0x2004697E, keys >> 2 & 1, 1)
    put(cpu, 0x401B8000, (keys >> 3 & 1) << 18, 4)
    cpu.reg_write(UC_ARM_REG_SP, sp - 24)
    put(cpu, sp - 24, out, 4)
    cpu.reg_write(UC_ARM_REG_R5, 0x20046828)
    cpu.reg_write(UC_ARM_REG_R6, header)
    run_to(cpu, 0x1C1F0, 0x1C288)
    cpu.reg_write(UC_ARM_REG_SP, sp)
    cpu.reg_write(UC_ARM_REG_R6, out)
    run_to(cpu, 0x1C33E, 0x1C34A)
    return cpu.mem_read(out, 24)


def stock_image():
    path = Path(os.environ.get("JOG_RT_IMAGE", ""))
    require(path.is_file() and path.stat().st_size == 8 << 20, "supply JOG_RT_IMAGE")
    blob = path.read_bytes()
    require(hashlib.sha256(blob).hexdigest() == EXPECTED_IMAGE, "wrong RT image")
    return blob


def compare(trace):
    blob = stock_image()
    boot(blob, 1, True)
    boot(blob, 0, False)
    cpu = boot(blob, 0, True)
    run_to(cpu, 0x828, 0x1D02A, 1000000)
    require(
        get(cpu, 0xE000ED08, 4) == 0 and cpu.mem_read(0, 60) == blob[0x22000:0x2203C],
        "kernel vector relocation",
    )
    # Invoke the timer initializer independently of the board pin/PLL sequence.
    cpu.mem_map(0x400FC000, 4096, UC_PROT_READ | UC_PROT_WRITE)
    put(cpu, 0x2000A900, 0xFF, 4)  # poison the IRQ priority record
    call(cpu, 0x1D704)
    require(
        get(cpu, TMR) == 8
        and get(cpu, TMR + 0x40) == COMPARE
        and get(cpu, TMR + 0x2E) == 0x480
        and get(cpu, TMR + 0x4E) == 0x4000
        and get(cpu, 0x2000A900, 4) == 10,
        "timer setup",
    )
    print("PASS: kernel vectors, isolated QTMR1 setup and IRQ 133 priority")
    for i, event in enumerate(EVENTS):
        inject(cpu, event)
        for routine in [0x1C5B8, 0x1C512]:
            call(cpu, routine)
        check_flags(cpu, event)
        enc = get(cpu, 0x2004692E) << 16 | get(cpu, 0x2004692C, 1)
        timer = get(cpu, 0x2004693C, 4)
        require(
            [enc, timer] == trace[8 * i : 8 * i + 2], f"stock mismatch at event {i}"
        )
        expected = stock_reply(cpu, i)
        require(
            expected == struct.pack("<6I", *trace[8 * i + 2 : 8 * i + 8]),
            f"reply mismatch at event {i}",
        )
    print(
        f"PASS: {len(EVENTS)} stock ENC1 and QTMR1 transitions and complete 24-byte replies"
    )
    verify(cpu, run_to)


if __name__ == "__main__":
    recovery = flat(sys.argv[3])
    if sys.argv[1] == "trial":
        path = Path(os.environ.get("JOG_TRIAL_BIN", ""))
        require(
            path.is_file() and path.stat().st_size <= capacity,
            "set JOG_TRIAL_BIN to an ITCM binary of at most 192 KiB",
        )
        trial(path.read_bytes(), recovery, raw=True)
    else:
        results = demo(flat(sys.argv[2]), recovery)
        if sys.argv[1] == "rt-stock":
            compare(results)
