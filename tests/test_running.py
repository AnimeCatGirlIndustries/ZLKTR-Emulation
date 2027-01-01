# SPDX-License-Identifier: MIT
"""A start becomes the machine at once and is recorded (src/zlktr_emu/running.py): nothing refuses it or has it wait,
the record is the process's own, and `status` keeps only those whose process is still that machine."""
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

import pytest

from zlktr_emu import cli, launch, running


@pytest.fixture
def tmp_path():
    """A short one: the sockets of a run directory have at most 104 bytes of path."""
    with tempfile.TemporaryDirectory(prefix="emu.", dir="/tmp") as directory:
        yield Path(directory).resolve()


def starts(tmp_path, verb, words=(), **environment):
    """The ended start of `zlktr-emu VERB`, with a QEMU that writes its process id and arguments to `became` and ends."""
    qemu = tmp_path / "qemu"
    qemu.write_text(f"#!{sys.executable}\nimport json, os, sys\n"
                    f"open({str(tmp_path / 'became')!r}, 'w').write(json.dumps([os.getpid(), sys.argv[1:]]))\n")
    qemu.chmod(0o755)
    for name in ("kernel", "dtb", "rom", "nand"):
        (tmp_path / name).write_bytes(b"x")
    inputs = {"direct": ["--kernel", str(tmp_path / "kernel"), "--dtb", str(tmp_path / "dtb")],
              "boot": ["--rom", str(tmp_path / "rom"), "--nand", str(tmp_path / "nand")]}[verb]
    code = ("import sys; from pathlib import Path; from zlktr_emu import cli, launch; "
            "launch.QEMU = Path(sys.argv[1]); sys.exit(cli.main(sys.argv[2:]))")
    bare = {k: v for k, v in os.environ.items() if k not in ("ZLKTR_SERVICES_DIR", "XS_STORE", "ZLKTR_HOLDER", running.BUILD_VARIABLE)}
    return subprocess.run([sys.executable, "-c", code, str(qemu), verb, "--run", str(tmp_path / "run"), *words, *inputs],
                          capture_output=True, text=True, env=bare | environment)


def not_room(said):
    """What a start said but for the disks' room, which is this host's."""
    return [line for line in said.splitlines() if "GB free" not in line]


def records(build):
    return [json.loads(f.read_text()) for f in (build / "emulator" / "running").glob("*.json")]


@pytest.mark.parametrize("verb", ["direct", "boot"])
@pytest.mark.parametrize("clock", [[], ["--counted"]])
def test_a_start_becomes_the_machine_at_once_and_is_recorded(tmp_path, verb, clock):
    # two others are recorded as running: neither has this one wait
    build = tmp_path / "build"
    build.mkdir()
    for pid in (os.getpid(), os.getppid()):
        running.note(build, {"pid": pid, "run": "/elsewhere"})
    done = starts(tmp_path, verb, clock, ZLKTR_BUILD_DIR=str(build), ZLKTR_HOLDER="a-session")
    assert done.returncode == 0 and not_room(done.stderr) == []
    pid, argv = json.loads((tmp_path / "became").read_text())
    assert argv[:2] == ["-M", argv[1]] and argv[1].startswith("xdj-xz")
    mine, = [r for r in records(build) if r["run"] == str(tmp_path / "run")]
    assert mine["pid"] == pid == json.loads((tmp_path / "run" / "machine.json").read_text())["pid"]
    assert mine["holder"] == "a-session" and mine["clock"] == ("counted" if clock else "host")
    assert mine["checkout"] == os.getcwd() and mine["process_started"]


@pytest.mark.parametrize("build", [None, "not-there", "a-file"])
def test_a_start_that_cannot_be_recorded_runs_all_the_same_and_says_so(tmp_path, build):
    (tmp_path / "a-file").write_text("")
    done = starts(tmp_path, "direct", **({running.BUILD_VARIABLE: str(tmp_path / build)} if build else {}))
    assert done.returncode == 0 and (tmp_path / "became").is_file()
    line, = not_room(done.stderr)
    assert "not recorded" in line
    assert not (tmp_path / "not-there").exists()


@pytest.mark.parametrize("gone", [["--wait", "5"], ["--sole"], ["--timed"]])
def test_the_options_of_waiting_are_gone(tmp_path, gone):
    done = starts(tmp_path, "direct", gone)
    assert done.returncode == 2 and not (tmp_path / "became").exists()


def test_status_keeps_a_record_only_while_its_process_is_that_machine(tmp_path, monkeypatch, capsys):
    build = tmp_path / "build"
    build.mkdir()
    monkeypatch.setenv(running.BUILD_VARIABLE, str(build))
    monkeypatch.setattr(launch, "QEMU", tmp_path / "none")
    alive = subprocess.Popen([sys.executable, "-c", "input()"], stdin=subprocess.PIPE)
    ended = subprocess.Popen([sys.executable, "-c", ""])
    started = running.process_started(ended.pid)
    ended.wait()
    try:
        running.note(build, {"pid": alive.pid, "run": "/tmp/alive", "holder": "linux", "purpose": "a case", "clock": "counted"})
        # its process is gone; and a process id used again by another process
        for pid, when in ((ended.pid, started or "then"), (alive.pid, "Mon Jan  1 00:00:00 2001")):
            running.note(build, {"pid": pid, "run": "/tmp/gone", "process_started": when})
        # one being written, or by nobody: passed over and left
        (build / "emulator" / "running" / "torn.json").write_text("{")
        assert cli.main(["status"]) == 0
        said = capsys.readouterr().out.splitlines()
    finally:
        alive.communicate(b"\n")
    assert len(said) == 2 and said[1].startswith(f"running: linux, pid {alive.pid}, counted clock, since ") and "/tmp/alive" in said[1]
    left = [f for f in (build / "emulator" / "running").iterdir() if f.name != "torn.json"]
    assert [json.loads(f.read_text())["run"] for f in left] == ["/tmp/alive"]
    assert cli.main(["status"]) == 0 and "running: none" in capsys.readouterr().out


def test_each_disk_with_little_room_is_one_line(tmp_path, monkeypatch):
    monkeypatch.setenv("TMPDIR", str(tmp_path))       # one disk, one line
    monkeypatch.setattr(running.shutil, "disk_usage", lambda d: type("Usage", (), {"free": 5_000_000_000}))
    assert running.low([tmp_path]) == []
    monkeypatch.setattr(running.shutil, "disk_usage", lambda d: type("Usage", (), {"free": 4_900_000_000}))
    line, = running.low([tmp_path])
    assert str(tmp_path) in line and "4.9 GB free" in line


def test_a_start_says_the_low_disks_and_goes_on(tmp_path, monkeypatch, capsys):
    asked = []
    monkeypatch.setattr(running, "low", lambda places: asked.extend(places) or ["a disk is low"])
    running.start(tmp_path / "run", True, [tmp_path / "nand"])
    assert "a disk is low" in capsys.readouterr().err.splitlines() and asked == [tmp_path / "run", tmp_path / "nand"]


def test_a_ps_that_says_nothing_loses_no_running_machine_and_makes_no_record(tmp_path, monkeypatch, capsys):
    running.note(tmp_path, {"pid": os.getpid(), "run": "/tmp/alive"})
    ended = subprocess.Popen([sys.executable, "-c", ""])
    running.note(tmp_path, {"pid": ended.pid, "run": "/tmp/gone", "process_started": "then"})
    ended.wait()
    for silent in (lambda pid: None, lambda pid: (_ for _ in ()).throw(FileNotFoundError("ps"))):
        monkeypatch.setattr(running, "process_started", silent)
        assert [who["run"] for who in running.machines(tmp_path)] == ["/tmp/alive"]
    monkeypatch.setenv(running.BUILD_VARIABLE, str(tmp_path))
    running.start(tmp_path / "run", True)
    assert "not recorded" in capsys.readouterr().err and len(records(tmp_path)) == 1


def test_an_ended_machine_s_record_that_cannot_be_removed_is_not_shown(tmp_path):
    running.note(tmp_path, {"pid": os.getpid(), "run": "/tmp/gone", "process_started": "then"})
    held = tmp_path / "emulator" / "running"
    held.chmod(0o500)
    try:
        assert running.machines(tmp_path) == []
    finally:
        held.chmod(0o700)


def test_status_of_a_build_directory_that_is_not_there_knows_nothing(monkeypatch, capsys, tmp_path):
    monkeypatch.setenv(running.BUILD_VARIABLE, str(tmp_path / "absent"))
    monkeypatch.setattr(launch, "QEMU", tmp_path / "none")
    assert cli.main(["status"]) == 0
    said = capsys.readouterr().out
    assert "not known" in said and "none" not in said.split("running:")[1].split(",")[0]


def test_status_without_a_build_directory_says_so(monkeypatch, capsys, tmp_path):
    monkeypatch.delenv(running.BUILD_VARIABLE, raising=False)
    monkeypatch.setattr(launch, "QEMU", tmp_path / "none")
    assert cli.main(["status"]) == 0
    assert running.BUILD_VARIABLE in capsys.readouterr().out
