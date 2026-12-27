# SPDX-License-Identifier: MIT
"""The one way to start the emulator's XZ machine: every QEMU command line is made here, and
`zlktr-emu` (cli.py) is its command. What each start attaches is in docs/interface.md, "The command"."""
import socket
import sys
from dataclasses import dataclass, field
from pathlib import Path

from zlktr_emu import lease

ROOT = Path(__file__).resolve().parents[2]
QEMU = ROOT / "build" / "qemu" / "qemu-system-arm"
# A counted machine's clock: QEMU's virtual clock moved by the instructions the guest runs,
# 2^shift ns each, and by the host's clock only while the guest idles. The shift is the guest's
# speed, its four processors taking turns on the one count (work on all four at once takes four
# times the guest's time it takes on one), so one value for every counted machine. Measured 2026-12-26 on the kernel's
# 82 cases (the umbrella's development guide, "Emulator time"): at 1 no guest time-out was
# introduced; at 2 and 3 an SPI transfer in PIO timed out at the boot and the links' rate fell.
COUNTED_SHIFT = 1
# The longest round of a counted machine's processors' turns, in ns of the machine's clock (the
# machine's `round-ns`; with four processors a turn is at most a quarter of it). Without it a
# round lasts to the clock's next deadline (100 ms at most) unless the host cuts it short, and
# a processor spinning while it waits for another is charged its share of every round: the
# kernel's two stop_machine passes at the end of boot (the TLB flushed a page at a time on one
# processor, three spinning) took 22.9 to 36.9 s of the machine's clock, different each boot.
# Measured 2026-12-26 on the kernel's test machine, last driver line to `Run /init` and the
# host's time for the boot: 0.49 s and 9 to 10 s at 100 us; 0.11 s and 9 s at 20 us (/init
# within 1.4 ms over two boots); 0.04 s and 15 s at 5 us; 0.14 s and 9 s on the host's clock.
# 20 us is the smallest of those tried that costs the host no more than a boot on its own clock.
COUNTED_ROUND_NS = 20_000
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
    """One QEMU invocation, as parts: the deck's machine, four processors as on a deck. `argv()` is the command line: the lease's, which takes
    the host's place or places for the machine and becomes QEMU with the same process id."""
    qemu: Path = QEMU
    kernel: Path | None = None
    dtb: Path | None = None
    initrd: Path | None = None
    loads: list[tuple[Path, int]] = field(default_factory=list)
    halted: bool = False
    display: str = "none"
    serial: str = "null"
    qmp: Path | None = None
    gdb: Path | None = None
    ssh_port: int | None = None
    # the unit's path: the board's own Ethernet (the SoC's FEC) on QEMU's user-mode network, whose
    # DHCP names `bootfile` and whose TFTP serves `tftp`, a tree as `xs export-tftp` writes it
    tftp: Path | None = None
    bootfile: str | None = None
    # with `tftp`: the network has the host that tells a loader of ours its boot server
    # (machine/boothost.h); without, a network where nothing serves a boot image answers
    boot_host: bool = True
    deck_devices: bool = False
    mcu_dir: Path | None = None
    nand_image: Path | None = None
    nand_fault: str | None = None
    # the sound path's far end's rate, in millihertz: the unit's 44,100,400 when not given
    sound_rate: int | None = None
    link_hold_us: int | None = None
    counted: bool = False
    warm: bool = False
    # two machines on one wire: the socket both name, and whether this one listens on it (the
    # first started) or connects to it. The guest of the one that listens takes 10.0.2.15 from
    # its own router, the other's 10.0.2.16: distinct, on one segment
    wire: Path | None = None
    wire_listens: bool = True
    # every frame on the machine's network, both ways, written to this file as a packet capture
    pcap: Path | None = None
    # how long `xs` may queue for the emulator's lease before the machine is refused
    lease_wait: int = 0
    # the host to itself: every place of the lease, for a counted machine whose timing is what is tested
    # (one on the host's clock takes them all unasked)
    lease_sole: bool = False
    # the host to itself and quiet: for a machine whose run asserts a time (the lease's --timed);
    # with lease_sole too it is the timed run that is asked for, which is sole already
    lease_timed: bool = False
    # a directory for the graphics cores' operation logs, gpu2d.log and gpu3d.log
    gpu_logs: Path | None = None
    void_log: Path | None = None
    chardevs: list[str] = field(default_factory=list)

    def argv(self):
        # started under the emulator's lease (lease.py); the run directory is noted for whoever looks
        # at the holder. A place is for a machine of one host thread, which a counted one is: on the
        # host's clock the guest's four processors take four, so such a machine takes every place
        where = self.mcu_dir or (self.qmp.parent if self.qmp is not None else None)
        a = lease.run([("run", where)] if where is not None else [], self.lease_wait,
                      self.lease_sole or not self.counted, self.lease_timed)
        machine = "xdj-xz" if self.wire is None else "xdj-xz,wire=wire-socket"
        if self.tftp is not None and self.boot_host:
            # the network that serves a boot image has the host that says so: a loader takes
            # its boot server from that host's answer, not from the lease (machine/boothost.h)
            machine += ",boot-host=on"
        if self.counted:
            machine += f",round-ns={COUNTED_ROUND_NS}"
        a += [str(self.qemu), "-M", machine, "-m", "1G", "-smp", "4", "-display", self.display,
             "-serial", self.serial, "-monitor", "none"]
        for flag, path in (("-kernel", self.kernel), ("-dtb", self.dtb), ("-initrd", self.initrd)):
            if path is not None:
                a += [flag, str(path)]
        for path, address in self.loads:
            a += ["-device", f"loader,file={path},addr={address:#x},force-raw=on"]
        if self.halted:
            a += ["-S"]
        if self.mcu_dir is not None:
            # the emulated power controller removes the supply by a shutdown request: the
            # machine then stops, as a unit that is off, until it is reset and continued
            a += ["-no-shutdown"]
        if self.deck_devices:
            # an entropy stand-in; touch is the board's own controller (machine/tsc2007.c)
            # and the display the SoC's own unit's (machine/ipu.c)
            a += ["-device", "virtio-rng-device"]
        dhcp = f",dhcpstart={self.guest_address()}" if self.wire is not None else ""
        if self.tftp is not None:
            forward = f",hostfwd=tcp:127.0.0.1:{self.ssh_port}-:22" if self.ssh_port is not None else ""
            # isolated: the guest reaches nothing beyond the user-mode network; SSH still comes in
            a += ["-nic", f"user,id=n0,restrict=on,tftp={self.tftp},bootfile={self.bootfile}{forward}{dhcp}"]
        elif self.ssh_port is None:
            a += ["-net", "none"]
        else:
            # the board's own Ethernet (the SoC's FEC), as on the unit, on QEMU's user network;
            # the guest reaches the host's loopback at 10.0.2.2
            a += ["-nic", f"user,id=n0,hostfwd=tcp:127.0.0.1:{self.ssh_port}-:22{dhcp}"]
            if not self.deck_devices:
                a += ["-device", "virtio-rng-device"]
        if self.pcap is not None:
            if self.tftp is None and self.ssh_port is None:
                raise ValueError("a packet capture needs the machine's network")
            # QEMU's own dump of what crosses the network's one netdev, in pcap format
            a += ["-object", f"filter-dump,id=pcap,netdev=n0,file={self.pcap}"]
        if self.wire is not None:
            if self.tftp is None and self.ssh_port is None:
                raise ValueError("a wire needs the machine's network")
            end = "server=on,wait=off" if self.wire_listens else "server=off,reconnect-ms=1000"
            # the board puts the wire's filter on n0 (machine/board.c), after the capture's, so
            # that the capture sees what crosses the wire too: -object takes only QEMU's types
            a += ["-chardev", f"socket,id=wire-socket,path={self.wire},{end}"]
        if self.qmp is not None:
            a += ["-qmp", f"unix:{self.qmp},server=on,wait=off"]
        if self.gdb is not None:
            a += ["-chardev", f"socket,path={self.gdb},server=on,wait=off,id=gdb", "-gdb", "chardev:gdb"]
        if self.mcu_dir is not None:
            for mcu in MCUS:
                a += ["-chardev", f"socket,id=mcu-{mcu},path={self.mcu_dir / mcu},server=on,wait=off"]
            # the sound path's far end: what the mixer DSP's two links saw, for a test that asks
            a += ["-chardev", f"socket,id=sound,path={self.mcu_dir / 'sound'},server=on,wait=off"]
        if self.nand_image is not None:
            a += ["-global", f"xdj-xz-gpmi.image={self.nand_image}"]
        if self.nand_fault is not None:
            a += ["-global", f"xdj-xz-gpmi.fault={self.nand_fault}"]
        if self.sound_rate is not None:
            a += ["-global", f"xdj-xz-sound.rate-millihertz={self.sound_rate}"]
        if self.link_hold_us is not None:
            a += ["-global", f"xdj-xz-mcu.hold-us={self.link_hold_us}"]
        if self.warm:
            a += ["-global", "xdj-xz-mcu.warm=on"]
        if self.counted:
            # one host thread for the guest's four processors, and what the guest reads on its clock
            # does not move with the host's load. Asleep while idle: a host program that talks to
            # the guest (a far end, SSH, the boot server) is on the host's clock, and the guest's
            # must not run ahead of it. The SoC's real-time clock on the same count (QEMU's own
            # default for it is the host's clock whatever the guest's is)
            a += ["-icount", f"shift={COUNTED_SHIFT},sleep=on", "-rtc", "clock=vm"]
        if self.gpu_logs is not None:
            for core in ("gpu2d", "gpu3d"):
                a += ["-chardev", f"file,id={core},path={self.gpu_logs / (core + '.log')}"]
        if self.void_log is not None:
            a += ["-chardev", f"file,id=void,path={self.void_log}"]
        for c in self.chardevs:
            a += ["-chardev", c]
        return a


    def guest_address(self):
        """The address the guest takes from its own router by DHCP."""
        return "10.0.2.15" if self.wire is None or self.wire_listens else "10.0.2.16"


def wire_listened(path):
    """Whether another machine listens on the wire's socket now: then this one connects."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        s.connect(str(path))
        return True
    except OSError:
        return False
    finally:
        s.close()


def require(*paths):
    missing = [str(p) for p in paths if p is not None and not Path(p).exists()]
    if missing:
        sys.exit(f"missing {', '.join(missing)}")


def direct(run, port, kernel, dtb, initrd, nand, gui=False, gpu_logs=False, fault=None):
    """A kernel, its tree and, when given, a RAM root placed by QEMU, on the deck's machine: four CPUs as on a
    deck, an entropy stand-in, SSH on `port`, QMP, a socket per microcontroller and
    the NAND chip's cells (`nand`, or with none a blank chip in memory that the machine forgets), all in `run`. No -append: the kernel starts on the tree's
    own /chosen/bootargs, as on the unit."""
    run = Path(run)
    require(QEMU, kernel, dtb, initrd, nand)
    return Launch(kernel=Path(kernel).resolve(), dtb=Path(dtb).resolve(), initrd=Path(initrd).resolve() if initrd else None,
                  deck_devices=True, ssh_port=port, qmp=run / "qmp", mcu_dir=run, nand_image=Path(nand).resolve() if nand else None,
                  nand_fault=fault, gpu_logs=run if gpu_logs else None,
                  display="cocoa" if gui else "none",
                  serial="mon:stdio" if gui else f"file:{run / 'console.log'}")


def boot_rom(run, rom, nand_image, gdb=None, halted=False, tftp=None, bootfile=None, port=None, deck=False):
    """The machine started as a deck is: from the boot ROM's image (read off a unit, kept
    outside the tree) at the reset vector, with nothing else placed in memory and the NAND
    chip's cells in `nand_image`. Every address the ROM touches that no model answers is
    listed in `run`/void.log (machine/void.c)."""
    run = Path(run)
    require(QEMU, rom, nand_image)
    # no entry is given: a processor out of reset starts at the reset vector, which is the ROM
    # four CPUs, as on a deck; with `deck`, the entropy stand-in and the
    # microcontroller sockets, as `direct` gives
    return Launch(deck_devices=deck, mcu_dir=run if deck else None,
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
