# SPDX-License-Identifier: GPL-3.0-only
"""xz-emu's verbs as a caller sees them: what a start records in its run directory, and stop."""
import json
import os
import subprocess
import sys

import pytest

from xz_emu import cli, launch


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


def test_stop_ends_the_machine_its_run_directory_names(tmp_path):
    sleeper = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(60)"])
    run = tmp_path / "run"
    run.mkdir()
    (run / "machine.json").write_text(json.dumps({"pid": sleeper.pid}))
    assert cli.main(["stop", "--run", str(run)]) == 0
    assert sleeper.wait(5) is not None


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
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False: ["xs", "--"])
    a = machine.argv()
    nic = a[a.index("-nic") + 1]
    assert nic == f"user,id=n0,restrict=on,tftp={tree.resolve()},bootfile=xdj/boot.img,hostfwd=tcp:127.0.0.1:2200-:22"
    assert a[a.index("-smp") + 1] == "4"
    assert "virtio-net-device,netdev=n0" not in a and "none" not in a[a.index("-nic"):a.index("-nic") + 2]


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
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False: ["xs", "--"])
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
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False: ["xs", "--"])
    a = machine.argv()
    # no stand-in for touch or the display: both are the machine's own
    assert "virtio-rng-device" in a
    assert not any(part.startswith(("virtio-tablet", "virtio-keyboard", "virtio-gpu")) for part in a)
    assert f"socket,id=mcu-jog-r,path={run / 'jog-r'},server=on,wait=off" in a
    assert f"socket,id=sound,path={run / 'sound'},server=on,wait=off" in a


def test_the_sound_paths_rate_is_given_to_the_machine_and_recorded(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    rom, nand = tmp_path / "rom.bin", tmp_path / "nand.img"
    rom.write_bytes(b"r"); nand.write_bytes(b"n")
    run = tmp_path / "run"
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False: ["xs", "--"])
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
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False: ["xs", "--"])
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
