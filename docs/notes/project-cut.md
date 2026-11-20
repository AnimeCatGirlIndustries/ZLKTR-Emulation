# The emulator project: what moves out of xzii

The emulator leaves xzii for a project of its own: QEMU with the XZ machine, the one launcher,
and the run-directory layout every check reads. xzii, the kernel project
([its note](../../kernel/README.md)), xz-uboot and xzii-services call its commands
and read its files; none imports it. Every check boots the unit's path: the captured ROM, a
NAND image, the loader from that NAND, and the image over real TFTP. It is proved when xzii's
whole check passes from its outputs, after the baseline on xzii's main has been taken.

## What moves

| From xzii | What it is |
|---|---|
| `emulator/machine/`, `emulator/patches/`, `emulator/build_qemu.sh` | the machine's device models, our QEMU patches, and QEMU's build from its release |
| `emulator/launch.py`, `emulator/lease.py`, `emulator/rundir.py` | the one launcher, the `emulator` lease it takes, the run directories it owns |
| `tests/e2e/emulator/guest/` | the helpers built for the guest (`mcuio`, `spit`, `pcmcap`, `ubi`) |
| `tools/build/stamps.py`, `manifest.py`, `steps.py` | the stamps and the manifest, as a library each project runs with its own list of steps |
| `docs/` | the spec, the references and the status |

What stays put: the NAND image makers (`images/nand/`) are the one NAND and FCB code, which is
xz-uboot's. The launcher takes a NAND image as a file, and builds none.

## The launcher's interface

One command, `xz-emu`, with these verbs. Each starts its machine under `xs lease run emulator`
(refused with the holder's line, or waiting `--wait SECONDS`) and execs into it, so the
machine holds the lease for exactly as long as it lives.

| Verb | Starts | Takes |
|---|---|---|
| `xz-emu boot` | the unit's path: the ROM boots the NAND image, the loader on it fetches and starts its image | `--rom FILE` (the captured ROM), `--nand FILE`, `--tftp HOST:PORT` (the server the machine's DHCP names: xs serve by default), `--run DIR`, `--ssh-port N`, `--wait SECONDS`, `--keep`, `--fault SPEC` (NAND faults armed at start), `--gpu-logs` |
| `xz-emu direct` | a kernel, tree and root placed by QEMU, for a case that has to start without a loader | `--kernel`, `--dtb`, `--initrd`, and the same run, SSH, wait and fault options |
| `xz-emu stop` | stops the machine of a run directory, by the process id the directory names | `--run DIR` |
| `xz-emu build` | QEMU with the machine, into the project's store, by key | the QEMU release, `machine/`, `patches/`, `build_qemu.sh` |

`direct` is what xzii's check does today. Once `boot` passes the same whole check, a case
uses `direct` only when no loader can start what it needs, and says why.

## The run directory: what a check reads

| File | What it is |
|---|---|
| `console.log` | the serial console from the ROM's first byte |
| `qmp` | the monitor's socket |
| `power`, `panel`, `mixer`, `jog-l`, `jog-r` | a Unix socket per microcontroller: what the SoC clocks out arrives there, and bytes written there go out on MISO (the [model's rules](../spec/README.md)) |
| `nand.img` | the chip's cells, raw, with their spare bytes; written by the machine as it runs |
| `gpu2d.log`, `gpu3d.log` | with `--gpu-logs` |
| `machine.json` | written at start: the QEMU version and the machine's key, the SSH port, the lease holder, the process id, and the inputs (ROM, NAND, TFTP, or kernel, tree and root) with their SHA-256 |

xzii's check keeps its own small client for these files: SSH, the console, QMP and the
sockets. It reads them as files and sockets; the emulator project ships no Python for it to
import.

## Who calls what

| Caller | Calls | For |
|---|---|---|
| xzii's check (`check.py`) | `xz-emu boot`, with a NAND image from xz-uboot and the package from xs | the program's and the supervisor's cases |
| the kernel project's cases | `xz-emu boot` or `direct`, with its own outputs | nand, fuses, links, watchdog, power switch (the kernel note's list) |
| xz-uboot's boot-path harness | `xz-emu boot`, with `--fault` and its NAND images | the loaders and their recovery paths |
| xzii-services | `xz-emu boot` | delivery: TFTP, kexec and selection, checked before the unit |

## Open, before the cut

| Question | Why it matters |
|---|---|
| Which tree a `boot` starts with: the emulator's (the virtio display, input and network stand-ins) or the unit's | the loader passes the tree in its package; the machine has the FEC and no IPU, so the hardware tree cannot show a display. The package for the emulator carries the emulator's tree (`make package TARGET=emulator`), and so `boot` checks the loader and the route, not the tree |
| Host time | under multi-threaded TCG the guest's clocks follow the host's, and a starved virtual CPU stalls the guest's timers on its own. A case with a deadline allows for it, as the deck's device wait now does |

## Order

As in the kernel note: the emulator project comes after the kernel project is proved, and it
is proved when xzii's whole check, run through `xz-emu boot`, passes as the baseline did. Then
the emulator's files leave xzii, in the same change that points xzii's check at `xz-emu`.
