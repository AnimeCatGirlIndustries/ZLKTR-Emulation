# ZLKTR-Emulation

An emulated XDJ-XZ, so that ZLKTR's loader, kernel and programs can be run and tested without
the hardware. It is QEMU 10.2.1 with a machine called `xdj-xz`: QEMU's model of the i.MX6
Quad, which is the deck's processor, with models of the chips on the deck's main board. Those
include the NAND flash and its controller, the five microcontroller links, the audio path,
the display, the touch panel and the USB hub. One command, `zlktr-emu`, builds QEMU and starts
machines. Other projects use commands and files. The separate source-checkout
[RT jog harness](docs/spec/jog-rt.md) runs Cortex-M7 guests offline and
passes their input traces through the same SPI model as the board.

QEMU runs the processor in software, so a guest's own speed here says nothing about a deck's.
The device models keep the unit's timing where a guest depends on it (the microcontrollers'
start-up times and holds, a transfer's time on the wire, the display's frame), and
[docs/spec/parity.md](docs/spec/parity.md) says where the machine differs.

## Finding your way

| Path | What it is |
|---|---|
| [docs/architecture.md](docs/architecture.md) | how the pieces fit: the machine, the launcher, the interfaces tests use, the build |
| [docs/interface.md](docs/interface.md) | the command's verbs, options and environment, the run directory, the monitor's properties, the store of tagged builds: what callers depend on |
| [docs/spec/README.md](docs/spec/README.md) | what each device model does and does not do, in detail |
| [docs/spec/parity.md](docs/spec/parity.md) | every part of the board, how faithfully the machine stands for it, and the evidence |
| [docs/reference/](docs/reference/) | what the models are built from: the boot ROM, the NAND path, the fuses, the USB hub, the graphics drivers |
| [docs/status.toml](docs/status.toml) | open and finished tasks |
| `machine/` | the board (`board.c`) and one C file per device model |
| `patches/` | corrections to QEMU's own devices, applied by the build |
| `src/zlktr_emu/` | the `zlktr-emu` command (`cli.py`), its QEMU command line (`launch.py`) and the record of running machines (`running.py`) |
| `tests/` | the command's tests, and `tests/models/`, host tests of the device models |
| [AGENTS.md](AGENTS.md) | the rules work here follows |

## Build and test

Use Python 3.13 or newer and [uv](https://docs.astral.sh/uv/). The C model tests
use `zig cc` by default or the compiler in `CC`. Host tests run without QEMU, firmware
or a controller.

```sh
uv sync --locked
uv run pytest -q tests/test_running.py # focused launcher checks
sh tests/models/run.sh jog             # one model
uv run pytest -q                       # all Python tests
sh tests/models/run.sh                 # all host models
```

## Jog MCU checks

Run `uv run --locked pytest -q tests/models/jog_rt` for the RT model
tests. With trusted demo and recovery ELFs, run `./jog demo DEMO RECOVERY`
to check the guest against the SPI model. See the [source command](docs/interface.md#jog-mcu-probes)
for dependencies and private inputs. These checks run separately from a
booted i.MX6 machine.

## Surface monitor

Run `./surface > surface.html` and open the file in a browser. The SVG
top view follows the replay. Zoom by section, toggle outlines or hover a
lamp for its signal. Expand **Signal detail** for the wire-order readout.
System state and link counts flank the controller at widths of 1100 px
and above. On narrower screens they move below playback, stacking at
650 px. Counts are cumulative for the replay. QEMU observations appear
separately in System when present.

Try **Bad CRC** to see the lights hold, then **Standby** to see them go dark.
The [inputs](docs/interface.md#surface-monitor) also accept sampled
QEMU traffic and offline frames. Use [virtual time](docs/interface.md#virtual-time)
for timed tests and `./surface --events DIR` for a QMP window. See [the integration plan](docs/spec/surface.md)
for the MCU, DSP and LED boundaries. No board image is needed for the demo.

For the circular LCD [timing experiment](docs/interface.md#jog-lcd-timing),
run `./surface --turns > turns.html`. This compares a slow reversing turn
and normal playback at a simulated 60 Hz.

## Running a machine

`.venv/bin/zlktr-emu build` fetches QEMU, applies `patches/` and builds
`build/qemu/qemu-system-arm`. QEMU configure rejects spaces and colons in the path.
See [architecture](docs/architecture.md) for the build and [interface](docs/interface.md#its-environment)
for environment variables. `.venv/bin/zlktr-emu status` lists the machines running on this host.

`direct` needs a kernel and
device tree from [ZLKTR-Linux](https://github.com/AnimeCatGirlIndustries/ZLKTR-Linux).
`boot` starts from the deck's boot ROM, which is read off a unit and is not in this repository.
[docs/interface.md](docs/interface.md) has the options.

## License

MIT ([LICENSE](LICENSE)): the device models in `machine/`, the launcher, the tests and the
scripts. The patches in `patches/` change QEMU's own files and are under QEMU's licence,
GPL-2.0-or-later, as is the QEMU binary the build makes with these models compiled in.
