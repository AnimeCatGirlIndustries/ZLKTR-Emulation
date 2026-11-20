# SPDX-License-Identifier: GPL-3.0-only
"""xz-emu: the XDJ-XZ's emulated machine, as one command.

    xz-emu build                              QEMU with the machine, into build/qemu/
    xz-emu status                             the build, who holds the emulator's two places and who waits
    xz-emu direct --run DIR --kernel K --dtb D --initrd I --nand N [--ssh-port P] [...]
                                              a kernel, tree and root placed by QEMU
    xz-emu boot --run DIR --rom R --nand N [...]
                                              the machine from its boot ROM, as a deck starts
    xz-emu uboot --console FILE --uboot U [--load FILE@ADDR]... [...]
                                              the captured stock U-Boot after its DDR plug-in
    xz-emu place --load FILE@ADDR... --entry ADDR [...]
                                              images placed raw, started at an address
    xz-emu stop --run DIR                     the machine of a run directory

A start takes one of the host's two places for a machine through xzii-services' lease, or with
--sole both (refused with the holders' line, or waiting --wait SECONDS), and becomes QEMU with the same process id, so the machine holds
the lease exactly as long as it lives. It writes `machine.json` in its run directory first: the
QEMU build, the process id, the SSH port and the inputs with their SHA-256. The run directory
is the caller's: what goes in it is in README.md, "The run directory".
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

from xz_emu import launch, lease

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
            # the NAND image is the chip's cells, which the machine writes: named, not hashed
            "inputs": {name: {"path": str(Path(p).resolve())} | ({} if name == "nand" else {"sha256": sha256(p)})
                       for name, p in inputs.items() if p is not None},
            "started": time.time()}
    (run / "machine.json").write_text(json.dumps(note, indent=2, sort_keys=True) + "\n")


def start(run, machine, inputs, port, a, uart=None):
    machine.lease_wait = a.wait
    machine.lease_sole = a.sole
    if run is not None:
        record(Path(run), machine, inputs, port, uart)
    argv = machine.argv()
    os.execv(argv[0], argv)


def leased(parser):
    """What every start takes for the emulator's lease."""
    parser.add_argument("--wait", type=int, default=0, metavar="SECONDS", help="wait this long for the emulator's lease")
    parser.add_argument("--sole", action="store_true", help="the host to itself: both of the lease's places, or none")


def address(text):
    path, _, at = text.rpartition("@")
    if not path or not at:
        raise argparse.ArgumentTypeError(f"{text}: FILE@ADDRESS")
    return path, int(at, 0)


def main(argv=None):
    p = argparse.ArgumentParser(prog="xz-emu", description=__doc__.split("\n")[0],
                                formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    sub = p.add_subparsers(dest="verb", required=True)
    sub.add_parser("build", help="QEMU with the machine, into build/qemu/")
    sub.add_parser("status", help="the build, and who holds the emulator")
    for name in ("direct", "boot"):
        s = sub.add_parser(name)
        s.add_argument("--run", type=Path, required=True, help="the run directory (its path under 80 bytes: socket paths are limited)")
        s.add_argument("--nand", type=Path, required=True, help="the NAND chip's cells, raw with their spare bytes; written as the machine runs")
        leased(s)
        s.add_argument("--fault", help="NAND faults armed at start")
        if name == "direct":
            s.add_argument("--kernel", type=Path, required=True)
            s.add_argument("--dtb", type=Path, required=True)
            s.add_argument("--initrd", type=Path, required=True)
            s.add_argument("--ssh-port", type=int, help="the host port for the guest's SSH (default: a free one)")
            s.add_argument("--gpu-logs", action="store_true", help="the graphics cores' operations to gpu2d.log and gpu3d.log")
            s.add_argument("--gui", action="store_true")
        else:
            s.add_argument("--rom", type=Path, required=True, help="the SoC's boot ROM, read off a unit")
            s.add_argument("--tftp", type=Path, help="a tree to serve by TFTP on the board's Ethernet, as `xs export-tftp DIR` writes it (its manifest.json is recorded)")
            s.add_argument("--bootfile", default="xdj/boot.img", help="the file the network's DHCP names (default: xdj/boot.img, as the router names it)")
            s.add_argument("--ssh-port", type=int, help="with --tftp: the host port forwarded to the guest's SSH (default: a free one)")
            s.add_argument("--halted", action="store_true")
            s.add_argument("--gdb", type=Path, help="a socket for the debugger stub")
            s.add_argument("--uart", action="store_true", help="the serial port as the socket DIR/uart, to type at the prompts; console.log still has all of it")
            s.add_argument("--deck", action="store_true", help="the display and input stand-ins and the microcontroller sockets in DIR, as direct gives")
    u = sub.add_parser("uboot")
    u.add_argument("--uboot", type=Path, required=True, help="the captured stock U-Boot")
    u.add_argument("--console", type=Path, required=True)
    u.add_argument("--load", type=address, action="append", default=[], metavar="FILE@ADDRESS")
    u.add_argument("--nand", type=Path)
    u.add_argument("--fault")
    u.add_argument("--qmp", type=Path)
    u.add_argument("--gdb", type=Path)
    u.add_argument("--halted", action="store_true")
    u.add_argument("--uart", type=Path, metavar="SOCKET", help="the serial port as this socket, to type at the prompts; --console still has all of it")
    leased(u)
    pl = sub.add_parser("place")
    pl.add_argument("--load", type=address, action="append", required=True, metavar="FILE@ADDRESS", help="an image placed raw at an address")
    pl.add_argument("--entry", type=lambda t: int(t, 0), required=True, help="where the processor starts")
    pl.add_argument("--uart", type=Path, metavar="SOCKET", help="the serial port as this socket")
    pl.add_argument("--console", type=Path, help="the serial console's log (with --uart, teed beside the socket)")
    pl.add_argument("--gdb", type=Path)
    pl.add_argument("--qmp", type=Path)
    pl.add_argument("--nand", type=Path)
    pl.add_argument("--halted", action="store_true", help="stopped before the first instruction (the monitor's `cont` starts it)")
    pl.add_argument("--no-reboot", action="store_true", help="a reset ends QEMU instead of restarting the machine")
    pl.add_argument("--monitor-stdio", action="store_true", help="the monitor on standard input and output")
    leased(pl)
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
            print("build: none (xz-emu build)")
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
        start(a.run, machine, {"kernel": a.kernel, "dtb": a.dtb, "initrd": a.initrd, "nand": a.nand}, port, a)
    if a.verb == "boot":
        port = (a.ssh_port or launch.free_port()) if a.tftp else None
        if a.tftp and not (a.tftp / "manifest.json").is_file():
            sys.exit(f"{a.tftp}: no manifest.json: a TFTP tree is one `xs export-tftp` wrote")
        machine = launch.boot_rom(a.run, a.rom, a.nand, gdb=a.gdb, halted=a.halted, tftp=a.tftp, bootfile=a.bootfile, port=port, deck=a.deck)
        machine.nand_fault = a.fault
        uart = a.run / "uart" if a.uart else None
        if uart:
            launch.interactive_serial(machine, uart, a.run / "console.log")
        inputs = {"rom": a.rom, "nand": a.nand} | ({"tftp_manifest": a.tftp / "manifest.json"} if a.tftp else {})
        start(a.run, machine, inputs, port, a, uart)
    if a.verb == "uboot":
        machine = launch.stock_uboot(a.uboot, a.console, payloads=a.load, halted=a.halted, gdb=a.gdb, qmp=a.qmp,
                                     nand_image=a.nand, nand_fault=a.fault)
        if a.uart:
            launch.interactive_serial(machine, a.uart, a.console.resolve())
        start(None, machine, {}, None, a)
    if a.verb == "place":
        machine = launch.Launch(loads=[(Path(f).resolve(), at) for f, at in a.load], entry=a.entry, halted=a.halted,
                                no_reboot=a.no_reboot, gdb=a.gdb, qmp=a.qmp,
                                nand_image=a.nand.resolve() if a.nand else None,
                                monitor="stdio" if a.monitor_stdio else "none",
                                serial=f"file:{a.console.resolve()}" if a.console else "null")
        launch.require(launch.QEMU, *[f for f, _ in a.load])
        if a.uart:
            machine.chardevs = [f"socket,id=uart,path={a.uart},server=on,wait=off" + (f",logfile={a.console.resolve()}" if a.console else "")]
            machine.serial = "chardev:uart"
        start(None, machine, {}, None, a)
    return 2


if __name__ == "__main__":
    sys.exit(main())
