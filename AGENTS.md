# Emulator development

Read [README.md](README.md) and the affected device spec. Work on a branch in an
isolated checkout. Use one umbrella worktree with private component clones for
cross-component changes. State required access up front, finish the change, verify,
commit and push authorized work. Report the tested revision and gaps. If blocked,
identify the precise command or decision needed and continue independent work.

## Models and launcher

- Start with a failing host test. Run `sh tests/models/run.sh jog` for the jog model
  or substitute another model. Run all affected models when changing a shared core.
  For launcher changes use a pytest node or file. Host tests require no machine.
- Model hardware from references or measurements. Cite the basis beside the register
  behavior. Record uncertainty in [parity.md](docs/spec/parity.md). Keep device logic
  in `machine/` with host tests under `tests/models/`. Preserve guest-visible timing
  and bound work in time-sensitive paths.
- Express upstream fixes in `patches/`. Leave cached QEMU sources and guests untouched.
  Use explicit `--fault` injection. Generate fixtures locally. Keep ROMs, flash dumps,
  logs, identifiers and private paths outside the repository.
- Keep a single launch implementation in `launch.py`. Update consumers and the
  [interface](docs/interface.md) together for changes to commands, exit codes,
  environment, run files, `machine.json` or `build/qemu/build.json`. Remove obsolete
  paths and tests. Keep device specs and [status](docs/status.toml) current.
- Before tagging machine, patch or launch changes, build QEMU in isolation,
  exercise the affected start path and run XZ test-deck. Never replace an active build.

## Running a guest

Use `.venv/bin/zlktr-emu` directly so the process ID follows the guest. Check
`status` first. Every launch goes through the Services lease in the shared host
store. Machines run concurrently only with `--counted`: without it a start takes every
place. Use `--sole` for isolated timing on a counted machine
and `--timed` for a run that asserts a time.
On exit 75 queue with `--wait SECONDS` or continue other work. Never bypass the
lease. Stop your own guest with `stop --run DIR` before going idle.
