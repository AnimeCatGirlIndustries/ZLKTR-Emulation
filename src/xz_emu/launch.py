# SPDX-License-Identifier: GPL-3.0-only
"""The one way to start the emulator's XZ machine: every QEMU command line is made here, and
`xz-emu` (cli.py) is its command. What each start attaches is in README.md, "Starting the
machine"."""
import socket
import sys
from dataclasses import dataclass, field
from pathlib import Path

from xz_emu import lease

ROOT = Path(__file__).resolve().parents[2]
QEMU = ROOT / "build" / "qemu" / "qemu-system-arm"
# the stock U-Boot's load address and its entry after the DDR plug-in
UBOOT_LOAD = 0x17800000
UBOOT_ENTRY = 0x17800B40
# where the SoC's boot ROM is mapped, and where a reset starts running
ROM_ADDRESS = 0x00000000
MCUS = ("power", "panel", "mixer", "jog-l", "jog-r")


def free_port():
    """A TCP port nothing on this host is listening on, so concurrent machines never meet."""
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


@dataclass
class Launch:
    """One QEMU invocation, as parts. `argv()` is the command line: the lease's, which takes
    one of the host's two places for an emulated machine and becomes QEMU with the same process id."""
    qemu: Path = QEMU
    smp: int = 1
    kernel: Path | None = None
    dtb: Path | None = None
    initrd: Path | None = None
    loads: list[tuple[Path, int]] = field(default_factory=list)
    entry: int | None = None
    halted: bool = False
    no_reboot: bool = False
    display: str = "none"
    serial: str = "null"
    monitor: str = "none"
    qmp: Path | None = None
    gdb: Path | None = None
    ssh_port: int | None = None
    restrict_net: bool = False
    # the unit's path: the board's own Ethernet (the SoC's FEC) on QEMU's user-mode network, whose
    # DHCP names `bootfile` and whose TFTP serves `tftp`, a tree as `xs export-tftp` writes it
    tftp: Path | None = None
    bootfile: str | None = None
    deck_devices: bool = False
    mcu_dir: Path | None = None
    nand_image: Path | None = None
    nand_fault: str | None = None
    # how long `xs` may queue for the emulator's lease before the machine is refused
    lease_wait: int = 0
    # the host to itself: both of the lease's slots, for a machine whose timing is what is tested
    lease_sole: bool = False
    # a directory for the graphics cores' operation logs, gpu2d.log and gpu3d.log
    gpu_logs: Path | None = None
    void_log: Path | None = None
    chardevs: list[str] = field(default_factory=list)

    def argv(self):
        # started under the emulator's lease: two emulated machines at a time on this host
        # (emulator/lease.py); the run directory is noted for whoever looks at the holder
        where = self.mcu_dir or (self.qmp.parent if self.qmp is not None else None)
        a = lease.run([("run", where)] if where is not None else [], self.lease_wait, self.lease_sole)
        a += [str(self.qemu), "-M", "xdj-xz", "-m", "1G", "-smp", str(self.smp), "-display", self.display,
             "-serial", self.serial, "-monitor", self.monitor]
        for flag, path in (("-kernel", self.kernel), ("-dtb", self.dtb), ("-initrd", self.initrd)):
            if path is not None:
                a += [flag, str(path)]
        for path, address in self.loads:
            a += ["-device", f"loader,file={path},addr={address:#x},force-raw=on"]
        if self.entry is not None:
            a += ["-device", f"loader,addr={self.entry:#x},cpu-num=0"]
        if self.halted:
            a += ["-S"]
        if self.no_reboot:
            a += ["-no-reboot"]
        if self.mcu_dir is not None:
            # the emulated power controller removes the supply by a shutdown request: the
            # machine then stops, as a unit that is off, until it is reset and continued
            a += ["-no-shutdown"]
        if self.deck_devices:
            a += ["-device", "virtio-gpu-device,xres=800,yres=480", "-device", "virtio-tablet-device",
                  "-device", "virtio-keyboard-device", "-device", "virtio-rng-device"]
        if self.tftp is not None:
            forward = f",hostfwd=tcp:127.0.0.1:{self.ssh_port}-:22" if self.ssh_port is not None else ""
            # isolated: the guest reaches nothing beyond the user-mode network; SSH still comes in
            a += ["-nic", f"user,id=n0,restrict=on,tftp={self.tftp},bootfile={self.bootfile}{forward}"]
        elif self.ssh_port is None:
            a += ["-net", "none"]
        else:
            restrict = "restrict=on," if self.restrict_net else ""
            a += ["-netdev", f"user,id=n0,{restrict}hostfwd=tcp:127.0.0.1:{self.ssh_port}-:22",
                  "-device", "virtio-net-device,netdev=n0"]
            if not self.deck_devices:
                a += ["-device", "virtio-rng-device"]
        if self.qmp is not None:
            a += ["-qmp", f"unix:{self.qmp},server=on,wait=off"]
        if self.gdb is not None:
            a += ["-chardev", f"socket,path={self.gdb},server=on,wait=off,id=gdb", "-gdb", "chardev:gdb"]
        if self.mcu_dir is not None:
            for mcu in MCUS:
                a += ["-chardev", f"socket,id=mcu-{mcu},path={self.mcu_dir / mcu},server=on,wait=off"]
        if self.nand_image is not None:
            a += ["-global", f"xdj-xz-gpmi.image={self.nand_image}"]
        if self.nand_fault is not None:
            a += ["-global", f"xdj-xz-gpmi.fault={self.nand_fault}"]
        if self.gpu_logs is not None:
            for core in ("gpu2d", "gpu3d"):
                a += ["-chardev", f"file,id={core},path={self.gpu_logs / (core + '.log')}"]
        if self.void_log is not None:
            a += ["-chardev", f"file,id=void,path={self.void_log}"]
        for c in self.chardevs:
            a += ["-chardev", c]
        return a


def require(*paths):
    missing = [str(p) for p in paths if p is not None and not Path(p).exists()]
    if missing:
        sys.exit(f"missing {', '.join(missing)}")


def direct(run, port, kernel, dtb, initrd, nand, gui=False, gpu_logs=False, fault=None):
    """A kernel, its tree and its root placed by QEMU, on the deck's machine: four CPUs as on a
    deck, the display and input stand-ins, SSH on `port`, QMP, a socket per microcontroller and
    the NAND chip's cells (`nand`), all in `run`. No -append: the kernel starts on the tree's
    own /chosen/bootargs, as on the unit."""
    run = Path(run)
    require(QEMU, kernel, dtb, initrd, nand)
    return Launch(smp=4, kernel=Path(kernel).resolve(), dtb=Path(dtb).resolve(), initrd=Path(initrd).resolve(),
                  deck_devices=True, ssh_port=port, qmp=run / "qmp", mcu_dir=run, nand_image=Path(nand).resolve(),
                  nand_fault=fault, gpu_logs=run if gpu_logs else None,
                  display="cocoa" if gui else "none",
                  serial="mon:stdio" if gui else f"file:{run / 'console.log'}")


def stock_uboot(uboot, console, payloads=(), halted=False, gdb=None, qmp=None, nand_image=None, nand_fault=None):
    """The captured stock U-Boot entered after its DDR plug-in, with optional extra images
    loaded raw, the debugger stub and the NAND chip's cells."""
    require(QEMU, uboot)
    return Launch(loads=[(Path(uboot).resolve(), UBOOT_LOAD)] + [(Path(p).resolve(), a) for p, a in payloads],
                  entry=UBOOT_ENTRY, halted=halted, gdb=gdb, qmp=qmp,
                  nand_image=Path(nand_image).resolve() if nand_image else None, nand_fault=nand_fault,
                  serial=f"file:{Path(console).resolve()}")


def boot_rom(run, rom, nand_image, gdb=None, halted=False, tftp=None, bootfile=None, port=None, deck=False):
    """The machine started as a deck is: from the boot ROM's image (read off a unit, kept
    outside the tree) at the reset vector, with nothing else placed in memory and the NAND
    chip's cells in `nand_image`. Every address the ROM touches that no model answers is
    listed in `run`/void.log (emulator/machine/void.c)."""
    run = Path(run)
    require(QEMU, rom, nand_image)
    # no entry is given: a processor out of reset starts at the reset vector, which is the ROM
    # four CPUs, as on a deck; with `deck`, the display and input stand-ins and the
    # microcontroller sockets, as `direct` gives
    return Launch(smp=4, deck_devices=deck, mcu_dir=run if deck else None,
                  loads=[(Path(rom).resolve(), ROM_ADDRESS)], qmp=run / "qmp", gdb=gdb,
                  halted=halted, nand_image=Path(nand_image).resolve(), void_log=run / "void.log",
                  tftp=Path(tftp).resolve() if tftp else None, bootfile=bootfile, ssh_port=port,
                  serial=f"file:{run / 'console.log'}")


def interactive_serial(machine, socket_path, log):
    """The serial port as a socket the caller connects to, to read and type at the prompts, with
    QEMU writing all of it to `log` as well."""
    machine.chardevs = machine.chardevs + [f"socket,id=uart,path={socket_path},server=on,wait=off,logfile={log}"]
    machine.serial = "chardev:uart"
    return machine
