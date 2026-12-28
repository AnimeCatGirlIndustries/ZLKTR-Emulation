# SPDX-License-Identifier: MIT
"""zlktr-emu's verbs as a caller sees them: what a start records in its run directory, and stop."""
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import pytest

from zlktr_emu import cli, launch


def test_a_start_records_the_machine_before_it_runs(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    kernel = tmp_path / "zImage"
    kernel.write_bytes(b"k")
    run = tmp_path / "run"
    cli.record(run, None, {"kernel": kernel, "nand": tmp_path / "nand.img"}, 2222)
    note = json.loads((run / "machine.json").read_text())
    assert note["pid"] == os.getpid() and note["ssh_port"] == 2222
    assert note["inputs"]["kernel"]["sha256"] == cli.sha256(kernel)
    assert "sha256" not in note["inputs"]["nand"]  # the machine writes the chip's cells


def test_stop_ends_the_machine_its_run_directory_names(tmp_path, capsys):
    # The launcher normally reaps the machine while a separate command stops it.
    # Leaving our child as a zombie makes kill(pid, 0) succeed until the kill deadline.
    with ThreadPoolExecutor(max_workers=1) as parent:
        sleeper = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
        try:
            (tmp_path / "machine.json").write_text(json.dumps({"pid": sleeper.pid}))
            status = parent.submit(sleeper.wait)
            assert cli.main(["stop", "--run", str(tmp_path)]) == 0
            assert status.result(timeout=5) == -signal.SIGTERM
            assert "stopped (pid" in capsys.readouterr().out
        finally:
            if sleeper.poll() is None:
                sleeper.kill()


def test_stop_escalates_when_the_machine_does_not_exit(tmp_path, monkeypatch):
    pid = 12345
    (tmp_path / "machine.json").write_text(json.dumps({"pid": pid}))
    signals, waits = [], []
    monkeypatch.setattr(cli.os, "kill", lambda target, sig: signals.append((target, sig)))
    monkeypatch.setattr(cli.time, "sleep", waits.append)
    assert cli.main(["stop", "--run", str(tmp_path)]) == 0
    assert signals == [(pid, signal.SIGTERM)] + [(pid, 0)] * 50 + [(pid, signal.SIGKILL)]
    assert waits == [0.2] * 50


def test_stop_without_a_machine_says_so(tmp_path):
    with pytest.raises(SystemExit) as stopped:
        cli.main(["stop", "--run", str(tmp_path)])
    assert "no machine.json" in str(stopped.value)


def test_boot_with_a_tftp_tree_puts_the_boards_ethernet_on_it(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    rom, nand, tree = tmp_path / "rom.bin", tmp_path / "nand.img", tmp_path / "tftp"
    rom.write_bytes(b"r"); nand.write_bytes(b"n"); tree.mkdir(); (tree / "manifest.json").write_text("{}")
    machine = launch.boot_rom(tmp_path / "run", rom, nand, tftp=tree, bootfile="xdj/boot.img", port=2200)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    a = machine.argv()
    nic = a[a.index("-nic") + 1]
    assert nic == f"user,id=n0,restrict=on,tftp={tree.resolve()},bootfile=xdj/boot.img,hostfwd=tcp:127.0.0.1:2200-:22"
    assert a[a.index("-smp") + 1] == "4"
    assert "virtio-net-device,netdev=n0" not in a and "none" not in a[a.index("-nic"):a.index("-nic") + 2]
    # that network has the host that tells a loader its boot server; a machine without one has not
    assert a[a.index("-M") + 1] == "xdj-xz,boot-host=on"
    plain = launch.boot_rom(tmp_path / "plain", rom, nand).argv()
    assert plain[plain.index("-M") + 1] == "xdj-xz"
    # nor has a network that is told to have none, which still gives the lease and the tree
    machine.boot_host = False
    bare = machine.argv()
    assert bare[bare.index("-M") + 1] == "xdj-xz" and bare[bare.index("-nic") + 1] == nic


def test_the_build_note_names_the_commit_and_every_source_of_the_machine():
    note = cli.build_note()
    assert len(note["commit"]) == 40 and isinstance(note["modified"], bool)
    assert "machine/board.c" in note["sources"] and "build_qemu.sh" in note["sources"]
    assert any(name.startswith("patches/") for name in note["sources"])


def test_an_interactive_serial_is_a_socket_teed_to_the_console_log(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    rom, nand = tmp_path / "rom.bin", tmp_path / "nand.img"
    rom.write_bytes(b"r"); nand.write_bytes(b"n")
    run = tmp_path / "run"
    machine = launch.interactive_serial(launch.boot_rom(run, rom, nand), run / "uart", run / "console.log")
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    a = machine.argv()
    assert a[a.index("-serial") + 1] == "chardev:uart"
    assert f"socket,id=uart,path={run / 'uart'},server=on,wait=off,logfile={run / 'console.log'}" in a


def test_boot_with_the_deck_gives_the_stand_ins_and_the_sockets(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    rom, nand = tmp_path / "rom.bin", tmp_path / "nand.img"
    rom.write_bytes(b"r"); nand.write_bytes(b"n")
    run = tmp_path / "run"
    machine = launch.boot_rom(run, rom, nand, deck=True)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    a = machine.argv()
    # no stand-in for touch or the display: both are the machine's own
    assert "virtio-rng-device" in a
    assert not any(part.startswith("virtio-net") for part in a)
    assert not any(part.startswith(("virtio-tablet", "virtio-keyboard", "virtio-gpu")) for part in a)
    # the far ends by name, these and no other; the board looks each up by its own table's
    names = ["erp", "panel", "mixer", "jog-l", "jog-r"]
    assert [part for part in a if part.startswith("socket,id=mcu-")] == \
        [f"socket,id=mcu-{name},path={run / name},server=on,wait=off" for name in names]
    table = (Path(launch.__file__).parents[2] / "machine" / "board.c").read_text().split("xz_buses[] = {")[1].split("};")[0]
    assert re.findall(r'^    \{ "([^"]+)"', table, re.M) == names
    assert f"socket,id=sound,path={run / 'sound'},server=on,wait=off" in a


def test_the_sound_paths_rate_is_given_to_the_machine_and_recorded(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    rom, nand = tmp_path / "rom.bin", tmp_path / "nand.img"
    rom.write_bytes(b"r"); nand.write_bytes(b"n")
    run = tmp_path / "run"
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    machine = launch.boot_rom(run, rom, nand)
    assert not any("rate-millihertz" in part for part in machine.argv())
    cli.record(run, machine, {"rom": rom, "nand": nand}, None)
    assert json.loads((run / "machine.json").read_text())["sound_rate_millihertz"] == 44100400
    machine.sound_rate = 44104810
    assert "xdj-xz-sound.rate-millihertz=44104810" in machine.argv()
    cli.record(run, machine, {"rom": rom, "nand": nand}, None)
    assert json.loads((run / "machine.json").read_text())["sound_rate_millihertz"] == 44104810


def test_a_packet_capture_is_asked_of_qemu_only_when_wanted(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    rom, nand, tftp = tmp_path / "rom.bin", tmp_path / "nand.img", tmp_path / "tftp"
    rom.write_bytes(b"r"); nand.write_bytes(b"n"); tftp.mkdir()
    run = tmp_path / "run"
    machine = launch.boot_rom(run, rom, nand, tftp=tftp, bootfile="xdj/boot.img", port=2222)
    assert not any("filter-dump" in part for part in machine.argv())
    machine.pcap = run / "net.pcap"
    a = machine.argv()
    assert f"filter-dump,id=pcap,netdev=n0,file={run / 'net.pcap'}" in a
    # the netdev it names is the one the network made
    assert any(part.startswith("user,id=n0,") for part in a)
    # no network, no capture
    bare = launch.boot_rom(run, rom, nand)
    bare.pcap = run / "net.pcap"
    with pytest.raises(ValueError):
        bare.argv()


def test_two_machines_on_one_wire_take_its_two_ends(tmp_path, monkeypatch, request):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    files = {n: tmp_path / n for n in ("zImage", "tree.dtb", "root.cpio", "nand.img")}
    for f in files.values():
        f.write_bytes(b"x")
    # a socket's path is limited: the test's own directory is too deep for one
    short = Path(tempfile.mkdtemp(prefix="xzw", dir="/tmp"))
    request.addfinalizer(lambda: shutil.rmtree(short, ignore_errors=True))
    sock = (short / "wire").resolve()

    def machine(run):
        m = launch.direct(tmp_path / run, 2222, files["zImage"], files["tree.dtb"], files["root.cpio"], files["nand.img"])
        cli.wire(m, sock)
        return m

    # nothing listens yet: the first machine listens, and its guest is 10.0.2.15
    first = machine("a")
    a = first.argv()
    assert first.wire_listens and first.guest_address() == "10.0.2.15"
    assert f"socket,id=wire-socket,path={sock},server=on,wait=off" in a
    assert a[a.index("-M") + 1] == "xdj-xz,wire=wire-socket"
    assert any(part.startswith("user,id=n0,") and part.endswith(",dhcpstart=10.0.2.15") for part in a)

    # something listens: the second machine connects, and its guest is 10.0.2.16
    import socket
    listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    listener.bind(str(sock))
    listener.listen(1)
    try:
        second = machine("b")
    finally:
        listener.close()
    b = second.argv()
    assert not second.wire_listens and second.guest_address() == "10.0.2.16"
    assert f"socket,id=wire-socket,path={sock},server=off,reconnect-ms=1000" in b
    assert any(part.startswith("user,id=n0,") and part.endswith(",dhcpstart=10.0.2.16") for part in b)
    cli.record(tmp_path / "b", second, {}, 2222)
    assert json.loads((tmp_path / "b" / "machine.json").read_text())["wire"] == {
        "socket": str(sock), "end": "connects", "guest_address": "10.0.2.16"}
    # a machine without a wire has none in its command line or its record
    plain = launch.direct(tmp_path / "c", 2222, files["zImage"], files["tree.dtb"], files["root.cpio"], files["nand.img"])
    assert not any("wire-socket" in part or "dhcpstart" in part for part in plain.argv())
    assert plain.argv()[plain.argv().index("-M") + 1] == "xdj-xz"
    cli.record(tmp_path / "c", plain, {}, 2222)
    assert json.loads((tmp_path / "c" / "machine.json").read_text())["wire"] is None


def test_direct_without_a_nand_image_has_a_blank_chip_in_memory(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    files = {n: tmp_path / n for n in ("zImage", "tree.dtb", "root.cpio")}
    for f in files.values():
        f.write_bytes(b"x")
    machine = launch.direct(tmp_path / "run", 2222, files["zImage"], files["tree.dtb"], files["root.cpio"], None)
    # no image given to the chip: the NAND model's own blank chip
    assert not any(part.startswith("xdj-xz-gpmi.image=") for part in machine.argv())
    cli.record(tmp_path / "run", machine, {"kernel": files["zImage"], "nand": None}, 2222)
    assert "nand" not in json.loads((tmp_path / "run" / "machine.json").read_text())["inputs"]
    # the command takes it: --nand is optional on direct, and still required on boot
    p = subprocess.run([sys.executable, "-m", "zlktr_emu.cli", "direct", "--help"], capture_output=True, text=True)
    assert "[--nand NAND]" in " ".join(p.stdout.split())
    p = subprocess.run([sys.executable, "-m", "zlktr_emu.cli", "boot", "--run", str(tmp_path), "--rom", str(qemu)],
                       capture_output=True, text=True)
    assert p.returncode == 2 and "--nand" in p.stderr


def test_direct_puts_its_network_on_the_boards_own_ethernet(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    files = {n: tmp_path / n for n in ("zImage", "tree.dtb", "root.cpio")}
    for f in files.values():
        f.write_bytes(b"x")
    a = launch.direct(tmp_path / "run", 2222, files["zImage"], files["tree.dtb"], files["root.cpio"], None).argv()
    # -nic gives the user network to the machine's own NIC, the SoC's FEC; no card of QEMU's
    assert a[a.index("-nic") + 1] == "user,id=n0,hostfwd=tcp:127.0.0.1:2222-:22"
    assert "restrict=on" not in a[a.index("-nic") + 1]
    assert "-netdev" not in a


def test_direct_without_an_initrd_places_no_ram_root(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    files = {n: tmp_path / n for n in ("zImage", "tree.dtb", "nand.img")}
    for f in files.values():
        f.write_bytes(b"x")
    machine = launch.direct(tmp_path / "run", 2222, files["zImage"], files["tree.dtb"], None, files["nand.img"])
    # the kernel finds its root itself, on the NAND, as on the unit
    assert "-initrd" not in machine.argv()
    cli.record(tmp_path / "run", machine, {"kernel": files["zImage"], "initrd": None, "nand": files["nand.img"]}, 2222)
    assert "initrd" not in json.loads((tmp_path / "run" / "machine.json").read_text())["inputs"]
    p = subprocess.run([sys.executable, "-m", "zlktr_emu.cli", "direct", "--help"], capture_output=True, text=True)
    assert "[--initrd INITRD]" in " ".join(p.stdout.split())


def test_link_hold_is_the_firmwares_unless_a_run_chooses_another(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    files = {n: tmp_path / n for n in ("zImage", "tree.dtb")}
    for f in files.values():
        f.write_bytes(b"x")
    machine = launch.direct(tmp_path / "run", 2222, files["zImage"], files["tree.dtb"], None, None)
    assert not any(part.startswith("xdj-xz-mcu.hold-us=") for part in machine.argv())
    machine.link_hold_us = 2000
    a = machine.argv()
    assert a[a.index("xdj-xz-mcu.hold-us=2000") - 1] == "-global"
    cli.record(tmp_path / "run", machine, {"kernel": files["zImage"]}, 2222)
    assert json.loads((tmp_path / "run" / "machine.json").read_text())["link_hold_us"] == 2000


def test_a_cold_start_unless_warm(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    files = {n: tmp_path / n for n in ("zImage", "tree.dtb")}
    for f in files.values():
        f.write_bytes(b"x")
    machine = launch.direct(tmp_path / "run", 2222, files["zImage"], files["tree.dtb"], None, None)
    assert "xdj-xz-mcu.warm=on" not in machine.argv()
    machine.warm = True
    assert "xdj-xz-mcu.warm=on" in machine.argv()
    cli.record(tmp_path / "run", machine, {"kernel": files["zImage"]}, 2222)
    assert json.loads((tmp_path / "run" / "machine.json").read_text())["warm"] is True


def test_a_counted_run_gives_the_guest_a_clock_of_its_own_instructions(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    files = {n: tmp_path / n for n in ("zImage", "tree.dtb")}
    for f in files.values():
        f.write_bytes(b"x")
    machine = launch.direct(tmp_path / "run", 2222, files["zImage"], files["tree.dtb"], None, None)
    # as it was unless asked: the guest's clock is the host's, and its real-time clock QEMU's default
    assert "-icount" not in machine.argv() and "-rtc" not in machine.argv()
    assert "round-ns" not in machine.argv()[machine.argv().index("-M") + 1]
    cli.record(tmp_path / "run", machine, {"kernel": files["zImage"]}, 2222)
    assert json.loads((tmp_path / "run" / "machine.json").read_text())["clock"] == {"kind": "host"}
    machine.counted = True
    a = machine.argv()
    # one shift for every counted machine, and the guest asleep while it idles: host programs that talk to it keep step
    assert a[a.index("-icount") + 1] == f"shift={launch.COUNTED_SHIFT},sleep=on"
    cli.record(tmp_path / "run", machine, {"kernel": files["zImage"]}, 2222)
    assert json.loads((tmp_path / "run" / "machine.json").read_text())["clock"] == {"kind": "counted", "shift": launch.COUNTED_SHIFT, "round_ns": launch.COUNTED_ROUND_NS}
    # a round of the processors' turns on the count is bounded: one spinning for another is charged no more than its share of it
    assert f"round-ns={launch.COUNTED_ROUND_NS}" in a[a.index("-M") + 1].split(",")
    # the SoC's real-time clock on the same count, not the host's
    assert a[a.index("-rtc") + 1] == "clock=vm"
    for verb in ("direct", "boot"):
        p = subprocess.run([sys.executable, "-m", "zlktr_emu.cli", verb, "--help"], capture_output=True, text=True)
        assert "[--counted]" in " ".join(p.stdout.split())


@pytest.mark.parametrize("verb", ["direct", "boot"])
def test_the_command_line_starts_a_counted_machine_only_when_asked(tmp_path, monkeypatch, verb):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False, timed=False: ["xs", "--"])
    started = []

    def execv(path, argv):
        started.append(argv)
        raise SystemExit(0)
    monkeypatch.setattr(cli.os, "execv", execv)
    files = {n: tmp_path / n for n in ("zImage", "tree.dtb", "rom.bin", "nand.img")}
    for f in files.values():
        f.write_bytes(b"x")
    run = tmp_path / "run"
    words = {"direct": ["direct", "--run", str(run), "--kernel", str(files["zImage"]), "--dtb", str(files["tree.dtb"])],
             "boot": ["boot", "--run", str(run), "--rom", str(files["rom.bin"]), "--nand", str(files["nand.img"])]}[verb]
    for more, clock in (([], {"kind": "host"}), (["--counted"], {"kind": "counted", "shift": launch.COUNTED_SHIFT, "round_ns": launch.COUNTED_ROUND_NS})):
        with pytest.raises(SystemExit):
            cli.main(words + more)
        assert ("-icount" in started[-1]) == bool(more)
        assert json.loads((run / "machine.json").read_text())["clock"] == clock
