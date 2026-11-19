# SPDX-License-Identifier: GPL-3.0-only
"""The emulator's lease as the launcher asks for it (src/xz_emu/lease.py): where the lease's
command is looked for, what is put in front of a machine's command line, what a holder reads
as, and that without the command no machine is started."""
import json
import stat
import sys

import pytest

from xz_emu import launch, lease


def services(tmp_path, monkeypatch, status=None):
    """A services checkout whose `xs` prints `status` for `lease status`."""
    xs = tmp_path / "services" / ".venv" / "bin" / "xs"
    xs.parent.mkdir(parents=True)
    xs.write_text(f"#!{sys.executable}\nimport sys\nprint({json.dumps(json.dumps({'emulator': status}))})\n")
    xs.chmod(xs.stat().st_mode | stat.S_IXUSR)
    monkeypatch.setenv(lease.SERVICES_VARIABLE, str(tmp_path / "services"))
    return xs


def test_the_command_is_looked_for_where_the_environment_says_or_beside_the_main_checkout(tmp_path, monkeypatch):
    monkeypatch.setenv(lease.SERVICES_VARIABLE, str(tmp_path))
    assert lease.services() == tmp_path
    monkeypatch.delenv(lease.SERVICES_VARIABLE)
    # beside the main checkout, whichever worktree asks: this file is three or more levels
    # below a checkout whose main checkout's parent holds both
    beside = lease.services()
    assert beside.name == "xzii-services" and beside.parent in lease.ROOT.parents


def test_without_the_command_no_machine_is_started_and_the_line_says_where_it_looked(tmp_path, monkeypatch):
    monkeypatch.setenv(lease.SERVICES_VARIABLE, str(tmp_path / "nothing-here"))
    with pytest.raises(SystemExit) as stopped:
        launch.Launch().argv()
    assert str(tmp_path / "nothing-here" / ".venv" / "bin" / "xs") in str(stopped.value)
    assert lease.SERVICES_VARIABLE in str(stopped.value)


def test_a_machines_command_line_begins_with_the_lease_and_its_run_directory(tmp_path, monkeypatch):
    xs = services(tmp_path, monkeypatch)
    run = tmp_path / "run"
    a = launch.Launch(qmp=run / "qmp").argv()
    split = a.index("--")
    assert a[:4] == [str(xs), "lease", "run", "emulator"]
    assert a[4] == "--for" and a[5] == lease.purpose()
    assert a[6:split] == ["--note", f"run={run}"]
    assert a[split + 1] == str(launch.QEMU) and a[split + 2:split + 4] == ["-M", "xdj-xz"]
    # a machine with no run directory notes none
    assert "--note" not in launch.Launch().argv()


def test_the_holder_is_what_the_command_reports_and_none_when_free(tmp_path, monkeypatch):
    services(tmp_path, monkeypatch)
    assert lease.holder() is None
    assert lease.wait(0) is None


def test_a_holder_reads_as_one_line_and_waiting_gives_up_at_its_limit(tmp_path, monkeypatch):
    who = {"resource": "emulator", "holder": "xzii - Example", "purpose": "check.py --only wire", "pid": 4242,
           "checkout": "/somewhere", "started": 1.0, "starter": "python check.py", "notes": {"run": "/tmp/xz.abcd"}}
    services(tmp_path, monkeypatch, who)
    assert lease.holder() == who
    line = lease.describe(who)
    assert "xzii - Example" in line and "pid 4242" in line and "check.py --only wire" in line and "/somewhere" in line
    said = []
    assert lease.wait(0, said.append) == who and said == []


def test_a_wait_is_passed_to_the_lease_so_a_machine_queues_for_its_turn(tmp_path, monkeypatch):
    services(tmp_path, monkeypatch)
    a = launch.Launch(lease_wait=600).argv()
    split = a.index("--")
    assert a[split - 2:split] == ["--wait", "600"]
    assert "--wait" not in launch.Launch().argv()


def test_held_by_compares_the_holders_process(tmp_path, monkeypatch):
    services(tmp_path, monkeypatch, {"pid": 4242})
    assert lease.held_by(4242) and not lease.held_by(4243)
