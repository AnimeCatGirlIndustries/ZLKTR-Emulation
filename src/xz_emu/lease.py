# SPDX-License-Identifier: MIT
"""The emulator's lease: two emulated machines at a time on this host.
docs/interface.md, "Two machines at a time".

The lease is xzii-services' (`xs lease`): a lock in its store, taken by a command that notes
who it is and then becomes the command it was given, so the holder is the machine itself for
exactly as long as it lives. The emulator's has two slots: two machines at a time on this
host, or one that asked for the host to itself. This file only finds `xs` and words the
request; it holds no lock and names no lock file."""
import json
import os
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RESOURCE = "emulator"
# Where the services checkout is, when it is not the directory beside the main checkout.
SERVICES_VARIABLE = "ZLKTR_SERVICES"
# Its old name, still read when the new one is not set, while linux's harness and xz-uboot's
# xzboot move to the new (zlktr-xz moves with the lock to the first tag that has it). Removed
# by emu, with this fallback and its test, once both say they have.
OLD_SERVICES_VARIABLE = "XZII_SERVICES"
# `xs lease run` exits with this when another holds the resource (sysexits' EX_TEMPFAIL).
REFUSED = 75


def services():
    """The xzii-services checkout: named by the environment, else `xzii-services` beside the
    main checkout (the parent of git's common directory, so every worktree finds the same)."""
    named = os.environ.get(SERVICES_VARIABLE) or os.environ.get(OLD_SERVICES_VARIABLE)
    if named:
        return Path(named)
    common = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--path-format=absolute", "--git-common-dir"],
                            capture_output=True, text=True, check=True).stdout.strip()
    return Path(common).parent.parent / "xzii-services"


def xs():
    """The lease's command. A machine is never started without it."""
    path = services() / ".venv" / "bin" / "xs"
    if not path.exists():
        sys.exit(f"no lease command at {path}: an emulated machine is started only under xzii-services' lease "
                 f"(set {SERVICES_VARIABLE} to its checkout, or see its README to install it)")
    return path


def purpose():
    """What the machine is for: the script that asked and its arguments."""
    return " ".join([Path(sys.argv[0]).name] + sys.argv[1:])[:200] or "python"


def run(notes=(), wait=0, sole=False):
    """What goes in front of the machine's command line: take the lease, then become it. The
    lease has two slots and gives whichever is free; `sole` asks for both, for a machine that
    must have the host to itself. With `wait`, `xs` queues for the lease that long instead of
    refusing at once, so a machine that another took the lease ahead of between a look and the
    start still starts in its turn: waiting is first come, first served, and a start that
    does not wait is refused while another waits."""
    a = [str(xs()), "lease", "run", RESOURCE, "--for", purpose()]
    if sole:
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
