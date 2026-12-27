# SPDX-License-Identifier: MIT
"""zlktr-emu: the XDJ-XZ's emulated machine, as one command.

    zlktr-emu build                              QEMU with the machine, into build/qemu/
    zlktr-emu status                             the build, who holds the emulator's places and who waits
    zlktr-emu direct --run DIR --kernel K --dtb D [--initrd I] [--nand N] [--ssh-port P] [...]
                                              a kernel, tree and root placed by QEMU
    zlktr-emu boot --run DIR --rom R --nand N [...]
                                              the machine from its boot ROM, as a deck starts
    zlktr-emu stop --run DIR                     the machine of a run directory

A start asks ZLKTR-Services' lease for the host's places for machines: one with --counted, every
one without it or with --sole, and with --timed every one on a host the lease finds quiet. It is
refused with the holders' line, or waits --wait SECONDS, and becomes QEMU with the same process id,
so the machine holds the lease exactly as long as it lives. It writes `machine.json` in its run directory first: the
QEMU build, the process id, the SSH port and the inputs with their SHA-256. The run directory
is the caller's: what goes in it is in docs/interface.md, "The run directory".
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

from zlktr_emu import launch, lease

ROOT = launch.ROOT


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


SOURCES = ("machine/*.c", "machine/*.h", "patches/*.patch", "build_qemu.sh")
BUILD_NOTE = launch.QEMU.parent / "build.json"


def build_note():
    """What the QEMU build is made from, written beside it by `build`: this checkout's commit, whether
    its tracked files were modified, and the SHA-256 of every source of the machine."""
    commit = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    modified = bool(subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=no"],
                                   capture_output=True, text=True).stdout.strip())
    sources = {str(f.relative_to(ROOT)): sha256(f) for pattern in SOURCES for f in sorted(ROOT.glob(pattern))}
    return {"commit": commit, "modified": modified, "sources": sources}


def record(run, machine, inputs, port, uart=None):
    """machine.json in the run directory: what is about to run, before it does."""
    run.mkdir(parents=True, exist_ok=True)
    note = {"pid": os.getpid(), "qemu": str(launch.QEMU), "qemu_sha256": sha256(launch.QEMU),
            "qemu_build": json.loads(BUILD_NOTE.read_text()) if BUILD_NOTE.is_file() else None,
            "ssh_port": port, "uart": str(uart) if uart else None,
            "sound_rate_millihertz": getattr(machine, "sound_rate", None) or 44100400,
            "link_hold_us": getattr(machine, "link_hold_us", None),
            "warm": getattr(machine, "warm", False),
            "clock": {"kind": "counted", "shift": launch.COUNTED_SHIFT, "round_ns": launch.COUNTED_ROUND_NS} if getattr(machine, "counted", False) else {"kind": "host"},
            "boot_host": getattr(machine, "tftp", None) is not None and machine.boot_host,
            "wire": {"socket": str(machine.wire), "end": "listens" if machine.wire_listens else "connects",
                     "guest_address": machine.guest_address()} if getattr(machine, "wire", None) else None,
            # the NAND image is the chip's cells, which the machine writes: named, not hashed
            "inputs": {name: {"path": str(Path(p).resolve())} | ({} if name == "nand" else {"sha256": sha256(p)})
                       for name, p in inputs.items() if p is not None},
            "started": time.time()}
    (run / "machine.json").write_text(json.dumps(note, indent=2, sort_keys=True) + "\n")


def start(run, machine, inputs, port, a, uart=None):
    machine.lease_wait = a.wait
    machine.lease_sole = a.sole
    machine.lease_timed = a.timed
    if run is not None:
        record(Path(run), machine, inputs, port, uart)
    argv = machine.argv()
    os.execv(argv[0], argv)


def wire(machine, path):
    """The wire's socket and this machine's end of it: it connects if another listens."""
    if path is None:
        return
    path = Path(path).resolve()
    if len(str(path)) > 100:
        sys.exit(f"--wire {path}: a socket's path must be under 100 bytes")
    machine.wire = path
    machine.wire_listens = not launch.wire_listened(path)


def leased(parser):
    """What every start takes for the emulator's lease."""
    parser.add_argument("--wait", type=int, default=0, metavar="SECONDS", help="wait this long for the emulator's lease")
    alone = parser.add_mutually_exclusive_group()
    alone.add_argument("--sole", action="store_true", help="the host to itself: every place of the lease, or none; a machine without --counted takes them unasked")
    alone.add_argument("--timed", action="store_true", help="for a run that asserts a time: every place, and started only once "
                       "the host is quiet (its load under the lease's limit, any wide build stopped for it); exit 75 if it is not in time")


def main(argv=None):
    p = argparse.ArgumentParser(prog="zlktr-emu", description=__doc__.split("\n")[0],
                                formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    sub = p.add_subparsers(dest="verb", required=True)
    sub.add_parser("build", help="QEMU with the machine, into build/qemu/")
    sub.add_parser("status", help="the build, and who holds the emulator")
    for name in ("direct", "boot"):
        s = sub.add_parser(name)
        s.add_argument("--run", type=Path, required=True, help="the run directory (its path under 80 bytes: socket paths are limited)")
        leased(s)
        s.add_argument("--fault", help="NAND faults armed at start")
        s.add_argument("--wire", type=Path, metavar="SOCKET", help="the machine's Ethernet on one wire with another machine's that names the same socket (boot: with --tftp); the first started listens, its guest takes 10.0.2.15, the other's 10.0.2.16; both are started with --counted, or the second is refused, or waits, until the first has gone")
        s.add_argument("--pcap", action="store_true", help="every frame on the machine's network, both ways, to DIR/net.pcap (boot: with --tftp)")
        s.add_argument("--counted", action="store_true", help="the guest's clock, and its real-time clock, counted from the instructions it runs, its four processors on one host thread: "
                       "what it reads on its clock does not move with the host's load (default: the host's clock, a host thread a processor)")
        s.add_argument("--warm", action="store_true", help="the microcontrollers as after a warm restart, their start-up times long over (default: a cold start, as at the switch: the power controller's 10 s, the mixer's 7 s and the jogs' 6 s from the machine's start)")
        s.add_argument("--link-hold-us", type=int, metavar="MICROSECONDS", help="the least time the mixer and the jogs hold their ready lines after each frame (default: the firmware's, its work, 50 us, and 2 ms after a refused frame): longer cuts how often the driver clocks them and the host CPU it costs, a departure from the unit")
        s.add_argument("--sound-rate", type=int, metavar="MILLIHERTZ", help="the frame clock of the sound path's far end, the mixer DSP's (default: the unit's, 44100400): for a machine whose audio clock is to drift against its own time or another machine's")
        if name == "direct":
            s.add_argument("--nand", type=Path, help="the NAND chip's cells, raw with their spare bytes; written as the machine runs (default: a blank chip in memory, forgotten at exit)")
            s.add_argument("--kernel", type=Path, required=True)
            s.add_argument("--dtb", type=Path, required=True)
            s.add_argument("--initrd", type=Path, help="a RAM root placed by QEMU (default: none; the kernel mounts its root as its tree's bootargs say, from the NAND as on the unit)")
            s.add_argument("--ssh-port", type=int, help="the host port for the guest's SSH (default: a free one)")
            s.add_argument("--gpu-logs", action="store_true", help="the graphics cores' operations to gpu2d.log and gpu3d.log")
            s.add_argument("--gui", action="store_true")
        else:
            s.add_argument("--nand", type=Path, required=True, help="the NAND chip's cells, raw with their spare bytes, the loader in them; written as the machine runs")
            s.add_argument("--rom", type=Path, required=True, help="the SoC's boot ROM, read off a unit")
            s.add_argument("--tftp", type=Path, help="a tree to serve by TFTP on the board's Ethernet, as `xs export-tftp DIR` writes it (its manifest.json is recorded)")
            s.add_argument("--bootfile", default="xdj/boot.img", help="the file the network's DHCP names (default: xdj/boot.img, as the router names it)")
            s.add_argument("--no-boot-host", action="store_true", help="with --tftp: a network where nothing tells a loader its boot server: the lease is given and the tree served, and a loader of ours finds no server")
            s.add_argument("--ssh-port", type=int, help="with --tftp: the host port forwarded to the guest's SSH (default: a free one)")
            s.add_argument("--halted", action="store_true")
            s.add_argument("--gdb", type=Path, help="a socket for the debugger stub")
            s.add_argument("--uart", action="store_true", help="the serial port as the socket DIR/uart, to type at the prompts; console.log still has all of it")
            s.add_argument("--deck", action="store_true", help="the entropy stand-in and the microcontroller sockets in DIR, as direct gives")
    st = sub.add_parser("stop")
    st.add_argument("--run", type=Path, required=True)
    a = p.parse_args(argv)

    if a.verb == "build":
        note = build_note()  # the sources as the build reads them
        done = subprocess.run(["sh", str(ROOT / "build_qemu.sh")]).returncode
        if done == 0:
            BUILD_NOTE.write_text(json.dumps(note | {"qemu_sha256": sha256(launch.QEMU)}, indent=2, sort_keys=True) + "\n")
        return done
    if a.verb == "status":
        if launch.QEMU.exists():
            print(f"build: {launch.QEMU} {sha256(launch.QEMU)[:12]}")
        else:
            print("build: none (zlktr-emu build)")
        held, waiting = lease.status()
        for who in held:
            print("emulator: " + lease.describe(who))
        if not held:
            print("emulator: free")
        for who in waiting:
            print("waiting: " + lease.describe(who))
        return 0
    if a.verb == "stop":
        note = a.run / "machine.json"
        if not note.is_file():
            sys.exit(f"{a.run}: no machine.json: nothing started there")
        pid = json.loads(note.read_text())["pid"]
        try:
            os.kill(pid, signal.SIGTERM)
        except ProcessLookupError:
            print(f"{a.run}: its machine (pid {pid}) has already gone")
            return 0
        for _ in range(50):
            try:
                os.kill(pid, 0)
            except ProcessLookupError:
                print(f"{a.run}: stopped (pid {pid})")
                return 0
            time.sleep(0.2)
        os.kill(pid, signal.SIGKILL)
        print(f"{a.run}: killed (pid {pid})")
        return 0
    if a.verb == "direct":
        port = a.ssh_port or launch.free_port()
        machine = launch.direct(a.run, port, a.kernel, a.dtb, a.initrd, a.nand, gui=a.gui, gpu_logs=a.gpu_logs, fault=a.fault)
        machine.sound_rate = a.sound_rate
        machine.link_hold_us = a.link_hold_us
        machine.warm = a.warm
        machine.counted = a.counted
        machine.pcap = a.run / "net.pcap" if a.pcap else None
        wire(machine, a.wire)
        start(a.run, machine, {"kernel": a.kernel, "dtb": a.dtb, "initrd": a.initrd, "nand": a.nand}, port, a)
    if a.verb == "boot":
        port = (a.ssh_port or launch.free_port()) if a.tftp else None
        if (a.pcap or a.wire or a.no_boot_host) and not a.tftp:
            sys.exit("--pcap, --wire, --no-boot-host: a machine started by boot has a network only with --tftp")
        if a.tftp and not (a.tftp / "manifest.json").is_file():
            sys.exit(f"{a.tftp}: no manifest.json: a TFTP tree is one `xs export-tftp` wrote")
        machine = launch.boot_rom(a.run, a.rom, a.nand, gdb=a.gdb, halted=a.halted, tftp=a.tftp, bootfile=a.bootfile, port=port, deck=a.deck)
        machine.nand_fault = a.fault
        machine.sound_rate = a.sound_rate
        machine.link_hold_us = a.link_hold_us
        machine.warm = a.warm
        machine.counted = a.counted
        machine.pcap = a.run / "net.pcap" if a.pcap else None
        machine.boot_host = not a.no_boot_host
        wire(machine, a.wire)
        uart = a.run / "uart" if a.uart else None
        if uart:
            launch.interactive_serial(machine, uart, a.run / "console.log")
        inputs = {"rom": a.rom, "nand": a.nand} | ({"tftp_manifest": a.tftp / "manifest.json"} if a.tftp else {})
        start(a.run, machine, inputs, port, a, uart)
    return 2


if __name__ == "__main__":
    sys.exit(main())
