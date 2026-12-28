# SPDX-License-Identifier: MIT
"""How fast an emulator emulates: the host's time for a fixed amount of the guest's work.

    probe.py KERNEL_DIR INITRD "ZLKTR_EMU [OPTION...]" ...

For each emulator given, a machine is booted into the probe's program (init.c) under the lease and its console followed.
The program says a line at each end of a fixed loop, three times. What is reported is the host's time between the two
lines, and the machine's own clock (`clock-ns`) between them: a counted machine's clock goes by the instructions it
ran, so it says how much work there was and not how fast it went.

The work is the loop and what the links' interrupts add while it runs, which is most of the host's time: five machines
on the owner's workstation (2026-12-28, kernel 5673a1b1, one sample each, other work beside them) took 5.6 to 8.3 s of
the host's for 2.1 to 2.2 s of the machine's clock, v20261226-2 and v20261228-1 alike, and 2.0 to 2.1 s for 1.3 s with
the links' ready lines held (`--link-hold-us 20000`). So two emulators are compared with the same options, and only
where their clocks agree: by the second and third loop, for the first is up to 7 % shorter on the machine's clock.

The host's time moves with whatever else the host does. It is reported and judged by nobody: the exit status is 1 only
when a machine gave no figures.
"""
import json
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time

LOOPS = 3
LOOK_SECONDS = 0.001        # between two looks at the console: how finely the host's time is read
WAIT_SECONDS = 900          # for a place of the emulator's lease
RUN_SECONDS = 600           # for a machine, from its start to its last line


class NoFigures(Exception):
    pass


class Clock:
    """The machine's clock, over its monitor."""

    def __init__(self, path):
        self.socket = socket.socket(socket.AF_UNIX)
        self.socket.settimeout(30)
        self.socket.connect(str(path))
        self.lines = self.socket.makefile()
        self.lines.readline()                                      # the greeting
        self.ask("qmp_capabilities")

    def ask(self, command, **arguments):
        self.socket.sendall(json.dumps({"execute": command, "arguments": arguments}).encode() + b"\n")
        for line in self.lines:
            answer = json.loads(line)
            if "error" in answer:
                raise NoFigures(f"the monitor refused {command}: {answer['error']}")
            if "return" in answer:
                return answer["return"]
        raise NoFigures("the monitor ended")

    def seconds(self):
        return self.ask("qom-get", path="/machine", property="clock-ns") / 1e9


def until(found, machine, deadline, what):
    """The host's time when `found()` is first true."""
    while not found():
        if machine.poll() is not None:
            raise NoFigures(f"the machine's command ended before {what}")
        if time.monotonic() > deadline:
            raise NoFigures(f"no {what} in time")
        time.sleep(LOOK_SECONDS)
    return time.monotonic()


def measure(command, kernel, initrd, run):
    """(the host's seconds to the program's first line, [(the host's, the machine's) seconds for each loop])."""
    console, monitor = run / "console.log", run / "qmp"
    with open(run / "command.log", "w") as log:
        machine = subprocess.Popen([command[0], "direct", "--run", run, "--wait", str(WAIT_SECONDS), *command[1:], "--kernel", kernel / "zImage",
                                    "--dtb", kernel / "imx6q-xdj-xz-emu.dtb", "--initrd", initrd], stdout=log, stderr=log)
    try:
        # the machine's time begins with its monitor's socket, not with the asking for a place
        began = until(monitor.exists, machine, time.monotonic() + WAIT_SECONDS + 60, "monitor")
        deadline = began + RUN_SECONDS

        def said(line):
            return until(lambda: console.exists() and f"{line}\n" in console.read_text(errors="replace").replace("\r", ""), machine, deadline, f'"{line}"')
        booted = said("speed: started") - began
        clock, loops = Clock(monitor), []
        for n in range(LOOPS):
            host, own = said(f"speed: loop {n} begins"), clock.seconds()
            loops.append((said(f"speed: loop {n} ends") - host, clock.seconds() - own))
        return booted, loops
    finally:
        # the start has become QEMU, which is this process's own child
        machine.terminate()
        try:
            machine.wait(10)
        except subprocess.TimeoutExpired:
            machine.kill()
            machine.wait()


def main(kernel, initrd, *emulators):
    failed = False
    for emulator in emulators:
        run = Path(tempfile.mkdtemp(prefix="speed."))
        try:
            booted, loops = measure(emulator.split(), Path(kernel), Path(initrd), run)
            print(f"speed: {emulator}: boot {booted:.2f} s of the host's; "
                  f"loops {' '.join(f'{host:.3f}' for host, _ in loops)} s of the host's, "
                  f"{' '.join(f'{own:.3f}' for _, own in loops)} s of the machine's clock", flush=True)
        except (NoFigures, OSError, ValueError) as why:
            failed = True
            print(f"speed: {emulator}: no measurement: {why}; its command said:\n{(run / 'command.log').read_text(errors='replace')}", flush=True)
        finally:
            shutil.rmtree(run)
    return 1 if failed else 0


def ended(*_):
    signal.signal(signal.SIGTERM, signal.SIG_IGN)      # a second one does not cut the cleaning short
    sys.exit(128 + signal.SIGTERM)


if __name__ == "__main__":
    if len(sys.argv) < 4:
        sys.exit('usage: probe.py KERNEL_DIR INITRD "ZLKTR_EMU [OPTION...]" ...')
    # ended from outside, it still stops its machine and removes its directory
    signal.signal(signal.SIGTERM, ended)
    sys.exit(main(*sys.argv[1:]))
