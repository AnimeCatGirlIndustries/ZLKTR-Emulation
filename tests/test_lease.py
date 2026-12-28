# SPDX-License-Identifier: MIT
"""The emulator's lease as the launcher asks for it (src/zlktr_emu/lease.py): where the lease's
command is looked for, what is put in front of a machine's command line, what a holder reads
as, and that without the command no machine is started."""
import json
import os
import stat
import subprocess
import sys

import pytest

from zlktr_emu import launch, lease


def services(tmp_path, monkeypatch, status=None):
    """A services checkout whose `xs` prints `status` for `lease status`."""
    xs = tmp_path / "services" / ".venv" / "bin" / "xs"
    xs.parent.mkdir(parents=True)
    xs.write_text(f"#!{sys.executable}\nimport sys\nprint({json.dumps(json.dumps({'emulator': status or {'holders': [], 'waiting': []}}))})\n")
    xs.chmod(xs.stat().st_mode | stat.S_IXUSR)
    monkeypatch.setenv(lease.SERVICES_DIR_VARIABLE, str(tmp_path / "services"))
    return xs


def test_the_command_is_the_named_checkouts_xs(tmp_path, monkeypatch):
    xs = services(tmp_path, monkeypatch)
    assert lease.xs() == xs


def test_without_the_variable_no_machine_is_started_and_the_line_says_what_to_set(monkeypatch):
    monkeypatch.delenv(lease.SERVICES_DIR_VARIABLE, raising=False)
    with pytest.raises(SystemExit) as stopped:
        launch.Launch().argv()
    assert lease.SERVICES_DIR_VARIABLE in str(stopped.value) and "ZLKTR-Services" in str(stopped.value)


def test_without_the_command_no_machine_is_started_and_the_line_says_where_it_looked(tmp_path, monkeypatch):
    monkeypatch.setenv(lease.SERVICES_DIR_VARIABLE, str(tmp_path / "nothing-here"))
    with pytest.raises(SystemExit) as stopped:
        launch.Launch().argv()
    assert str(tmp_path / "nothing-here" / ".venv" / "bin" / "xs") in str(stopped.value)
    assert lease.SERVICES_DIR_VARIABLE in str(stopped.value)


def test_a_machines_command_line_begins_with_the_lease_and_its_run_directory(tmp_path, monkeypatch):
    xs = services(tmp_path, monkeypatch)
    run = tmp_path / "run"
    a = launch.Launch(qmp=run / "qmp").argv()
    split = a.index("--")
    assert a[:4] == [str(xs), "lease", "run", "emulator"]
    assert a[4] == "--for" and a[5] == lease.purpose()
    assert a[6:split] == ["--note", f"run={run}"]          # one place, whichever is free
    assert a[split + 1] == str(launch.QEMU) and a[split + 2] == "-M" and a[split + 3].split(",")[0] == "xdj-xz"
    # a machine with no run directory notes none
    assert "--note" not in launch.Launch().argv()


def test_no_holders_when_the_emulator_is_free(tmp_path, monkeypatch):
    services(tmp_path, monkeypatch)
    assert lease.status() == ([], [])


def test_the_holders_are_what_the_command_reports_and_each_reads_as_one_line(tmp_path, monkeypatch):
    who = {"resource": "emulator", "holder": "zlktr-xz", "purpose": "emu_test --area boot", "pid": 4242,
           "checkout": "/somewhere", "started": 1.0, "starter": "emu_test", "notes": {"run": "/tmp/xz.abcd"},
           "slot": 2}
    other = {"resource": "emulator", "pid": 4243, "slot": 1}
    waiter = {"resource": "emulator", "pid": 4244, "ticket": 7, "sole": True, "purpose": "a new build"}
    services(tmp_path, monkeypatch, {"holders": [other, who], "waiting": [waiter]})
    assert lease.status() == ([other, who], [waiter])
    assert lease.describe(waiter).startswith("the host to itself, pid 4244, for a new build")
    line = lease.describe(who)
    assert line.startswith("slot 2: ") and lease.describe(other).startswith("slot 1: pid 4243")
    assert "zlktr-xz" in line and "pid 4242" in line and "emu_test --area boot" in line and "/somewhere" in line


def test_a_wait_is_passed_to_the_lease_so_a_machine_queues_for_its_turn(tmp_path, monkeypatch):
    services(tmp_path, monkeypatch)
    a = launch.Launch(lease_wait=600).argv()
    split = a.index("--")
    assert a[split - 2:split] == ["--wait", "600"]
    assert "--wait" not in launch.Launch().argv()


def refusing(tmp_path, line):
    """A services checkout whose `xs` writes its arguments to `asked`, says `line` and refuses."""
    xs = tmp_path / "services" / ".venv" / "bin" / "xs"
    xs.parent.mkdir(parents=True)
    xs.write_text(f"#!{sys.executable}\nimport json, sys\nopen({str(tmp_path / 'asked')!r}, 'w').write(json.dumps(sys.argv[1:]))\n"
                  f"print({line!r}, file=sys.stderr)\nsys.exit(75)\n")
    xs.chmod(xs.stat().st_mode | stat.S_IXUSR)
    return tmp_path / "services"


def refused_start(tmp_path, verb, words, line):
    """(what `xs` was asked, the ended start) of `zlktr-emu VERB` with `words`, which the lease refuses with `line`."""
    checkout = refusing(tmp_path, line)
    for name in ("qemu", "kernel", "dtb", "rom", "nand"):
        (tmp_path / name).write_bytes(b"x")
    inputs = {"direct": ["--kernel", str(tmp_path / "kernel"), "--dtb", str(tmp_path / "dtb")],
              "boot": ["--rom", str(tmp_path / "rom"), "--nand", str(tmp_path / "nand")]}[verb]
    start = ("import sys; from pathlib import Path; from zlktr_emu import cli, launch; "
             "launch.QEMU = Path(sys.argv[1]); sys.exit(cli.main(sys.argv[2:]))")
    done = subprocess.run([sys.executable, "-c", start, str(tmp_path / "qemu"), verb, "--run", str(tmp_path / "run")] + words + inputs,
                          capture_output=True, text=True, env=os.environ | {lease.SERVICES_DIR_VARIABLE: str(checkout)})
    return json.loads((tmp_path / "asked").read_text()), done


@pytest.mark.parametrize("verb", ["direct", "boot"])
def test_a_start_the_lease_refuses_ends_with_the_leases_status_and_line(tmp_path, verb):
    line = "emulator is held: slot 1: another"
    asked, done = refused_start(tmp_path, verb, ["--wait", "7"], line)
    assert done.returncode == lease.REFUSED and done.stderr == line + "\n" and done.stdout == ""
    assert asked[:3] == ["lease", "run", "emulator"]
    assert asked[5:asked.index("--")] == ["--wait", "7", "--note", f"run={tmp_path / 'run'}"]
    # what is left is the record of the asking alone: no console, so no machine's time began
    assert [f.name for f in (tmp_path / "run").iterdir()] == ["machine.json"]
    assert "started" in json.loads((tmp_path / "run" / "machine.json").read_text())
