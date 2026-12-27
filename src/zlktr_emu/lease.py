# SPDX-License-Identifier: MIT
"""The emulator's lease: how many emulated machines run at a time on this host.
docs/interface.md, "Machines at a time".

The lease is ZLKTR-Services' (`xs lease`): a lock in its store, taken by a command that notes
who it is and then becomes the command it was given, so the holder is the machine itself for
exactly as long as it lives. The emulator's has a number of places, which ZLKTR-Services sets
for the host: that many counted machines at a time, or one that has the host to itself. This file only finds `xs` and words the
request; it holds no lock and names no lock file."""
import json
import os
import subprocess
import sys
import time
from pathlib import Path

RESOURCE = "emulator"
# The directory of a ZLKTR-Services checkout with its environment made (`uv sync` there): the
# lease's command is its `.venv/bin/xs`. Every start needs it; nothing is guessed.
SERVICES_DIR_VARIABLE = "ZLKTR_SERVICES_DIR"
# `xs lease run` exits with this when another holds the resource (sysexits' EX_TEMPFAIL).
REFUSED = 75


def xs():
    """The lease's command, from the checkout ZLKTR_SERVICES_DIR names. A machine is never
    started without it."""
    named = os.environ.get(SERVICES_DIR_VARIABLE)
    if not named:
        sys.exit(f"{SERVICES_DIR_VARIABLE} is not set: it names the ZLKTR-Services checkout whose "
                 f".venv/bin/xs takes the emulator's lease, and no machine starts without it")
    path = Path(named) / ".venv" / "bin" / "xs"
    if not path.exists():
        sys.exit(f"no lease command at {path}: {SERVICES_DIR_VARIABLE} names {named}, which has no "
                 f".venv/bin/xs (uv sync there, or see ZLKTR-Services' README)")
    return path


def purpose():
    """What the machine is for: the script that asked and its arguments."""
    return " ".join([Path(sys.argv[0]).name] + sys.argv[1:])[:200] or "python"


def run(notes=(), wait=0, sole=False, timed=False):
    """What goes in front of the machine's command line: take the lease, then become it. The
    lease gives whichever place is free; `sole` asks for every one, for a machine that must
    have the host to itself; `timed` asks for every one and for a quiet host, for a machine
    whose run asserts a time: `xs` then starts it only once the host's load is under its limit
    and any wide build has stopped for it, and exits 75 with nothing started if that does not
    come within its bound. With `wait`, `xs` queues for the lease that long instead of
    refusing at once, so a machine that another took the lease ahead of between a look and the
    start still starts in its turn: waiting is first come, first served, and a start that
    does not wait is refused while another waits."""
    a = [str(xs()), "lease", "run", RESOURCE, "--for", purpose()]
    if timed:
        a += ["--timed"]
    elif sole:
        a += ["--sole"]
    if wait:
        a += ["--wait", str(wait)]
    for key, value in notes:
        a += ["--note", f"{key}={value}"]
    return a + ["--"]


def status():
    """The emulator's lease now: the holders' notes, one for each slot held, and the notes of
    those waiting, in the order they will be served. Both empty when the emulator is free."""
    out = subprocess.run([str(xs()), "lease", "status", RESOURCE, "--json"], capture_output=True, text=True, check=True).stdout
    now = json.loads(out)[RESOURCE]
    return now["holders"], now["waiting"]


def describe(who):
    since = time.strftime("%H:%M:%S", time.localtime(who["started"])) if "started" in who else "?"
    name = f"{who['holder']}, " if who.get("holder") else ""
    slot = f"slot {who['slot']}: " if "slot" in who else ""
    sole = "the host to itself, " if who.get("sole") else ""
    return f"{slot}{sole}{name}pid {who.get('pid', '?')}, for {who.get('purpose', '?')}, from {who.get('checkout', '?')}, since {since}"
