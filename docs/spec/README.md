# emulator: spec

## Purpose

Runs the whole stack without a deck, on a QEMU model of the XZ's board, so that every
change is exercised before a unit sees it. One machine, one launcher, one check.

For correctness only. QEMU emulates the cores in software, so no timing means anything
for a Cortex-A9.

## Interfaces

### The `xdj-xz` machine (`emulator/machine/`)

A board for QEMU 10.2.1, built by `sh emulator/build_qemu.sh` into
`build/qemu/qemu-system-arm` (`-M xdj-xz`). QEMU's source and objects live in the main
checkout's `.cache/qemu/` ([Building QEMU](#building-qemu)). One checkout builds at a time.

The machine is a directory: `board.c` wires, and each device model is one file with its
own state, behaviour and type registration (`pf0100.c`, `mcu.c`, `vivante.c`). A model
whose behaviour can be tested without QEMU is two files: a core with no QEMU in it (`nand.c`,
`apbh.c`, `gpmi.c`, `bch.c`), tested on the host, and a device file that puts cores on the
machine (`apbh_dev.c`, `gpmi_dev.c`). The build
script compiles every `.c` file there, so a new model is a new file, its type name in
`xdj-xz.h`, and the lines in `board.c` that place it; no list is edited.

It is QEMU's i.MX6 Quad SoC model with the XZ main board's wiring:

| Part | In the model | Not modelled |
|---|---|---|
| PF0100 PMIC, I2C2 address 0x08 | answers the driver's identification; a 128-byte register file; inactive `INT_B` drives GPIO7_IO13 high after GPIO reset | no rail or interrupt event does anything; every other register resets to 0 |
| The five microcontrollers | SPI peripherals. `mixer` and the jogs: each a byte pipe to the chardev named `mcu-mixer`, `-jog-l`, `-jog-r`, asserting its ready line while bytes wait. `power` and `panel`, which the driver polls: each answers every select period with its present reply from the first byte, set by the far end writing a whole reply (36 and 20 bytes) to `mcu-power` or `mcu-panel`; of what the SoC sends, the far end gets each period's bytes only when they differ from the period before; their request lines never move, as on the unit. The power controller stops the machine (a shutdown request; QEMU runs with `-no-shutdown`, so it waits, as a unit that is off, for a reset and a continue) when it is sent the last frame while its reply has the power switch off; with the switch on it counts the frame (`last-frames`) and does nothing, which is a guess | frames, checks, timing: whatever is on the far end of the socket owns them |
| Their lines | each device drives its ready or request GPIO; `power` and `panel` have their GPIO chip selects | `CONT`, `WRITE`, the resets |
| The 2D graphics core, at the SoC's address `0x00134000`, interrupt 10 | a stand-in the kernel's etnaviv driver binds to as a GC320 revision 5007: identity, reset, idle state, interrupts, the version-1 MMU, the front end (`LOAD_STATE`, `DRAW_2D`, `LINK`, `WAIT`, `END`, `NOP`, `STALL`), and clear and bit-blit of 32-bit pixels, copied or blended as the unit's core blends (factors zero, one, alpha and one minus alpha, a source factor's alpha being the destination's and a destination factor's the source's; the source's colour multiplied by its own alpha when asked; the unit's arithmetic), clipped, drawn into guest memory | every other operation, format, raster operation, blend factor, rotation and state: not executed, counted as an error. Timing |
| The 3D graphics core, at the SoC's address `0x00130000`, interrupt 9 | a stand-in the kernel's etnaviv driver binds to as a GC2000 revision 5108, the same model as the 2D core's with another identity (`vivante.c`): identity and limits, reset, idle state, interrupts, the version-1 MMU, the front end, and what the driver's ring puts around a 3D stream (the flushes, its pipe select, the event), so a stream that draws nothing completes and signals its fence | every 3D state and draw (`DRAW_PRIMITIVES`, `DRAW_INDEXED_PRIMITIVES`, `DRAW_INSTANCED`): not executed, counted as an error. Timing |
| The NAND controller's DMA engine (APBH), at the SoC's address `0x00110000`, interrupt 13 | every register of the block with its reset value and set, clear and toggle aliases; soft reset and clock gates; command structures fetched from guest memory and run as a chain to its end inside the register write that lets it run; PIO words, both transfer directions, the semaphore, chain, wait-for-ready, wait-for-end, halt-on-terminate; completion and error interrupts; channel reset and freeze. The kernel's `mxs-dma` driver binds to it and the NAND controller is behind channel 0 | channels 1 to 3 have nothing behind them; the sense command and a chain of more than 256 structures stop the channel with its error interrupt, counted. Counters are QOM properties `count-<name>` of `/machine/apbh` |
| The NAND controller (GPMI), at `0x00112000`, interrupt 16 | every register with its reset value; soft reset and clock gate; as the peripheral of DMA channel 0: commands for the chip's command, address and data latches with the address increment, reads, wait-for-ready (it tells the engine when the chip is ready again), any chip select from channel 0 when decoupled; transfers with error correction, where the page goes between the chip and the BCH block; the ready lines in its status register; the chip's write-protect pin follows `CTRL1` | read-and-compare, a word length other than eight bits, a buffer mask other than the whole page, and the processor driving the controller without the DMA engine are refused; no time-out is raised. Counters `count-<name>` of `/machine/gpmi` |
| The BCH block, at `0x00114000`, interrupt 15 | every register with its reset value and aliases, soft reset, the completion status and its enable; the code: binary BCH over GF(2^13), any strength the block has (2 to 40 in twos), pages in whatever layout the layout registers describe (metadata, the first block, later blocks, each followed by its parity, bit-packed), from the chip's current column; decoding corrects each block, writes the data and the metadata to guest memory and a status byte per block after the metadata (clean, the count of bits corrected, uncorrectable, erased), with the erased threshold; encoding makes the page from guest memory | the parity is the Linux kernel's `lib/bch.c` parity with each byte taken least significant bit first, the convention of the tools that write boot control blocks for this hardware; raw pages read off the unit decode with it ([the unit's NAND](../reference/nand/unit.md#against-the-units-raw-pages)). GF(2^14), blocks over 960 bytes and memory-to-memory operations are refused. The completion status is raised at once: nothing is held back while an earlier one is uncleared, which is counted. Counters `bch-<name>`, and its work `bch-stat-<name>`, of `/machine/gpmi` |
| The NAND chip, on chip select 0 | the MX30LF2G18AC's bus behaviour over an image of raw pages (2048 data and 64 spare bytes each): reset, read ID at `00h` and `20h`, parameter page, status, page read, change column, sequential cache read, page program with change column, block erase; get and set feature for the array operation mode (normal only); busy times (zero as built); write protect. Its cells are the file the property `image` names (`-global xdj-xz-gpmi.image=<path>`), mapped shared, so programs and erases are in the file; with no file the chip is blank and forgets. A machine reset is a power cycle of the chip: the cells stay. It does nothing wrong unless a fault is armed ([NAND faults](#nand-faults)) | cache program, two-plane commands, unique ID, OTP, enhanced status and the block-protection status read are refused and counted. The block-protection feature (address `A0h`) answers zeros and is counted: the datasheet says it is not valid with the chip's protection pin low, which the model takes the deck's to be (the stock software programs and erases without unlocking; the pin itself is **unverified**). Chip selects 1 to 3 are empty: writes go nowhere and reads are `0xff`, counted. Counters `chip-<name>` of `/machine/gpmi` |
| The fuse controller (OCOTP), at `0x021bc000` | every register of the block, the 128 fuse words and their shadows: fuse read, program with the unlock key (ones only, shown in the shadow after a reload), shadow override, the lock word's fields with `ERROR` on a locked access, the sticky and lock bits. The part's words come from the device's own table (the unit's lock, configuration and speed-grade words; a calibration word that is no unit's; no unique ID, keys or address) or from the file property `fuses` names (`<word> <value>` a line) | busy time: every operation ends inside the access that starts it; a power-on reset as distinct from any other (a reset keeps what was programmed since the machine started) |
| The temperature sensor, at `0x020c8180` over the words QEMU's clock model keeps there | the two registers with their aliases; a measurement that finishes when it is started; a repeating one that has a new result once the last is acknowledged and follows the die; the alarm count kept. The die's temperature is the property `die-count` (1464: 45 C by the manual's formula with the machine's calibration word), settable while the machine runs | the alarm interrupt (a result at or below the alarm count is counted, not raised); time |
| The power controller (GPC) with its two power-gating blocks, at `0x020dc000` | every register: the two request bits for the graphics and video supply, which clear themselves and switch it (a power-down only with the block's `PCR` set); the interrupt masks, which read back; the sequence registers; the load-tracking block as stored words. A power-gating register reached from user mode is a bus error, as on the unit. Output line `pu-power` is the supply's state: the 2D core takes it as `powered` and without it keeps nothing and answers nothing (its counter `unpowered`) | routing of interrupts through the masks; the ARM domain's gating; load tracking |
| The reset controller's boot-mode words and the silicon revision word | `SBMR1` and `SBMR2` read as the unit's (`0x00000ac3`, `0x02000001`: internal boot from NAND), the revision word reads i.MX 6Quad 1.5 (`0x00630005`), and the three software-reset bits the manual calls self-clearing do not stay set; `GPR10`, where the boot ROM leaves its word to start the second copy, keeps its value over a reset; laid over QEMU's models, which answer everything else | the resets themselves: nothing is reset by those bits. A power cut and a warm reset are the same reset in QEMU, so `GPR10` is kept for the life of the QEMU process, where a deck would lose it with its power |
| The two DDR memory controllers (MMDC), at `0x021b0000` and `0x021b4000` | the registers as stored words; a configuration request acknowledged while it stands; the power-saving requests acknowledged; the bits that start a calibration, a forced measurement, a reset or a dummy access clear themselves in the write that sets them, with no error, and a dummy read compares equal | the memory behind them: QEMU's memory works whatever is written, so nothing is trained and no calibration can fail |
| The crypto block's secure memory, at `0x00100000` | memory, laid over QEMU's read-only region: the boot ROM keeps its own records there | the crypto block itself, at `0x02100000`: no model, and the ROM goes on without it |
| What no model answers (`void.c`), under everything from `0x00100000` to the start of memory | a read is zero and a write is dropped, as before on this machine; each access is counted (`accesses`, `addresses`), and with a chardev called `void` each address is listed the first time it is touched, with the value written and the program counter | |
| Display, input, network | eight virtio-mmio transports at `0x02300000`, 0x200 apart, on shared peripheral interrupts 100 to 103, 110, 111, 115, 116 | the IPU and LVDS, the vector graphics core, the SSIs and the audio mux, SDMA, the Ethernet switch |

Each graphics core's stand-in counts what it does in read-only QOM properties of
`/machine/gpu2d` and `/machine/gpu3d`: `draws` (`DRAW_2D` commands on the 2D core,
`DRAW_PRIMITIVES` on the 3D core), `rects` (the 2D core's rectangles),
`events` (event interrupts raised; the driver ends every stream with one) and `errors`
(what it refused). With the cores in one card the kernel numbers the 3D core pipe 0 and
the 2D core pipe 1; a program finds each by its feature word.
With a chardev called `gpu2d` or `gpu3d` a core also writes one line per operation: `clear x0 y0 x1 y1
colour`, `blit x0 y0 x1 y1 from sx sy copy|blend`, `draw3d type start count N fragments`,
`resolve`, `event n`, `error <what>`. A front end
that waits looks at its `WAIT` again every 500 µs of virtual time, because the driver adds
work by rewriting that command in memory.

A ready-gated microcontroller's bus device (`mixer`, the jogs), exactly (the polled two, `power` and `panel`, are as the table of models above says):

| Direction | Behaviour |
|---|---|
| Socket to SoC | bytes written to the socket are queued (up to 4096) and go out on MISO, one per byte the SoC clocks; with the queue empty MISO is 0x00 |
| SoC to socket | every MOSI byte is written to the socket, four at a time |
| Line | asserted (low) while bytes are queued |
| Chip select | none: these three are always selected. `power` and `panel` ignore the bus unless their GPIO select is low |
| No chardev of that name | the device answers zeros and never asserts its line |
| Reset | queue emptied; the line returns to idle after the SoC's GPIO block has reset |

The machine runs the emulator variant of the device tree,
xz-linux's `arch/arm/boot/dts/nxp/imx/imx6q-xdj-xz-emu.dts`: the deck's tree with the unmodelled blocks disabled,
the ECSPIs' DMA channels removed, and the eight virtio transports declared. The sound card
is the kernel's loopback card (`snd-aloop`), whose two devices stand in for the two DSP
links: what the program plays on one device can be captured from the other.

### The board, block by block

The aim is a machine that stands for the XZ's hardware in full, so that the release
kernel, the deck's own device tree and the release root image run on it unchanged and
every device path is exercised before a unit is touched. How far that is, for every part
on the board, with the level of evidence behind each and the task that closes each
difference, is [parity with the board](parity.md).

Once every stand-in is replaced, the machine boots the release pair and the utility kernel's
emulator fragment has nothing left in it (`emulator.release-pair`).

The machine is not tied to the utility kernel's Linux version. The
[stock boot probes](../../bench/spec/boot-rehearsal.md) enter the captured U-Boot
and Linux 3.0 images directly and retain their console/kernel logs. They use no
emulator device tree or virtio root. Missing GPMI/BCH/APBH and board peripherals
remain a separate stock-boot qualification task (`emulator.stock-boot`); passing
the mainline utility image does not cover that path.
The [NAND/DMA contract](nand-dma.md) separates the hardware blocks, driver
behaviour and independent evidence required to qualify that storage path.

Each model is data and a function of it, like the code it stands for: a device's state is
one structure, its registers are a table, and what a write does is a `switch` over the
register. A model refuses what it does not implement and counts the refusal, as the 2D
core does; it never answers with made-up data.

### A USB stick (`tests/e2e/emulator/stick.py`, `lib.Machine`)

A stick is an image file plugged into the machine's USB host port (the SoC's second
controller, QEMU bus `usb-bus.1`) as a `usb-storage` device, while the machine runs. The
guest reaches it through the kernel's own ChipIdea, USB storage, SCSI disk and exFAT
drivers; nothing is mounted for it by the machine.

```
uv run tests/e2e/emulator/stick.py make [<image>]    # the standard stick, build/emu/stick.img
uv run tests/e2e/emulator/stick.py ls <image>        # its files and sizes
uv run tests/e2e/emulator/stick.py fsck <image>      # exit 0 when its file system is clean
```

| The standard stick | |
|---|---|
| Size and layout | 128 MiB; an MS-DOS partition table with one partition of type 7 from 1 MiB; exFAT, label `DECKSTICK` |
| `position.wav` | 63,504,044 bytes: 16-bit stereo, 44.1 kHz, six minutes. Frame `i` is left = `i` and 65535, right = `i` shifted right 16 bits, so any read or played frame says where in the file it came from |
| Free space | the rest, about 64 MiB, for what the deck writes |

The tool works on the image in a privileged Linux container, the `rootfs` build image,
which has the exFAT driver and `fsck.exfat`: the host never mounts it and nothing is
fetched. Without that image it stops and names `docker compose build`. So a case can make a stick, and after
the guest is done with it, check its file system and read its files back.

What a case does with one, through `lib.Machine`:

| Call | Does |
|---|---|
| `stick_attach(image)` | plugs it in; true when the kernel has found its first partition (`/dev/sda1`) within 20 s |
| `stick_limit(bytes_per_second)` | slows reads to that rate through QEMU's block throttle; 0 removes the limit. `stick.SLOW_READ_BPS` is the slow stick cases use: 1 MiB a second, the ceiling of a full-speed USB link and about six times one deck's playback rate. Unlimited, a cold read ran at about 5 MB a second on the development machine. What sticks deliver through the deck's hub is **to measure** |
| `stick_pull()` | unplugs it at once, whatever the guest is doing. The image is then exactly what had reached the stick |

One stick at a time. A pull is seen by the kernel as a USB disconnect: the disk node goes,
a mount of it stays until it is unmounted, and reads and writes through it fail.

### Building QEMU

```
sh emulator/build_qemu.sh        # build/qemu/qemu-system-arm
```

QEMU 10.2.1 with the machine, built on the host. It needs ninja, pkg-config, glib and
pixman (Homebrew: `ninja pkgconf glib pixman`). Its configure runs under the project's
Python, which the script names to it. Its trees live in the project, under the
main checkout's `.cache/qemu/` (ignored), which the checkout's worktrees share:

Tracked patches under `emulator/patches/` correct upstream devices before the
machine is compiled; the QEMU build stamp includes them. MAC traffic uses the
FEC MAC interrupt and timestamp events use its separate timer interrupt. The
upstream compatibility broadcast onto both lines caused an interrupt storm in
modern Linux's dedicated PPS handler. Older kernels requiring the ERR006687 GPIO
route still need an IOMUX model; timestamp/PPS timing is not qualified here. The
FEC's management port takes a board's peer in place of its built-in PHY: the
machine's is the Ethernet switch's registers (`machine/rtl8309.c`), which answer
at MDIO addresses 0 to 8; no frames pass through the switch.

The i.MX watchdog patch backports the reviewed WCR lock corrections linked in
its header. Locked fields retain WCR's own bits, and WDE/WDT preserve only
their respective sticky bits. This is necessary for Linux to restart after
the supervisor has enabled the watchdog. The secondary-loader installation
test in sibling xz-uboot exercises recovery's RESTART2 through the real driver,
ROM and NAND; neither the kernel nor the guest reset path is substituted.

| Path | Holds |
|---|---|
| `qemu-10.2.1.tar.xz` | the release, downloaded once |
| `pristine/qemu-10.2.1/` | the release unpacked, never changed |
| `checkouts/<name>-<hash>/` | one per checkout, named by the checkout's path: `src/`, a copy-on-write clone of the pristine tree with the machine hooked into `hw/arm/`, and `obj/` |

So checkouts never share a tree and any number can build at once. A checkout's first
build is a full one, about two minutes on the development machine. After that, the
machine's files are copied in only where their contents differ, and the generated
`meson.build` is rewritten only when the list of files changes, so a rebuild compiles only
what was edited: about two seconds. A copied file takes the time of the copy, so a file
edited while an earlier build was still compiling is compiled by the next one.

### One machine at a time

One emulated machine runs on the host at a time: its timing is the host's, and a second
one slows both. Nobody grants the place: it is a lease of xzii-services (`xs lease`, the
resource `emulator`; [AGENTS.md](../../../../AGENTS.md) has the lease's rules), and every QEMU
that `emulator/launch.py` describes is started under it. `Launch.argv()` begins with
`xs lease run emulator --for <the starting script and its arguments> --note run=<run
directory> --`, which takes the lease, notes the holder and becomes QEMU with the same
process id. The lease is held by the machine itself for exactly as long as it lives,
whoever started it and whether or not the starter is still there; a machine that died
leaves nothing to clear. `emulator/lease.py` finds `xs` and words the request; no lock and
no lock file is this repository's.

| | |
|---|---|
| A second machine | refused at once by `xs`: exit status 75 and one line naming the holder, on QEMU's standard error |
| The check | asks `xs lease status emulator` before it starts anything and stops with the holder's line; `--wait SECONDS` waits for it instead |
| Who holds it | `xs lease status emulator` |
| Where `xs` is | `$XZII_SERVICES/.venv/bin/xs`; without the variable, the checkout `xzii-services` beside the main checkout |
| No `xs` there (the checkout absent, or its environment not built) | no machine is started: the launcher stops with one line naming the path it looked at and what to set |

### Starting the machine (`emulator/launch.py`)

Every QEMU command line in the repository comes from `emulator/launch.py`. A `Launch` is
one invocation as parts: kernel or raw loads, serial, monitor, QMP, debugger, network,
the deck's devices, the microcontroller sockets, the NAND image and its faults. Five
profiles build one:

| Profile | Boots | Attaches | Used by |
|---|---|---|---|
| `deck(run, port)` | the utility kernel, the emulator's device tree and the utility root, on four CPUs as on a deck. No `-append`: the machine starts on the emulator tree's own command line, as the unit starts on its tree's ([kernel spec](../../kernel/README.md)) | `virtio-gpu` at 800x480, a virtio tablet, keyboard and RNG, user-mode network with SSH on `127.0.0.1:<port>`, QMP at `run/qmp`, a Unix socket per microcontroller (`run/power`, `panel`, `mixer`, `jog-l`, `jog-r`), the NAND cells in `run/nand.img`; optionally the graphics cores' operations to `run/gpu2d.log` and `run/gpu3d.log` | the check; `launch.py deck` |
| `recovery(run, port)` | the recovery kernel, the emulator's recovery tree and the recovery root, on four CPUs, on the tree's own command line | user-mode network with SSH on `127.0.0.1:<port>`, QMP at `run/qmp`, the microcontroller sockets, the NAND cells in `run/nand.img` | the check, after the deck's cases |
| `boot_rom(run, rom, nand_image)` | the ROM's image at the reset vector, one CPU, the NAND cells, the list of addresses nothing answers | nothing else | `tests/e2e/stock_boot/rehearse_rom.py` |
| `stock_uboot(uboot, console)` | the captured stock U-Boot loaded at `0x17800000`, entered at `0x17800b40`, on one CPU | optionally more raw images, the debugger stub, QMP, a NAND image and an armed fault | `tests/e2e/stock_boot/` |

```
uv run emulator/launch.py deck [--gui] [--run DIR] [--port N] [--gpu-logs]
```

With no `--port`, a free port is chosen and printed, so machines started at the same time
never collide. `--run` defaults to a new run directory, printed
([Run directories](#run-directories)). Without `--gui`, the
console goes to `run/console.log` and the display is reachable through QMP only. There is
no disk: storage is the NAND chip, and the supervisor mounts the `settings` volume on it,
as it does on a deck.

The NAND chip's cells are the file `nand.img` in the run directory. `launch.py deck` makes
it when there is none (`uv run images/nand/nandimg.py <path>`: a blank chip but for the
`settings` partition, which holds UBI with an empty volume named `settings`
(`images/nand/ubiimg.py`, the format `ubinize` writes), the `env` partition, which holds
a U-Boot environment with the machine's identity (an address and a serial number that are
no deck's), and three pages of known bytes and one block marked bad: two of the pages and the block in the partition after `boot` (`bb1`), the third the chip's last page; `boot` itself is left blank, since a machine started from the boot ROM has a unit's own pages there). UBIFS makes its file system in the volume at the first mount, and the
volume grows to the partition's space at the first attach. What is written to the
settings stays in the file from one run to the next. The file is 276,824,064 bytes: every
page its 2048 data bytes then its 64 spare bytes. The machine itself, started without the
`image` property, has a blank chip that forgets.
`images/nand/nandpack.py` puts data into such a file, or reads it out, as the deck's drivers
would: error-corrected by the machine's own BCH code in the deck's page layout, the
bad-block mark swapped (`pack`, `unpack`; it builds `images/nand/nandpack.c` for the host).

### Run directories

A run's files (the NAND chip's cells, 264 MB; the stick; the logs and sockets) are in one
directory under the checkout's `.tmp/runs/`, made and ended by `emulator/rundir.py`, which
the check and `launch.py deck` use. Nothing of a run is put
in the system's temporary directory but one symbolic link, `/tmp/xz.<name>`, to that
directory: a Unix socket's path is limited to 104 bytes, which a checkout's own path can
exceed, so every path a run hands out goes through the link.

| When | What is left |
|---|---|
| The run passed | nothing: the directory and its link are removed |
| The run failed | its logs for two days, under `.tmp/runs/`, named in the output; no file of 1 MiB or more (the images go), and no link |
| `--keep`, or `launch.py deck` with no `--run` | the directory, named in the output, for as long as the machine runs; the next run of the same checkout removes it once that machine has gone |
| The run was interrupted | whatever it had written, until the next run of the same checkout, which removes every directory whose owner is no longer running |
| `--run DIR` given to `launch.py` | `DIR` is the caller's: nothing is removed |

### NAND faults

The chip model fails only when told to. A fault is armed through the property `fault` of
`/machine/gpmi`: at start with `-global xdj-xz-gpmi.fault=...`, or on a running machine
with QMP `qom-set`. Reading the property gives what is armed; `fault-fired-fail`,
`-stuck` and `-cut` count firings. Up to eight at once, separated by `;`; `clear` disarms
them all.

    <kind> <operation> <first page>[-<last page>] [skip=N] [times=N|always] [keep=N] [release=MS]

| Part | Meaning |
|---|---|
| kind `fail` | the chip ends the operation in its usual time with FAIL in its status: a block gone bad in use. Program and erase |
| kind `stuck` | the chip stays busy: until it is reset, or for `release` milliseconds. Read (a cache read counts as a read of the page it offers), program and erase |
| kind `cut` | the supply goes: the chip ignores every cycle and the machine resets, which powers the chip on again with the cells as they were left. Under `-no-reboot` QEMU exits instead. Program and erase |
| operation, pages | `read`, `program` or `erase`, confirmed on a page in the range (an erase: on a block with a page in it). Pages are numbered from the start of the chip, 64 a block |
| `skip`, `times` | matching operations let through first (default 0); firings before the fault is spent (default 1) |
| `keep` | how much of the operation is done before the fault: bytes of the page programmed (of 2112), or pages of the block erased (of 64). Default 0. The model does not choose what a torn page holds: the test does |

What a fault cannot be: a failed or cut read, a fault on a reset, a wrong bit. Wrong bits
and factory bad-block marks are in the image file, put there with any tool that writes a
file (the `nand_ecc` case flips bits; `nandimg.py` marks a block). The controller's own
time-out for a chip that never gets ready (`TIMING1`) is not modelled: a wait on a stuck
chip does not end, is counted (`count-wait-without-end`), and each client gives up on
its own clock, as the stock kernel and mainline do after one second. That matters for
`release`: mainline's driver does not cancel its DMA chain when it gives up, so a chip
that comes back later lets the abandoned chain finish into a buffer the driver has
freed, which corrupts the guest's memory (a kernel panic). On the
deck the controller's time-out would have ended the wait within milliseconds. Until the
time-out is modelled (`emulator.gpmi-busy-timeout`), a stuck chip is not released under
a running kernel: the machine is reset. Memory keeps its
contents over the reset a power cut causes, which it would not on a deck.

### The check (`tests/e2e/emulator/check.py`)

```
uv run tests/e2e/emulator/check.py [--keep] [--wait SECONDS] [--only <case>[,<case>...]] [--list] [--port N]
```

`--help` prints the options and an option it does not know is refused, both before anything
else happens: no build is asked about and no machine started.

Before it starts a machine the check asks, as the make targets do, that every build it
boots is current (`tools.build.stamps.require`: the utility kernel, the program, the utility root
and QEMU), and stops with the make command
that cures each one that is not; `ALLOW_STALE=1` goes on knowingly
([build spec](../../build/spec/README.md)).


Boots the `deck` profile, with the 2D core's log on and a free SSH port unless `--port`
names one, runs its cases and shuts down. QEMU's own errors go to `qemu.stderr` in the run
directory, which is kept when a case fails. Exit status 0 is a pass; one `PASS` or
`FAIL` line per assertion. `--only` runs the named cases, in the table's order; `--list`
prints each case and what it asserts and boots nothing; `--keep` leaves the machine
running. It needs `zig` on the host (it builds its guest helpers), SSH to the test
image, and Docker with the images from `docker compose build` for the `stick` case (it
makes and inspects the stick's image in a privileged container, with no network).

Guest SSH uses independent connections (`ssh -S none`). A reset that loses the
saved Ethernet identity can give the guest a new DHCP address; the check updates
its port forward, and must not reuse a host-configured control master still
connected to the previous guest.
The `link_send` collector spans host socket waits and those SSH connections, so
its lifetime has a separate budget from the driver's ready timeout. It still
requires all four records in order, with matching sequence numbers and monotonic
timestamps; an expired collector is reported as `end`, not as a frame.

The check is three parts:

| Part | Is |
|---|---|
| `check.py` | the runner: builds the helpers, boots the machine, walks the table, reports. It asserts nothing itself |
| `lib.py` | `Machine`, what a case works through: SSH to the guest, the console log, QEMU's monitor, the five bus sockets, the program's counters and signals, rebinding the links, the program started on a case's arguments (`program_with`: the arguments go to `/run/deck.args` and the program is ended, so the supervisor starts it on them; on leaving it is started on its own again. `boots()` does not count these starts, and a start is held back while one more exit would bring the supervisor within one of giving the program up) |
| `cases/` | one module per case, and the table `CASES` in `cases/__init__.py` that orders them |

A case is a module whose docstring says what it asserts and whose `run(m)` asserts it. It
leaves the machine as it found it (the five devices bound to mculink, the program running
with its nodes open and every link answering), so each case runs alone and in any order. A new case is
a new file and its name in the table.

| Case | Asserts |
|---|---|
| `startup` | the machine model string is the XZ's; the PMIC driver binds; all four cores are online (the utility kernel has CPU hotplug as kexec's dependency, and a run with a core offline is not a check of the deck); no UBI device is attached (the command line attaches none); nothing is partitioned or formatted and the machine has no disk; the link driver, built into the kernel, is bound to the five microcontrollers; the program logs `deck: ready` with a KMS display; the heartbeat never stalls |
| `identity` | the supervisor has read the machine's identity from the image's `env` partition through the kernel's driver: `/run/deck.identity` holds the image's address and serial number, `eth0` has that address and got it before it came up, the partition is read-only, and the record holds an identity ([supervisor](../../supervisor/spec/README.md#identity)) |
| `devices` | four ECSPI controllers, five bus devices each with its node, a display card and an input device, each link answering as the program reads its state |
| `bound` | on the running utility kernel, every device the emulator's tree enables has a driver bound, except those the case lists with a reason: bound another way by nature (buses, register blocks, early timers), unused by the deck, or waiting for a model, each naming its task. Without booting it, the release kernel has a driver for every device the deck's tree enables ([kernel](../../kernel/README.md), `drivers.py`) |
| `leds` | every LED the deck's device tree names exists and starts off; lighting each drives its GPIO line high |
| `display` | a QMP screen dump is 800x480 and shows the program's decks view with nothing loaded, drawn by the 3D core's stand-in: the columns, the view switches with the decks view's marked and each labelled, each deck's playhead line, pixel for pixel where it checks |
| `gfx_probe` | the deck's drawing probe ([deck display spec](../../deck/spec/display.md#the-probe)) runs in the guest: the 2D core's model, revision and feature words 0 to 3 reach a program as the unit has them; every case leaves its expected pixels; the stand-in refuses nothing in the cases' streams. Points that are still to measure are printed, not asserted beyond one a channel |
| `fuses` | the kernel names silicon revision 1.5; its fuse driver reads the machine's 128 words; its thermal driver is bound and reports the temperature its formula gives for the die's count, and a warmer die reads warmer; the fuse controller and the sensor refused nothing and nothing was programmed |
| `power` | the kernel's power-domain drivers are bound; the graphics supply is on while the program draws, is switched off when the program is stopped and on again when it draws; neither graphics core was touched while off; the power controller refused nothing |
| `gpu3d` | the kernel's driver identifies a GC2000 revision 5108; the probe finds two cores, and the 3D core's model, revision, feature words 0 to 3 and limits reach a program as the unit has them; a stream that draws nothing runs through the 3D core and signals its fence, the stand-in's event count rises; the program's frames keep finishing and drawing on it; `gfx-probe --3d`'s six cases pass on it; it has refused nothing, the program's streams or the probe's (what it refused is listed if it has) |
| `gpu2d` | the kernel's driver identifies a GC320 revision 5007; it has refused nothing it was sent (what it refused is listed if it has). Its streams are the drawing probe's: the program draws on the 3D core |
| `dma` | the DMA engine's node is bound to `mxs-dma` on the running utility kernel, and the model's counters are all zero: it refused nothing the driver did |
| `nand` | the kernel's `gpmi-nand` driver names the chip as the deck's part with its size and geometry; the device tree's partitions exist; the layout's strength is 8 over 512 bytes; the block the image marks bad is counted; three marked pages and a blank one read raw through the driver are the image's bytes, spare bytes included; a page programmed raw is in the image file and reads back; a read-only partition refuses a write; no counter of the three models moved except the two the driver's probing is known to move; the DMA interrupt is the driver's and has fired |
| `nand_ecc` | through the kernel's driver and the BCH model: a blank page reads as all ones with its blocks reported erased; a page written with error correction is in the image file in four blocks, each followed by 13 parity bytes, and reads back; four bits flipped in the image file come back corrected and the kernel's count rises by four; eight in one block are corrected; a ninth makes the page uncorrectable, which the kernel counts while handing the block over as read; UBI attaches a blank partition, a volume is made, UBIFS mounts and takes a file; the partition's first block then starts with UBI's header in the image file; detached and attached again, the file is whole; UBI and UBIFS log no error; no counter of the models moved without a known reason |
| `nand_faults` | faults armed over QMP, met by the kernel's driver, UBI and UBIFS. A fault the model has not is refused. A program failed with 300 bytes done is an I/O error for the writer, the 300 bytes are in the image file, and the page reads back uncorrectable. A read the chip never comes back from times out in the driver and is an error for the reader; the machine is then reset, and the chip answers and the driver reads. Under UBI a failed program followed by a failed erase of the same block: the file being written is whole, the partition has one more bad block, and it is marked in the image file. A power cut at a page program in the middle of a UBIFS write resets the machine; it boots, UBI attaches, UBIFS recovers and the two files synced before the cut are whole; with the environment blanked before the cut, the supervisor's record is the line `missing no-environment` and it leaves `eth0` the address the machine's network card has (the machine then holds another lease, and the check points its SSH forward at it); the program is up with its links open. This case is last: it reboots the machine and leaves the NAND models' counters moved |
| `recovery` | on its own machine (`launch.py recovery`), booted after the deck's cases: the command line is the recovery tree's own; the supervisor runs SSH and DHCP and no deck program; the power controller's node is the only link's; the supervisor holds `/dev/watchdog` open; the kernel keeps its console in the tree's ramoops region; a panic or an oops resets in 10 s |
| `audio` | a capture from the loopback card holds the 440 Hz test tone, mono, at half scale of `S24_LE` on deck 1's link, and exact silence on deck 2's |
| `frames` | over about a second the program's count of presented frames rises. The rate against the guest's clock, the late and repeated-refresh counts and the time each part of a draw took are printed, not asserted: the display stand-in's vblank is a timer at its own mode's rate (75 Hz, not the panel's), and the machine's speed is the host's |
| `program_input` | a jog frame put on the bus is read by the program through its node, its check verified and its counter decoded; a frame with a wrong check is counted and not decoded |
| `program_output` | when the program opens the links again it writes one idle frame to the panel, the mixer and both jogs and none to the power controller; each goes out on the wire as stock's first frame on that link, its counter moved on by one for every frame written to the link before and its check stamped: the panel's on the next poll, a gated link's on the next transfer and the one after it; no reply fails its check |
| `panel_probe` | with the program stopped, `panel-probe` reads the left jog's link through the program's code: the first frame whole, then only the byte that changed, and the control map's reading of the jog counter |
| `program_args` | the program is started with the arguments a case leaves in `/run/deck.args` and with the plan's again once they are gone; no file is left ([supervisor](../../supervisor/spec/README.md#test-arguments-for-the-program)) |
| `wire` | an unbound microcontroller's node goes while the others stay, and its removal is one device event from the kernel (`remove misc mcu-<label>`). With all five handed to `spidev`: bytes go both ways between each and its socket, each line idles and asserts at the right level, and a transfer addressed to `power` neither drains nor reaches `panel`. Bound again, the nodes return with one `add` event each, `absent` clears and the program reopens them |
| `link_missing` | the program started with a microcontroller's node unbound starts, is ready, says the node does not open, runs with the other four; when the node is bound it opens it by the same call (`mcu: ... is back`) and has all five, without a restart |
| `link_receive` | with [mculink](../../mculink/README.md) bound afresh and the program stopped: the polled devices are asked all the while and the gated ones not at all; a polled reply that does not change is delivered once to a reader; `poll` times out with nothing waiting; a short read buffer and a write of the wrong length are refused; a frame from each microcontroller is read whole at its own node, exactly its read length, next in sequence, stamped; a gated one sends its whole frame (the longer of the two lengths, as on the unit) and with nothing written the driver clocks that many zeros in one transfer, so no reply fails its check; a reply whose check fails is counted and not delivered; no transfer failed; a node has one reader: a second open for reading is refused, a writer is not |
| `stick` | a stick plugged in while the program runs is found as a removable disk with one partition; exFAT mounts and frames read at six places in `position.wav` are the frames that belong there; slowed to 1 MiB a second, 4 MiB takes about four seconds to read; a file written by rename, synced and unmounted, then pulled, leaves a clean file system with the file whole and no temporary file; pulled in the middle of a write, the kernel reports the disconnect, the file can no longer be read, the image repairs to a clean file system, what was ejected before is untouched and nothing written after the pull is on it |
| `disk` | the program started with `--play` on the stick's `position.wav` (the supervisor's development arguments, `Machine.program_with`): its disk thread answers ready and the track is loaded and started with its length and depth; a second captured from deck 1's link is the file's frames in order, as far as the machine can show it: with no underrun counted during the capture, no break at all; with underruns counted, at least half the capture carries audio, all but one in a hundred of the frames that carry it follow the frame before, and no step is as long as a page of the arena. The breaks, the underruns, and where the steps fall are printed on every run; one track loaded, none refused, pages read, no read failed, no page refused, nothing starved; with the stick slowed to 1 MiB a second it plays on in order with nothing starved. The program's disk thread mounts the stick at its start and unmounts it at its stop, before the program on its own arguments mounts it again; the stick's file system is clean afterwards. |
| `link_send` | a frame written for a polled device goes out with its next transfer and on every one after; one for a ready-gated device waits past the ready time-out, does not hold up another device, and goes out when the line comes, the write length clocked; no transfer failed. One reader held open on that device reads answering, not answering, answering and then the frame, in that order. While a frame waits for its line the node is not writable and a non-blocking write is refused; once it has gone the next is taken at once |
| `link_sequence` | 310 distinct frames written to `jog-l` without blocking, each when `poll` says the node is writable, reach the jog's end of the bus each exactly once and in order (the last frame resent only while nothing new is written); the same with a second thread reading the node all the while; the time the 310 take, in host time |
| `watchdog` | a hung program (stopped by a signal): the supervisor says its heartbeat is stalled when it is 10 s old and stops the kicks, and the SoC's watchdog (QEMU's model) resets the machine one driver period, 60 s, after the last kick (62 s measured); the machine comes up again. A program that exits at every start (an argument it refuses) is given up after its fifth exit with the diagnostic said, and with the kicks going on the machine is not reset and still answers. The case resets the machine twice and adds about three minutes to a whole check |
| `power_switch` | the power switch reads on at rest. With the supervisor shown a level that stays on (a file bound over the attribute): switched off (the reply's byte), the driver says so once and the power key is pressed and released once on its input device, and the machine keeps running with no last frame sent. With the level shown again: the supervisor tells the program to stop and asks for the power-off, in that order, the program exits inside its time and nothing is started again, the driver sends the last frame and the machine is stopped by its power controller. Reset and continued with the switch on, it starts from cold |

Guest helpers, built with `zig cc` and copied in by the check: `spit.c` (one `spidev`
transfer and a GPIO line read), `mcuio.c` (read, write and poll a microcontroller's node),
`pcmcap.c` (capture from a kernel PCM device).

## Limits and budgets

| Limit | Value | From |
|---|---|---|
| Boot time-out in the check | 180 s | software emulation of ARM on the development machine |
| A run of the check | about 2 minutes | observed |
| Unix socket path | 104 bytes | the operating system |

## How it is checked

The emulator is the check. What keeps it honest: the wire-level part proves the machine
model's bus devices and lines behave as specified before the driver part relies on them.

The check's own options and its refusal of builds that are not current are held by
`tests/unit/tools/test_emulator_check_arguments.py` (`--help`, unknown options) and
`tests/unit/tools/test_emulator_lease.py` (the lease asked for, no machine without it).

The models written as cores have host tests, run by `sh tests/unit/emulator_models/run.sh` (and by
`tests/test_all.sh`), compiled with the undefined-behaviour sanitizer:

| Test | Covers |
|---|---|
| `tests/unit/emulator_models/nand_test.c` (22 tests) | the chip one bus cycle at a time: the ID and the ONFI signature; the parameter page, its three copies and its checksum as a host computes it; page read from any column; a status poll and the bare read that returns to the data; programming that only clears bits and leaves bytes not given; change column in both directions; block erase and its neighbours; sequential cache read across a block boundary, with the two address bytes the stock boot loader sends after each; busy times, and commands refused while busy; the feature commands, with the block-protection address answering zeros; write protect; a power cycle keeping the cells; every refusal counted under its own name; the fault table: what it refuses to arm, its eight slots, skip and times; a program and an erase failed part way with FAIL in the status; a chip stuck on a read, an erase and a cache read until reset, or for a set time; a power cut in a program and in an erase, the torn page and block exactly as `keep` says, every cycle ignored until power-on, the fault spent after it; a table not attached doing nothing |
| `tests/unit/emulator_models/apbh_test.c` (16 tests; the sense command's branch both ways, whatever the chain bit says) | reset values and the reset sequence in both the stock kernel's and mainline's style; the chains the three clients build, with their exact flag words: command, data in, a byte at a time, one whole operation with a wait for ready, wait for end of command; the boot loader's start with the channel's clock gated and its channel reset after every chain; chain after chain with no reset; the semaphore counting structures; a transfer the peripheral ends early, with and without halt; bus errors; a chain that points at itself, stopped at 256; the longest chain a client can build (215); the sense command, a channel with nothing behind it, freeze; both acknowledge styles |
| `tests/unit/emulator_models/gpmi_test.c` (15 tests) | the controller with the engine in front, the BCH block beside and the chip behind, end to end from a register write to the chip's cells, in each client's own chains: the stock kernel identifying the chip a byte per chain and reading a raw page in two transfers; mainline's one-chain operations, its eight-byte ID read and its probe of the empty second chip select; the boot loader's single-structure chains, its start through the channel's clock gate, its channel reset after every chain and its sequential cache read; raw program, a one-byte mark and erase; write protect following `CTRL1` and a soft reset; a busy chip, through the engine's wait flag and through the controller's own wait; error-corrected pages written and read in the boot loader's, the stock kernel's and mainline's chain shapes, with the completion status each of them waits for, wrong bits in the cells corrected and reported per block, an uncorrectable block, an erased page, the handle and chip select in the status register, and mainline's part-page read with a layout of its own; faults through the controller: a failed erase seen in the status read after the chain, a wait on a stuck chip that never ends and asks for no wake-up, a power cut reported to the machine once; every refusal |
| `tests/unit/emulator_models/ocotp_test.c` (8 tests) | reset values and the shadows loaded from the fuses; a fuse read as the stock U-Boot does it; a program that needs the key, adds ones only and shows after a reload; a shadow override undone by a reload; locked words: `ERROR` set, nothing changed, cleared only through the clear alias; the read lock of the SJC response; the sticky and lock bits across a reset; what is no register |
| `tests/unit/emulator_models/tempmon_test.c` (6 tests) | reset values; the stock U-Boot's five readings from one start; a repeating measurement following the die unacknowledged, as the kernel reads it; one reading after a start, and a single measurement not repeating; what the guest cannot set; the alarm count kept and a result at or below it counted |
| `tests/unit/emulator_models/gpc_test.c` (6 tests) | reset values; the boot loader switching the supply off with an unbounded poll; a kernel switching it on for use and off when idle; a power-down that needs `PCR`; the masks reading back; the power-gating registers from user mode, and what is no register |
| `tests/unit/emulator_models/mmdc_test.c` (5 tests) | registers keeping what is written; a configuration request acknowledged; each calibration, the forced measurement, the reset and the dummy accesses over when started, with no error; power-saving requests acknowledged; what is no register |
| `tests/unit/emulator_models/bch_test.c` (10 tests) | the register window; the parity of eight blocks of different lengths and strengths against `test/bch_vectors.h`, which is generated by `test/bch_vectors.py` from the Python package `bchlib` (the Linux kernel's `lib/bch.c`), an implementation that is not ours; a page encoded and decoded in the deck's layout, with every part of it where the layout puts it, 2112 bytes long with two zero bytes at the end under the stock clients' layout and 2110 under mainline's; one to eight wrong bits in each block, in data and parity, corrected and counted; nine to fourteen reported uncorrectable with the block handed over as read; erased pages and the erased threshold; mainline's part-page layouts and a block with no code; every refusal |

Each test was also run against the model with one deliberate fault at a time (79 faults
across the four cores, 30 of them in the fault code). 77 failed a test; the other two are
guards that repeat what a later step already decides, so removing them changes nothing a
test could see.

Not covered: anything timed; the display pipeline, drawing by the 3D core, the vector graphics core,
NAND, the audio links and the Ethernet switch of the real board. The 2D core's stand-in
shows that the program's streams pass the kernel's driver and mean what the stand-in takes
them to mean; that the real core means the same is settled on a deck.

## Decisions

| Decision | Because |
|---|---|
| One machine, the board's | the stack on the deck talks to the board's buses through the board's drivers; a generic virtual machine tests the program against stand-ins that the deck does not have |
| The board model is a QEMU source file built from a release, not a patch to an installed QEMU | QEMU has no plug-in interface for boards or bus devices |
| The gated bus devices are byte pipes, and the polled ones hold only a reply the test sets: none is a model of a microcontroller's firmware | the frame formats are mostly unknown; the far end of the socket can be a script today and a replay of captured traffic later, with no change to the model |
| virtio transports and the loopback card on the board model | QEMU has no model of the SoC's display or audio blocks; without stand-ins the stack has nothing to draw on or play into. NAND had a stand-in too, a virtio disk, until the machine got its own NAND models. They are declared only in the emulator's device tree |
| The 2D core is a stand-in in the machine, bound by the real driver, and it executes the streams | the program draws with the 2D core and nothing else, so without one it does not start; behind the real driver the submit path, the relocations and the MMU are exercised as on the deck; executing the streams makes the picture the evidence, and refusing what it does not know keeps a wrong stream from passing |
| The check brings its own helpers | the root image carries no test tools |

## Gaps

| Gap | Task |
|---|---|
| The sockets behind the buses are driven by fixed test frames; nothing behaves like a microcontroller. Real frames from the unit, both directions, all five links, with their lengths and check, are in the [capture archive](../../bench/reference/README.md) and the [panel protocol reference](../../../boards/xdj-xz/panel-protocol.md): the scripted far end is to answer with those | `emulator.mcu-scripted`, `emulator.mcu-models` |
| No USB device can be attached: nothing that reads a stick, or loses one, runs through the kernel's USB storage and exFAT | `emulator.stick` |
| The stick's port is full speed with no hub, where the deck's is high speed behind the board's hub | `emulator.usb-port` |
| The settings volume the machine starts with is made by our tooling, not by the stock software: whether mainline accepts the stock volume is a question for a unit | `supervisor.on-unit` |
| Every other difference between the machine and the board | [parity with the board](parity.md) |
| The 2D core's stand-in has the unit's model, revision and feature words and blends as the unit's core does for the probe's cases; its limit registers and chip date and time are zero, unread on the unit; its blend arithmetic is fitted to one measured value a channel | `emulator.gpu2d-values` |
| The 3D core's stand-in executes no 3D state or draw; its limit registers are reconstructed from the limits the stock driver recorded, not read on the unit | `emulator.gpu3d`, `bench.gpu-stock-route` |
| The program's audio thread underruns the loopback card many times a second on the emulated machine (87 underruns in 3,155 blocks of 128 frames playing the test tone, on a quiet host; none in blocks of 1,024 frames, so it is the translated guest's timing at a short period and not the loopback card): no captured second is whole at the deck's period. The test build of the program therefore runs blocks of 1,024 frames (`test_block_frames` in `deck/config.zig`), at which the `disk` case requires the captured second to be the file frame for frame; the `audio` case judges pitch within a tolerance. Nothing here runs the deck's period of 128 frames | `emulator.audio`; the unit |
| No audio path on the board's own blocks: SSI, audio mux and SDMA have no QEMU models, so the sound card node is never bound | `emulator.audio` |
| The model's PMIC has zero in every rail register, so Linux rewrites rails at boot; a deck's PMIC holds real values | `emulator.pmic-values` |
