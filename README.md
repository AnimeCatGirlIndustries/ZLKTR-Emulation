> [!WARNING]
> **Here be dragons.** ZLKTR replaces the software on a Pioneer DJ XDJ-XZ. Using it
> means building and flashing your own boot images, kernels and root filesystems, and
> writing to the unit's NAND flash. **You need to know what you are doing: a mistake can
> brick your controller.** Back up the stock flash before you touch it, and keep a way
> to restore it.
>
> This is **very much a work in progress**. Interfaces, formats and procedures change
> without notice, much is unfinished or unproven on hardware, and nothing here is
> supported by or affiliated with Pioneer DJ / AlphaTheta.

# ZLKTR-Emulation (xz-emu)

An emulated XDJ-XZ, so that ZLKTR's loader, kernel and programs can be run and tested without
the hardware. It is QEMU 10.2.1 with a machine called `xdj-xz`: QEMU's model of the i.MX6
Quad, which is the deck's processor, with models of the chips on the deck's main board. Those
include the NAND flash and its controller, the five microcontroller links, the audio path,
the display, the touch panel and the USB hub. One command, `xz-emu`, builds QEMU and starts
machines. Other projects use the emulator through that command and the files it writes, never
by importing its code.

The emulator is for correctness, not timing: QEMU runs the processor in software, so nothing
here says how fast anything runs on a deck.

## Finding your way

| Path | What it is |
|---|---|
| [docs/architecture.md](docs/architecture.md) | how the pieces fit: the machine, the launcher, the interfaces tests use, the build |
| [docs/interface.md](docs/interface.md) | the command's verbs and options, the run directory, the monitor's properties: what callers depend on |
| [docs/spec/README.md](docs/spec/README.md) | what each device model does and does not do, in detail |
| [docs/spec/parity.md](docs/spec/parity.md) | every part of the board, how faithfully the machine stands for it, and the evidence |
| [docs/reference/](docs/reference/) | what the models are built from: the boot ROM, the NAND path, the fuses, the USB hub, the graphics drivers |
| [docs/status.toml](docs/status.toml) | open and finished tasks |
| `machine/` | the board (`board.c`) and one C file per device model |
| `patches/` | corrections to QEMU's own devices, applied by the build |
| `src/xz_emu/` | the `xz-emu` command (`cli.py`), its QEMU command line (`launch.py`) and the lease (`lease.py`) |
| `tests/` | the command's tests, and `tests/models/`, host tests of the device models |
| [AGENTS.md](AGENTS.md) | the rules work here follows |

## Build and test

You need [uv](https://docs.astral.sh/uv/), a C compiler for the model tests (`zig cc` by
default, or `$CC`), and what QEMU itself needs to build. The checkout's path must not contain
spaces or colons, since QEMU's configure refuses them.

```sh
uv sync                     # the command, into .venv
.venv/bin/xz-emu build      # fetches QEMU 10.2.1 once, applies patches/, builds build/qemu/qemu-system-arm
uv run pytest -q            # the command's and the lease's tests
sh tests/models/run.sh      # the device models' host tests
```

Starting a machine (`xz-emu direct` or `xz-emu boot`) goes through a lease held by
[ZLKTR-Services](https://github.com/AnimeCatGirlIndustries/ZLKTR-Services)' `xs` command, so
that no more than two machines run on one computer at a time. `direct` needs a kernel and
device tree from [ZLKTR-Linux](https://github.com/AnimeCatGirlIndustries/ZLKTR-Linux).
`boot` starts from the deck's boot ROM, which is read off a unit and is not in this repository.
[docs/interface.md](docs/interface.md) has the options.

## License

MIT ([LICENSE](LICENSE)): the device models in `machine/`, the launcher, the tests and the
scripts. The patches in `patches/` change QEMU's own files and are under QEMU's licence,
GPL-2.0-or-later, as is the QEMU binary the build makes with these models compiled in.

## Related projects

| Repository | What it is |
|---|---|
| [ZLKTR-XZ](https://github.com/AnimeCatGirlIndustries/ZLKTR-XZ) | The primary ZLKTR runtime on the XDJ-XZ: the deck program, the supervisor (PID 1), and the root images they live in (the utility image, the recovery image with its flash tools, and the system volume for the root on flash) |
| [ZLKTR-Core](https://github.com/AnimeCatGirlIndustries/ZLKTR-Core) | The core library shared across targets: the data model and its codecs, real-time primitives, 9P with pairing and encryption, mDNS discovery, settings, the library's database |
| [ZLKTR-Linux](https://github.com/AnimeCatGirlIndustries/ZLKTR-Linux) | The Linux kernel for the XDJ-XZ, with its drivers: the microcontroller links, the audio card, the display |
| [ZLKTR-UBoot](https://github.com/AnimeCatGirlIndustries/ZLKTR-UBoot) | The U-Boot loader and boot tooling for the XDJ-XZ: network boot by TFTP and the NAND slots |
| [ZLKTR-Emulation](https://github.com/AnimeCatGirlIndustries/ZLKTR-Emulation) | QEMU, its extensions and tooling for emulating the XDJ-XZ, used to test without the hardware |
| [ZLKTR-Services](https://github.com/AnimeCatGirlIndustries/ZLKTR-Services) | Development tools for the project's resources: image packaging, the TFTP server, unit and emulator leases, NAND writers |
