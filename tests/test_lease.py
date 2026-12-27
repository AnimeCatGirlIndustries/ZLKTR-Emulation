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
    assert a[6:split] == ["--sole", "--note", f"run={run}"]
    assert a[split + 1] == str(launch.QEMU) and a[split + 2:split + 4] == ["-M", "xdj-xz"]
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
    waiter = {"resource": "emulator", "pid": 4244, "ticket": 7, "sole": True, "purpose": "timing"}
    services(tmp_path, monkeypatch, {"holders": [other, who], "waiting": [waiter]})
    assert lease.status() == ([other, who], [waiter])
    assert lease.describe(waiter).startswith("the host to itself, pid 4244, for timing")
    line = lease.describe(who)
    assert line.startswith("slot 2: ") and lease.describe(other).startswith("slot 1: pid 4243")
    assert "zlktr-xz" in line and "pid 4242" in line and "emu_test --area boot" in line and "/somewhere" in line


def test_a_wait_is_passed_to_the_lease_so_a_machine_queues_for_its_turn(tmp_path, monkeypatch):
    services(tmp_path, monkeypatch)
    a = launch.Launch(lease_wait=600).argv()
    split = a.index("--")
    assert a[split - 2:split] == ["--wait", "600"]
    assert "--wait" not in launch.Launch().argv()


def test_sole_asks_the_lease_for_every_place(tmp_path, monkeypatch):
    services(tmp_path, monkeypatch)
    a = launch.Launch(counted=True, lease_sole=True, lease_wait=5).argv()
    assert a[6:a.index("--")] == ["--sole", "--wait", "5"]


def test_a_machine_on_the_host_s_clock_takes_every_place_unasked_and_a_counted_one_a_single_place(tmp_path, monkeypatch):
    # four host threads against one: the lease's places are for machines of one
    services(tmp_path, monkeypatch)
    a = launch.Launch(lease_wait=5).argv()
    assert a[6:a.index("--")] == ["--sole", "--wait", "5"]
    assert launch.Launch(lease_sole=True).argv() == launch.Launch().argv()
    counted = launch.Launch(counted=True).argv()
    assert "--sole" not in counted and "--timed" not in counted


@pytest.mark.parametrize("clock, places", [([], ["--sole"]), (["--counted"], []), (["--timed"], ["--timed"]),
                                           (["--counted", "--sole"], ["--sole"]), (["--counted", "--timed"], ["--timed"])])
@pytest.mark.parametrize("verb", ["direct", "boot"])
def test_a_start_asks_for_the_places_its_clock_needs(tmp_path, verb, clock, places):
    asked, done = refused_start(tmp_path, verb, clock)
    assert done.returncode == lease.REFUSED and asked[5:asked.index("--note")] == places


def test_timed_asks_the_lease_for_a_quiet_host_to_itself(tmp_path, monkeypatch):
    services(tmp_path, monkeypatch)
    a = launch.Launch(lease_timed=True, lease_wait=5).argv()
    assert a[6:a.index("--")] == ["--timed", "--wait", "5"]
    assert "--timed" not in launch.Launch().argv()
    assert "--timed" not in launch.Launch(lease_sole=True).argv()


def test_the_command_takes_timed_or_sole_not_both(tmp_path, monkeypatch):
    from zlktr_emu import cli
    with pytest.raises(SystemExit) as refused:
        cli.main(["boot", "--rom", str(tmp_path / "rom"), "--nand", str(tmp_path / "nand"), "--sole", "--timed"])
    assert refused.value.code == 2


def refusing(tmp_path, line):
    """A services checkout whose `xs` writes its arguments to `asked`, says `line` and refuses."""
    xs = tmp_path / "services" / ".venv" / "bin" / "xs"
    xs.parent.mkdir(parents=True)
    xs.write_text(f"#!{sys.executable}\nimport json, sys\nopen({str(tmp_path / 'asked')!r}, 'w').write(json.dumps(sys.argv[1:]))\n"
                  f"print({line!r}, file=sys.stderr)\nsys.exit(75)\n")
    xs.chmod(xs.stat().st_mode | stat.S_IXUSR)
    return tmp_path / "services"


def refused_start(tmp_path, verb, words, line="emulator is held"):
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
def test_a_timed_start_the_lease_refuses_ends_with_the_leases_status_and_line(tmp_path, verb):
    line = "emulator: not run: the host's load is 9.50, over 8.00 for a timed run"
    asked, done = refused_start(tmp_path, verb, ["--timed", "--wait", "7"], line)
    assert done.returncode == lease.REFUSED and done.stderr == line + "\n" and done.stdout == ""
    assert asked[:3] == ["lease", "run", "emulator"]
    assert asked[5:asked.index("--")] == ["--timed", "--wait", "7", "--note", f"run={tmp_path / 'run'}"]
    # what is left is the record of the asking alone: no console, so no machine's time began
    assert [f.name for f in (tmp_path / "run").iterdir()] == ["machine.json"]
    assert "started" in json.loads((tmp_path / "run" / "machine.json").read_text())
