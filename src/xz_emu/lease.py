# SPDX-License-Identifier: GPL-3.0-only
"""The emulator's lease: one emulated machine at a time on this host.
README.md, "One machine at a time".

The lease is xzii-services' (`xs lease`): a lock on one file a resource in its store, taken by
a command that notes who it is and then becomes the command it was given, so the holder is
the machine itself for exactly as long as it lives. This file only finds `xs` and words the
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
SERVICES_VARIABLE = "XZII_SERVICES"
# `xs lease run` exits with this when another holds the resource (sysexits' EX_TEMPFAIL).
REFUSED = 75


def services():
    """The xzii-services checkout: named by the environment, else `xzii-services` beside the
    main checkout (the parent of git's common directory, so every worktree finds the same)."""
    named = os.environ.get(SERVICES_VARIABLE)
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


def run(notes=(), wait=0):
    """What goes in front of the machine's command line: take the lease, then become it. With
    `wait`, `xs` queues for the lease that long instead of refusing at once, so a machine that
    another took the lease ahead of between a look and the start still starts in its turn."""
    a = [str(xs()), "lease", "run", RESOURCE, "--for", purpose()]
    if wait:
        a += ["--wait", str(wait)]
    for key, value in notes:
        a += ["--note", f"{key}={value}"]
    return a + ["--"]


def held_by(pid):
    """Whether the process `pid` holds the emulator's lease now."""
    who = holder()
    return who is not None and who.get("pid") == pid


def holder():
    """The holder's note, or None when the emulator is free."""
    out = subprocess.run([str(xs()), "lease", "status", RESOURCE, "--json"], capture_output=True, text=True, check=True).stdout
    return json.loads(out).get(RESOURCE)


def describe(who):
    since = time.strftime("%H:%M:%S", time.localtime(who["started"])) if "started" in who else "?"
    name = f"{who['holder']}, " if who.get("holder") else ""
    return f"{name}pid {who.get('pid', '?')}, for {who.get('purpose', '?')}, from {who.get('checkout', '?')}, since {since}"


def wait(seconds, say=print):
    """Wait until the emulator is free, or `seconds` have passed. Returns the holder still
    there (None: it is free)."""
    deadline = time.time() + seconds
    told = False
    while True:
        who = holder()
        if who is None or time.time() >= deadline:
            return who
        if not told:
            say(f"waiting for the emulator: {describe(who)}")
            told = True
        time.sleep(2)
