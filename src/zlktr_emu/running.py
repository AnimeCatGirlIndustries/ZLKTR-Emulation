# SPDX-License-Identifier: MIT
"""The machines running on this host, for whoever looks: a record a start leaves, never a turn it waits for.
docs/interface.md, "Machines at a time".

One file a machine in `$ZLKTR_BUILD_DIR/emulator/running/`, written as the start is about to become QEMU. A
process id is used again, so a record names its process by the id and the time that process began, which
becoming QEMU does not change. Nothing removes a record when its machine ends; `machines` does when it looks."""
import contextlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

BUILD_VARIABLE = "ZLKTR_BUILD_DIR"
# Under this free on a disk a start writes to, it says so. A judgement: a run leaves under 1 GB of files, and the
# host's swap grew by 14 GB on its system disk beside several (2026-12-27, a host of 16 GB of memory)
ROOM_GB = 5


def process_started(pid):
    """When the process began, as `ps` says it, or None when it says nothing: there is no such process, or `ps` failed."""
    said = subprocess.run(["ps", "-o", "lstart=", "-p", str(pid)], capture_output=True, text=True, env=os.environ | {"LC_ALL": "C", "TZ": "UTC"})
    return " ".join(said.stdout.split()) or None


def build():
    """The build store's directory, or None when none is named."""
    named = os.environ.get(BUILD_VARIABLE)
    return Path(named) if named else None


def note(store, who):
    """Record a machine in the build store `store`. OSError when it cannot be written."""
    if not store.is_dir():
        raise NotADirectoryError(f"{store} is not a directory")
    records = store / "emulator" / "running"
    records.mkdir(parents=True, exist_ok=True)
    began = who.get("process_started") or process_started(who["pid"])
    if began is None:
        raise OSError(f"ps does not say when process {who['pid']} began")
    now = time.time_ns()
    # a name of its own for each start: a reader that removes an ended machine's never meets a new one's
    path = records / f"{who['pid']}-{now}.json"
    part = path.with_suffix(".part")
    part.write_text(json.dumps(who | {"process_started": began, "started": now / 1e9}, indent=2, sort_keys=True) + "\n")
    part.rename(path)


def gone(pid):
    """Whether no process has this id."""
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return True
    except PermissionError:
        pass
    return False


def start(run, counted, writes=()):
    """Record this process, which is about to become the machine of `run` and write the files `writes`. One that cannot
    be recorded is said, and starts."""
    store = build()
    try:
        if store is None:
            raise OSError(f"{BUILD_VARIABLE} is not set")
        note(store, {"pid": os.getpid(), "holder": os.environ.get("ZLKTR_HOLDER"), "run": str(Path(run).resolve()), "checkout": os.getcwd(),
                     "purpose": " ".join([Path(sys.argv[0]).name] + sys.argv[1:])[:200], "clock": "counted" if counted else "host"})
    except OSError as e:
        print(f"this machine is not recorded, so `zlktr-emu status` does not show it: {e}", file=sys.stderr)
    for line in low([run, *writes, *filter(None, [store])]):
        print(line, file=sys.stderr)


def low(places):
    """A line for each disk with under ROOM_GB free, of those of `places` and of the temporary files."""
    said = {}
    for directory in (*places, os.environ.get("TMPDIR") or "/tmp"):
        try:
            free = shutil.disk_usage(directory).free
            if free < ROOM_GB * 10**9:
                said[os.stat(directory).st_dev] = f"the disk with {directory} has {free / 10**9:.1f} GB free: a machine may fail for want of room"
        except OSError:
            pass                             # a disk that cannot be asked stops nothing
    return list(said.values())


def machines(store):
    """The records of the machines running now, the first started first. An ended one's is removed: its process is
    gone, or is another. One that `ps` says nothing of and that is there is taken for the machine."""
    now = []
    for path in (store / "emulator" / "running").glob("*.json"):
        try:
            who = json.loads(path.read_text())
            pid, began = who["pid"], who["process_started"]
        except (OSError, ValueError, KeyError, TypeError):
            continue                         # another reader removed it, or it is none of ours
        try:
            found = process_started(pid)
        except OSError:
            found = None                     # no `ps` to ask
        if found == began or found is None and not gone(pid):
            now.append(who)
        else:
            with contextlib.suppress(OSError):
                path.unlink()
    return sorted(now, key=lambda who: who["started"])


def describe(who):
    since = time.strftime("%H:%M:%S", time.localtime(who["started"]))
    return f"{who.get('holder') or 'no name'}, pid {who['pid']}, {who.get('clock', '?')} clock, since {since}, in {who.get('run', '?')}, from {who.get('checkout', '?')}: {who.get('purpose', '?')}"
