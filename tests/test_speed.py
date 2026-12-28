# SPDX-License-Identifier: MIT
"""The speed probe (tests/speed/probe.py), against a stand-in for the machine: its command, console and monitor."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys

import pytest

PROBE = Path(__file__).parent / "speed" / "probe.py"

# `direct` makes the run directory's files as QEMU does and says the probe's lines; each look at the machine's clock
# is 1,000,000,000 ns after the last. `stop` ends it. FAKE says what goes wrong.
MACHINE = r'''#!{python}
import json, os, signal, socket, sys, threading, time
from pathlib import Path
arguments, wrong = sys.argv[1:], os.environ.get("FAKE", "")
run = Path(arguments[arguments.index("--run") + 1])
with open(os.environ["CALLS"], "a") as calls:
    calls.write(json.dumps(arguments) + "\n")
if arguments[0] == "stop":
    os.kill(int((run / "pid").read_text()), signal.SIGTERM)
    sys.exit(0)
if wrong == "refused":
    sys.exit("emulator is held: somebody")
(run / "pid").write_text(str(os.getpid()))
console = open(run / "console.log", "w", buffering=1)
server = socket.socket(socket.AF_UNIX)
server.bind(str(run / "qmp"))
server.listen()
looked = threading.Semaphore(0)
def monitor():
    now = 0
    peer, _ = server.accept()
    peer.sendall(b'{{"QMP": {{}}}}\r\n')
    for line in peer.makefile():
        asked = json.loads(line)
        if asked["execute"] == "qom-get":
            assert asked["arguments"] == {{"path": "/machine", "property": "clock-ns"}}
            now += 1_000_000_000
            # an event may come before any answer
            peer.sendall(b'{{"event": "RTC_CHANGE", "data": {{}}}}\r\n')
            peer.sendall(json.dumps({{"return": now}}).encode() + b"\r\n")
            looked.release()
        else:
            peer.sendall(b'{{"return": {{}}}}\r\n')
threading.Thread(target=monitor, daemon=True).start()
console.write("[    3.600000] Run /init as init process\nspeed: started\n")
if wrong == "ends":
    sys.exit("qemu fell over")
for loop in range(3):
    console.write(f"speed: loop {{loop}} begins\n")
    looked.acquire()
    # a line can be seen half written
    console.write(f"speed: loop {{loop}} e"); console.flush(); time.sleep(0.05); console.write("nds\n")
    looked.acquire()
console.write("speed: done\n")
time.sleep(60)
'''


@pytest.fixture
def probe(tmp_path, monkeypatch):
    # a socket's path is short on macOS: the run directories are made under this one
    monkeypatch.setenv("CALLS", str(tmp_path / "calls"))
    machine = tmp_path / "machine"
    machine.write_text(MACHINE.format(python=sys.executable))
    machine.chmod(0o755)
    for name in ("zImage", "imx6q-xdj-xz-emu.dtb", "speed.cpio"):
        (tmp_path / name).write_text("")

    def run(*commands, wrong=""):
        done = subprocess.run([sys.executable, "-I", PROBE, tmp_path, tmp_path / "speed.cpio",
                               *(" ".join((str(machine), *command)) for command in commands)],
                              capture_output=True, text=True, timeout=60, env=os.environ | {"FAKE": wrong})
        calls = tmp_path / "calls"
        return done, [json.loads(line) for line in calls.read_text().splitlines()] if calls.exists() else []
    return run



def test_it_says_the_host_s_time_for_each_loop_and_the_machine_s_clock_beside_it(probe):
    done, calls = probe(["--counted"], ["--counted", "--link-hold-us", "20000"])
    assert done.returncode == 0, done.stdout + done.stderr
    lines = done.stdout.splitlines()
    assert len(lines) == 2
    for line in lines:
        figures = re.search(r"boot ([0-9.]+) s .* loops (\S+) (\S+) (\S+) s of the host's, (\S+) (\S+) (\S+) s of the machine's clock", line)
        assert figures, line
        # each loop's end is said 0.05 s after the look at its beginning
        assert all(float(value) >= 0.05 for value in figures.groups()[1:4])
        # two looks at the clock a loop, one at each end
        assert figures.groups()[4:] == ("1.000", "1.000", "1.000")
    # each emulator got its own options, and every machine was stopped
    started = [call for call in calls if call[0] == "direct"]
    assert ["--counted" in call for call in started] == [True, True]
    assert ["--link-hold-us" in call for call in started] == [False, True]
    assert [call[0] for call in calls] == ["direct", "stop", "direct", "stop"]


@pytest.mark.parametrize("wrong, said", [("refused", "emulator is held: somebody"), ("ends", "qemu fell over")])
def test_a_machine_that_gives_no_figures_is_a_failure_with_what_its_command_said(probe, wrong, said):
    done, calls = probe(["--counted"], wrong=wrong)
    assert done.returncode == 1
    assert "no measurement" in done.stdout and said in done.stdout
