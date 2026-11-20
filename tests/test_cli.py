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
    assert "virtio-gpu-device,xres=800,yres=480" in a
    assert f"socket,id=mcu-jog-r,path={run / 'jog-r'},server=on,wait=off" in a
    assert f"socket,id=sound,path={run / 'sound'},server=on,wait=off" in a


def test_boot_with_the_deck_and_no_virtio_display_keeps_the_rest(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    rom, nand = tmp_path / "rom.bin", tmp_path / "nand.img"
    rom.write_bytes(b"r"); nand.write_bytes(b"n")
    run = tmp_path / "run"
    machine = launch.boot_rom(run, rom, nand, deck=True, virtio_display=False)
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False: ["xs", "--"])
    a = machine.argv()
    assert not any(part.startswith("virtio-gpu-device") for part in a)
    assert "virtio-tablet-device" in a and "virtio-keyboard-device" in a
    assert f"socket,id=mcu-jog-r,path={run / 'jog-r'},server=on,wait=off" in a
    cli.record(run, machine, {"rom": rom, "nand": nand}, None)
    assert json.loads((run / "machine.json").read_text())["virtio_display"] is False
    cli.record(run, launch.boot_rom(run, rom, nand, deck=True), {"rom": rom, "nand": nand}, None)
    assert json.loads((run / "machine.json").read_text())["virtio_display"] is True
    # the option alone, without the deck's devices, is refused
    with pytest.raises(SystemExit):
        cli.main(["boot", "--run", str(run), "--rom", str(rom), "--nand", str(nand), "--no-virtio-display"])


def test_direct_without_the_virtio_display_keeps_the_rest(tmp_path, monkeypatch):
    qemu = tmp_path / "qemu-system-arm"
    qemu.write_bytes(b"qemu")
    monkeypatch.setattr(launch, "QEMU", qemu)
    files = [tmp_path / n for n in ("zImage", "tree.dtb", "root.cpio.gz", "nand.img")]
    for f in files:
        f.write_bytes(b"x")
    run = tmp_path / "run"
    monkeypatch.setattr(launch.lease, "run", lambda notes=(), wait=0, sole=False: ["xs", "--"])
    with_it = launch.direct(run, 2222, *files).argv()
    without = launch.direct(run, 2222, *files, virtio_display=False).argv()
    assert "virtio-gpu-device,xres=800,yres=480" in with_it
    assert not any(part.startswith("virtio-gpu-device") for part in without)
    assert "virtio-tablet-device" in without and "virtio-net-device,netdev=n0" in without
    assert f"socket,id=mcu-mixer,path={run / 'mixer'},server=on,wait=off" in without
