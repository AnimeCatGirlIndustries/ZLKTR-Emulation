# ZLKTR-Emulation: how to work here

This project is the emulated XDJ-XZ: QEMU with the `xdj-xz` machine and its device models, our
patches to upstream QEMU, and the one launcher, `zlktr-emu`. Other projects (zlktr-xz, xz-linux,
xz-uboot, ZLKTR-Services) use it by its command and the files it writes, never by importing it.
[docs/interface.md](docs/interface.md) has the command's verbs, its environment, the run
directory and the store of tagged builds; [docs/architecture.md](docs/architecture.md) how the
pieces fit; [docs/](docs/) the machine's spec, its parity with the board, and the open tasks
(`docs/status.toml`).

A change here is made on a branch of this project by the session doing the work; work that
also touches another project is one plan by one session, in a worktree of the umbrella with
its own clones (the umbrella's `AGENTS.md`).

## The stack, to confirm before acting

| Question | Answer | How to confirm |
|---|---|---|
| Repository | `ZLKTR/xz-emu`, this project's submodule in the ZLKTR umbrella (zlktr-core keeps the umbrella and moves its pointer when told a commit is on origin's main); remote `origin`, github.com/AnimeCatGirlIndustries/ZLKTR-Emulation (public), branch `main`. Work in progress is done in a worktree of it, never in the submodule's own working tree, which other workers use | `git rev-parse --show-superproject-working-tree`; `git worktree list`; `git remote -v` |
| Python | uv only: `uv run`, `uv sync`, `uv add` | `pyproject.toml` |
| The command | `zlktr-emu`, installed as `.venv/bin/zlktr-emu`; source in `src/zlktr_emu` | `.venv/bin/zlktr-emu --help` |
| The QEMU build | `build/qemu/qemu-system-arm`, with `build/qemu/build.json` (ignored) | `.venv/bin/zlktr-emu status` |
| QEMU's source | release 10.2.1, fetched once into `.cache/qemu/`; a tree per checkout there | `build_qemu.sh` |
| C compiler for the model tests | `zig cc` (`~/.local/bin/zig`), or `$CC` | `tests/models/run.sh` |
| Tests | `uv run pytest -q` (the command and the lease) and `sh tests/models/run.sh` (the device models, on the host) | run them |
| The lease's command | `xs`, the `.venv/bin/xs` of the ZLKTR-Services checkout that `ZLKTR_SERVICES_DIR` names (in the umbrella, `ZLKTR/xzii-services`) | `src/zlktr_emu/lease.py` |
| Tagged builds | `$ZLKTR_BUILD_DIR/emulator/TAG/` (`ZLKTR_BUILD_DIR`, the shared build store, is set in the login environment), one immutable entry a tag, each with its own `.venv/bin/zlktr-emu`; callers start the entry their lock names | docs/interface.md, "The store of tagged builds" |

## Two machines at a time

Two emulated machines run on this computer at a time, or one that asked for the host to
itself (`--sole`, for a machine whose timing is what is tested). The lease is ZLKTR-Services'
resource `emulator`; its rules are in that project's `AGENTS.md`, and they hold here.

- Every start goes through `zlktr-emu`, which runs QEMU under `xs lease run emulator` and
  becomes it with the same process id. QEMU is never started any other way, in a test or by hand.
- Set `ZLKTR_SERVICES_DIR` (the ZLKTR-Services checkout) and name yourself with
  `ZLKTR_HOLDER` (your session's name: the holder's name `xs` shows in the lease's status).
- Look first: `.venv/bin/zlktr-emu status` names the holders and those waiting.
- Both places held, or another waiting: exit status 75 and their line. Wait with
  `--wait SECONDS` (first come, first served) or do something else. Never work around a
  refusal, and never ask another session to.
- Stop what you started (`zlktr-emu stop --run DIR`) before going idle.
- Another program calls `.venv/bin/zlktr-emu` directly when it needs the machine's process
  id: `uv run` stays as a parent of what it starts.

`zlktr-emu build`, `uv run pytest` and `tests/models/run.sh` start no machine and need no
lease. A build replaces the binary that machines started from this checkout use: build work in
progress in a worktree, never while a check runs from the same build, and give callers new
builds as tags.

## The command is an interface

zlktr-xz's test-deck runner, xz-linux's harness, xz-uboot's `xzboot` and ZLKTR-Services'
emulator tests call `zlktr-emu` and read `machine.json` and the run directory's files; each
pins a tag and checks `build/qemu/build.json` (`commit`, `modified`, `qemu_sha256`). A verb, an
option, an environment variable, an exit status, a file's name or place, or a field of
`machine.json` or `build.json` is changed only with its callers told first, and
docs/interface.md changed in the same commit. There is one launcher: no project keeps its own
QEMU command line, and none is added here beside `launch.py`.

## Never in a commit or a message

An IP address, serial number or Ethernet address of the controller or of any device on this
network. Anything read off a unit: the boot ROM, a NAND image, the stock U-Boot, a kernel, fuse
values. Those stay outside this tree; `/build` and `/.cache` are ignored.
Test vectors are made here, not captured.

What is worth keeping for development but not for a repository (logs, captures, blobs,
manuals, vendor firmware and sources, the unit's flash backups) is kept outside every
repository, and nothing here names where or points to it by path. A document states a
reading outright: its numbers and results, the builds it was taken on, its date and who took
it, never an identity value; the finding and its evidence are written here.

No test depends on kept evidence, on data captured from a unit, on an absolute path or on
the directory it is run from: what it needs is made by the test or lives in this tree.

Nothing is hidden from Colin: keeping a value out of a commit never means keeping it from him.

## How work is done here

- The machine models the board, not what one guest needs. A register's behaviour comes from a
  reference in `docs/reference/` or a measurement of the unit, and the model's comment names
  it. A guess is marked as one, and `docs/spec/parity.md` says where the machine differs.
- No guest is patched, trampolined or debugger-steered to make it run; the model is corrected.
  Fault injection is explicit (`--fault`) and named.
- A device model is one file in `machine/`; a core with no QEMU in it (`nand.c`, `bch.c`, ...)
  has a host test in `tests/models/`.
- A correction to an upstream QEMU device is a patch in `patches/`, applied by the build. The
  QEMU tree under `.cache/` is never edited by hand.
- One current way to do each thing. Docs state how the machine works now; the story of how it
  got there is git's, but a measurement is a reading and is kept with its numbers.
- Names say what a thing is: the project's name (ZLKTR) on what is ours, and an environment
  variable names what its value is (`..._DIR` for a directory) and is read in one place.
- Nothing is written into another project's checkout from here. What it must change is asked
  of its session.
- A change is checked by `uv run pytest -q` and `sh tests/models/run.sh`; a change to
  `machine/`, `patches/` or `launch.py` also by a build, a start of the path it touches, and
  zlktr-xz's test-deck before it is tagged.

## How a session talks and acts

- Answer first. A yes/no question gets yes or no as its first word. No hedge after a correct
  answer.
- What Colin has decided is not asked again, and is not reported back as his to decide.
- A blocker is one line: what blocks the step and the exact command or word that unblocks it.
  If nothing blocks it, do it.
- Report what was measured, in the turn it was measured.
- Do the work instead of handing it off and waiting for another session.

## Clean-up is part of the change

- When a replacement works, the code, tests, docs and options it replaces are deleted in the
  same change. "Keep both until later" is not a state the tree is left in.
- A test that only exercises dead code is deleted with it.
- Earlier work, including another session's, is changed or removed when it is wrong. Nothing
  is built around it.
- A temporary workaround names, in the same commit, what removes it and who does it.
- A run directory, a scratch image or a probe script made for an investigation is removed
  when it ends. An untracked file here belongs to Colin only if he said so.
