# Architecture

How the emulated XDJ-XZ is put together: the machine QEMU runs, the command that starts it,
the interfaces tests drive it through, and the build. This is an overview. The detail lives in
[the spec](spec/README.md) (what each model does), [parity](spec/parity.md) (how faithful each
part is, and on what evidence) and [the interface](interface.md) (every option, file and
property callers use). Where those say more, they are right and this is a summary.

## The pieces

| Piece | Where | What it does |
|---|---|---|
| QEMU 10.2.1 | fetched by the build into `.cache/qemu/` | the processor emulation, QEMU's i.MX6 Quad model and the generic devices (USB storage, the user network, the monitor) |
| Corrections to QEMU | `patches/` | thirteen patches to QEMU's own devices where they differ from the hardware or crash; applied before every build |
| The `xdj-xz` machine | `machine/` | the deck's main board on top of QEMU's i.MX6: `board.c` wires it, and each other file is one device model |
| The launcher | `src/zlktr_emu/` | the `zlktr-emu` command: builds QEMU, starts and stops machines, writes the run directory |
| The lease | `src/zlktr_emu/lease.py`, calling ZLKTR-Services' `xs` | limits how many machines one computer runs at a time: as many counted ones as it has places, or one that has the host to itself |

Other projects never import this code. They run `zlktr-emu`, read the files it writes, and talk
to the machine through QEMU's monitor and a few sockets: zlktr-xz's test-deck runner, xz-linux's
emulator cases (`xzk`) and ZLKTR-Services' `tests/emulator/kexec_run.py` start machines with
`direct`, xz-uboot's `xzboot` with `boot`. Each pins a tag: its build kept in
`$ZLKTR_BUILD_DIR/emulator/TAG/` and released as `zlktr-emu-<tag>-linux-arm64.tar.gz`
([the interface](interface.md#the-store-of-tagged-builds)).

## The machine

The machine is QEMU's i.MX6 Quad system-on-chip model (four Cortex-A9 cores, 1 GB of memory,
the interrupt controller, timers, UART, GPIO, SPI, I2C, the Ethernet controller and the USB
host controller) with the deck's board wired around it. Each model added here is one file in
`machine/`. A model whose logic can be tested without QEMU is split in two: a core with no
QEMU in it (for example `nand.c`, `bch.c`, `sound.c`), tested on the host by
`tests/models/`, and a `_dev.c` file that puts it on the machine.

The rule for every model is that it stands for the board, not for what one program needs. A
register's behaviour comes from a reference document or a measurement of a unit, and a guess
is marked as one. A model refuses what it does not implement and counts the refusal in a
property, so a driver that starts using more of a block than the model has is noticed. No
guest is patched to make it run on the machine.

QEMU runs the cores in software, so a guest's own speed on the machine says nothing about a
deck's. The models keep the unit's timing where a guest depends on it: the microcontrollers'
start-up times and holds, a transfer's time on the wire, the display's frame.

### Starting: from the boot ROM, or placed

A deck starts with the processor's boot ROM reading the loader from the NAND flash.
`zlktr-emu boot` does the same: it runs the boot ROM image (read off a unit; not in this
repository) from the reset vector, with the NAND chip's contents from a file. `zlktr-emu direct`
skips the ROM and the loader: QEMU places a kernel, its device tree and optionally a RAM root
in memory and starts the kernel. Names like `emulator.stock-boot` in this document are task ids
in [status.toml](status.toml).

### NAND flash

The deck's storage path is modelled in full: the DMA engine (APBH), the NAND controller
(GPMI), the error-correction block (BCH) and the Macronix MX30LF2G18AC chip over a file of raw
pages. The error-correction code is checked against raw pages read off a unit, which decode
to the unit's data and encode back to the same cells. Programs and erases go into the file, so
it persists across runs. Faults are injected only on request: a failed program or erase, a
chip stuck busy, or the power cut in the middle of an operation (the `--fault` option and the
`fault` property; [spec, NAND faults](spec/README.md#nand-faults)). The controller's own busy
time-out is not modelled. This is one of the most faithful parts of the machine
([parity](spec/parity.md#the-soc)).

### The microcontroller links

Every control, light and jog display on the deck sits behind five microcontrollers, each an
SPI device to the processor: the power controller, the panel, the mixer and the two jog
displays. Each is modelled as its firmware behaves on its link: `machine/erp.c`, `pnl.c`,
`mxr.c` and `jog.c`, each a core with no QEMU in it, put on its SPI bus by `mcu.c`. Each link
also has a socket in the run directory (`power`, `panel`, `mixer`, `jog-l`, `jog-r`), on which
a test sees what the SoC sends and stands what the microcontroller reads from the outside.
A machine starts cold, as at the switch, with each microcontroller's start-up time counting
from the machine's start; `--warm` starts it as after a warm restart, those times long over.
Each transfer takes its time on the wire at the bus clock the driver set (`patches/0012`, one
event a FIFO load by `0013`).

- The panel, the mixer and the jogs (to xz-linux's `xz/docs/mculink/spec/`): each checks
  frames, answers by itself, drives its ready line, and for the mixer and the jogs runs its
  start-up times and standby. The panel echoes the frame it was sent, one transfer late, and
  arms its port from samples of its select taken in its scan tick (`PnlPort` in `pnl.c`): a
  period that begins before the port is armed, or after a select no sample saw, is answered
  with zeros and counted (`missed`, `unseen`). The mixer acknowledges a standby request
  ("prepared") after 11 ms. The jogs answer two transfers late and keep what the deck program
  sets: their lights, ring and backlight, and the display dark after a standby request. The
  mixer and the jogs hold their ready lines for their work after each frame (50 us; 2 ms after
  a refused one); `--link-hold-us` sets a longer least hold, a departure from the unit. A
  test's whole replies on the sockets stand the inputs: keys, knobs, the wheel.
- The power controller (from reads of its firmware, to xz-linux's
  `xz/docs/mculink/spec/power-controller.md`): it builds its own reply from the power switch and the second key,
  ignores frames whose checksum fails, and drives the audio outputs' mute line: muted at start,
  raised 2000 ms after the SoC asks once its 10 s timer is out, lowered only by the power-off
  command, which also removes the supply 310 ms later. Without supply the machine stops, as a
  unit in standby, until the power switch or the second key starts it again (or a test resets
  and continues it over the monitor); a flick of the switch restarts it by itself. The mute line, its changes
  with their times, and the controller's state are readable over the monitor.

What the microcontrollers read from the outside (keys, faders, the wheel) a test supplies as
fields of a whole reply; no control can be pressed by name. A jog's lights, ring, backlight and
dark display are readable over the monitor, but nothing draws what its display shows.

### Audio

The deck sends two stereo streams to its mixer DSP and records one stereo pair back, over the
processor's two serial audio interfaces (SSI1 and SSI2), routed by the audio mux and fed by
the SDMA engine (the processor's smart DMA controller). `machine/sound.c` models those three blocks as the kernel's drivers use them
(built to the kernel's contract, ZLKTR-Linux's `xz/docs/audio/notes/ssi-model.md`), with the
DSP's end of both links as one clock of 44,100.4 frames a second of guest time
(`--sound-rate` changes it). The recorded input is the two decks' output mixed, each at half.

What it does not do:

- The SSI's frame format is not followed. Whatever word length, slot count or network-mode
  setting the driver writes is held in its registers, but every frame takes two 24-bit words
  from each transmit FIFO and gives two to each receive FIFO.
- The SDMA engine's processor is not run. Only the effect of the two ROM scripts our kernel
  uses is modelled; any other script is not acted on, and is counted. The stock kernel uses two scripts from
  firmware it loads, so its audio does not move on the machine.
- The SSI's interrupt line never rises, and its status flags beyond underrun and overrun are
  not kept.
- The DSP itself is not modelled beyond its two links' clocks and the record input; the
  emulator's tree has the deck's sound card on the two SSIs. When the mixer's standby holds
  the DSP in reset, the clocks stop.

A test can hold either link's clock, and can capture everything the far end sees through the
`sound` socket in the run directory.

### Display, graphics and touch

The first image processing unit (IPU1) is modelled as far as the kernel's display driver
needs: its registers, a frame's end every 16.24 ms (the deck panel's rate) as the vertical
blank, and page flips: a ready buffer is taken 0.48 ms after the frame's end, as measured on the unit, not with it. The picture that channel 23 scans out can be read with the monitor's
`screendump`. The LVDS receiver (the panel's serial video link) and the panel are not modelled, so a wrong lane mapping or
panel timing would still show a picture here. A frame's end is applied at the guest's next
access to the unit, which places it inside the driver's register sequences far more often
than on a deck. The backlight's pulse-width modulator holds its settings; no waveform is produced.

The 2D graphics core executes fills, copies and blends, and matches the unit's core picture
for picture on the probe's cases. The 3D core executes the subset of drawing that the deck
program emits and refuses anything else. Both run their command streams on threads of their
own, so drawing does not stop the processors.

The touch controller (a TSC2007 on I2C3) converts a touch a test sets over the monitor
(its position and resistance), and drives the pen-down line.

### USB

The deck's USB-A ports sit behind a TI TUSB4020 hub. The machine has that hub, with the unit's
own descriptors, held off the bus from reset until the kernel releases it over I2C, as on the
deck. Behind it a test can plug and pull USB sticks (image files) and a class-compliant USB
MIDI device whose MIDI wire is a socket. Two patches make QEMU's USB behave as the board does
(`patches/0007`, the controller's port speed field; `patches/0008`, no extra hub invented by
QEMU). The deck's USB port as a device for a computer is not modelled: QEMU's controller is
host-only.

### Network

The processor's own Ethernet controller is QEMU's, with three corrections (`patches/0001`,
`0003`, `0010`), on QEMU's user network: a private router with DHCP, and the guest's SSH
forwarded to a host port. `boot` restricts that network to its TFTP and DHCP. A boot host on it
answers a loader of ours with the TFTP's host as its boot server, as the development host
does on a unit's network. The
Ethernet switch between the controller and the deck's jack (an RTL8309M) is modelled only as
registers on the management bus, which the loaders write and read; frames do not pass through
it. Two machines started with the same `--wire` socket, both `--counted` since a machine on the
host's clock runs alone, share one Ethernet segment, so two emulated decks can reach each other,
including by multicast. Nothing on the host's own network is reachable as a peer.

### Everything else

Fuses, the temperature sensor, the power-gating controller, the DDR controllers, the
power-management chip (PMIC), the pad controller (`machine/iomuxc.c`: its 590 registers as
storage with the reference manual's reset values, read back over the monitor, with no effect
on any pad) and the reset controller's boot-mode words are modelled from the reference manual
and the unit's values ([spec](spec/README.md), [the fuses reference](reference/fuses-and-power-domains.md)).
Any address from 0x00100000 up to memory that no model answers reads zero, and each access is
counted (`void.c`).

## How faithful it is

[parity.md](spec/parity.md) rates every part of the board on one scale:

| Level | Means |
|---|---|
| unit | compared with data read off a unit, and agrees |
| documents | built from the datasheet, the reference manual or vendor source, and driven by the kernel's own driver |
| QEMU | QEMU's own model, which the kernel's driver binds to |
| stand-in | something the deck does not have does the job |
| absent | nothing is there |

Five parts are at unit level (the NAND path, the NAND chip, the 2D core, the boot ROM, the
USB-A hub), and one is a stand-in (a virtio entropy source). The largest difference from a deck is the device tree: a
kernel on this machine runs on an emulator variant of the deck's tree (ZLKTR-Linux's
`imx6q-xdj-xz-emu.dts`) that turns off what has no model. Anything below documents level is unverified on a deck
until a unit shows it.

## The launcher

`zlktr-emu` (`src/zlktr_emu/cli.py`) has five verbs: `build`, `status`, `direct`, `boot` and `stop`.
`launch.py` holds the only QEMU command line in the project; no other project keeps its own.

A start:

1. writes `machine.json` in the caller's run directory: the process id, the QEMU build and its
   hash, the SSH port, and every input with its hash;
2. runs QEMU under `xs lease run emulator`, so the lease is held exactly as long as QEMU lives;
3. becomes QEMU with the same process id, so a caller can watch or stop it directly.

The lease gives a counted machine one place, and a machine on the host's clock every place. `--sole`
asks every place for a counted one whose timing is what is tested, and `--timed` every place and a
quiet host for a run that asserts a time ([interface](interface.md#machines-at-a-time)). A start that cannot have its places is refused with exit status 75, or waits with
`--wait SECONDS`. `zlktr-emu status` shows the build and who holds or waits.

## What tests drive

| Interface | Used for |
|---|---|
| QEMU's monitor, the `qmp` socket | reading model counters and setting test inputs as properties of QEMU's object model (QOM): NAND faults, the switch's port links, the microcontrollers' state and their outside inputs, the touch, the sound clocks and capture, the wire's cut; plugging sticks and the MIDI device; `screendump`; `xp` reads of guest memory |
| The microcontroller sockets | the far ends of the five links: frames in and out |
| `sound` | the audio far end's capture |
| `uart` (with `--uart`) | typing at the serial console; otherwise it goes to `console.log` |
| SSH | into the guest, on the port `machine.json` names |
| `net.pcap` (with `--pcap`) | every Ethernet frame, both ways |

The full list, with each property's meaning, is [the interface](interface.md#over-the-monitor).

## The build

`zlktr-emu build` runs `build_qemu.sh`. It downloads QEMU's release once into the main
checkout's `.cache/qemu/`, gives each checkout its own copy of the tree, applies `patches/`,
copies `machine/` into QEMU's `hw/arm/xdj-xz/` (only files that changed, so a rebuild compiles
only what changed), and builds `qemu-system-arm` for Arm targets alone. The result is
`build/qemu/qemu-system-arm` and `build/qemu/build.json`, which records this checkout's commit,
whether it had uncommitted changes, the binary's SHA-256 and the hash of every source. Other
projects check a binary against that record before trusting a run.

Callers are given builds as tags (`v<date>-<n>`). A pushed tag makes CI
(`.github/workflows/ci.yml`) build on Linux arm64 and publish
`zlktr-emu-<tag>-linux-arm64.tar.gz` as the tag's release
([the interface](interface.md#the-release-asset)); on this computer each tag's build is kept,
never changed, in `$ZLKTR_BUILD_DIR/emulator/TAG/`, with its own command, which a pinned
caller starts ([the store](interface.md#the-store-of-tagged-builds)). The main checkout's build
is the work in hand.

Checks: `uv run pytest -q` for the command and the lease; `sh tests/models/run.sh` for the
device models' cores, compiled on the host with warnings as errors and the undefined-behaviour
sanitizer. A change to `machine/`, `patches/` or `launch.py` is also checked by a build and a
start of the path it touches. A machine as a whole is checked by its callers: zlktr-xz's
test-deck (its areas boot, restart, root and recovery, and its test binaries) before a build is
tagged, xz-linux's emulator cases (`xzk`) and xz-uboot's `xzboot` diagnostic boots.

## Unknown or unproven

- Nothing about the guest's speed: the processors run at the host's.
- Parts below unit level have not been compared with a deck. Assumptions are marked in each
  model's comments and in [parity.md](spec/parity.md), for example the switch's reset values,
  the touch panel's second plate, and the hub's class descriptor.
- The stock software on the machine is a separate question: the captured stock kernel reaches
  a shell from a RAM root, but its audio does not move, and booting it from NAND is not
  qualified (task `emulator.stock-boot`).
