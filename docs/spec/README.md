# The machine: spec

## Purpose

Runs the deck's software without a deck, on a QEMU model of the XZ's main board, so that every
change is exercised before a unit sees it. One machine and one launcher; the checks are their
projects' (xz-uboot's `xzboot`, zlktr-xz's test-deck runner, xz-linux's harness `xzk`,
ZLKTR-Services' `tests/emulator/kexec_run.py`), which call the launcher
([the interface](../interface.md): the command, the run directory, the monitor).

For correctness only. QEMU emulates the cores in software, so no timing means anything
for a Cortex-A9.

## How a machine starts

A deck starts one way: the SoC's boot ROM reads the loader from the NAND chip, and the loader
fetches or reads the kernel. `zlktr-emu boot` is that path and the only one that stands for a
deck: the unit's own ROM image at the reset vector, the NAND chip's cells from a file, four
processors, the board's Ethernet. Nothing is placed in memory for the guest.

| Start | What it skips | Still here because |
|---|---|---|
| `boot` | nothing | |
| `direct` | the ROM and the loader: QEMU places a kernel, a tree and a root and starts the kernel | zlktr-xz's test-deck runner, xz-linux's harness `xzk` and ZLKTR-Services' `tests/emulator/kexec_run.py` start this way |

Both put the network on the board's own Ethernet controller, on QEMU's user network: `boot`
restricted to its TFTP and DHCP, `direct` not (its guest reaches the host's loopback at
10.0.2.2). `boot` gives the entropy stand-in and the microcontroller sockets only with
`--deck`; `direct` always gives them. Neither has a stand-in for the display or for touch: the display is the SoC's own unit's
and touch the board's own controller.

## Interfaces

### The `xdj-xz` machine (`machine/`)

A board for QEMU 10.2.1, built by `zlktr-emu build` (`build_qemu.sh`) into
`build/qemu/qemu-system-arm` (`-M xdj-xz`). QEMU's source and objects live in the main
checkout's `.cache/qemu/` ([Building QEMU](#building-qemu)).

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
| PF0100 PMIC, I2C2 address 0x08 | answers the driver's identification; a 128-byte register file, kept over the SoC's reset as on the unit (a warm restart left Linux's rail settings) and reset when the main supply comes back (assumed); inactive `INT_B` drives GPIO7_IO13 high after GPIO reset | no rail or interrupt event does anything; every other register resets to 0 |
| The five microcontrollers | SPI peripherals, each as its firmware behaves on its link, to xz-linux's `xz/docs/mculink/spec/`: the power controller (`erp.c`), the panel (`pnl.c`), the mixer (`mxr.c`) and the jogs (`jog.c`), each a core with host tests. Each checks the SoC's frames, builds its own reply, drives its own ready line and keeps its state over the SoC's reset; a far end on the run directory's socket stands its inputs and sees every byte the SoC sends ([the interface](../interface.md#the-microcontrollers)). The power controller drives the audio outputs' mute line and the SoC's supply: its supply off stops the machine (QEMU runs with `-no-shutdown`, so it waits, as a unit in standby) and its return resets it | the mixer's DSP, converters, meters and idle logic; the jogs' display, encoder and key debounce; the panel's loader and the stretch of its scan tick by its keys, encoder and XPAD; the power controller's fault input, the starting state's held resets and standby's own sub-states (see [parity](parity.md)) |
| Their lines | each device drives its ready or request GPIO; `erp` and `panel` have their GPIO chip selects. The panel's port is armed from samples of its select in its firmware's scan tick, 125.5 to 144 us apart (`PnlPort`, `pnl.h`): a period begun before the fourth high sample after a low one, or after a select no sample saw low, is answered with zeros (`missed`, `unseen`). The power controller's side lines follow byte 108 of its last frame and its input `ERP_CONT` (GPIO1_IO18, from the SoC): its request line `ERP_REQ` (GPIO1_IO16), and `ERP_WRITE` (GPIO3_IO30 and the mixer) with `ERP_PNL_WRITE` (the panel); all low as the deck runs | what the jogs do with `ERP_WRITE`; reset lines: the four others are reset when the main supply returns, as the power controller cycles it, and none by the SoC's reset |
| The 2D graphics core, at the SoC's address `0x00134000`, interrupt 10 | a stand-in the kernel's etnaviv driver binds to as a GC320 revision 5007: identity, reset, idle state, interrupts, the version-1 MMU, the front end (`LOAD_STATE`, `DRAW_2D`, `LINK`, `WAIT`, `END`, `NOP`, `STALL`), and clear and bit-blit of 32-bit pixels, copied or blended as the unit's core blends (factors zero, one, alpha and one minus alpha, a source factor's alpha being the destination's and a destination factor's the source's; the source's colour multiplied by its own alpha when asked; the unit's arithmetic), clipped, drawn into guest memory | every other operation, format, raster operation, blend factor, rotation and state: not executed, counted as an error. Timing |
| The 3D graphics core, at the SoC's address `0x00130000`, interrupt 9 | a stand-in the kernel's etnaviv driver binds to as a GC2000 revision 5108, the same model as the 2D core's with another identity (`vivante.c`): identity and limits, reset, idle state, interrupts, the version-1 MMU, the front end, and the pipeline of `gc3d.c` for the subset the deck's program's 3D encoder emits: every state a stream loads is kept; the resolve engine's clear and copy between linear buffers and the resolve of a drawn target; `DRAW_PRIMITIVES` of a triangle list or strip from one vertex stream of floats, through shaders of NOP, MOV, ADD and MUL (the fragment shader's also TEXLD); one 2D texture in linear layout, A8R8G8B8 or A8L8, nearest or bilinear, clamped or repeating; source-alpha blending; an A8R8G8B8 or X8R8G8B8 target; read and written in guest memory through the MMU | anything else a draw or a resolve depends on: refused, not done, counted as an error with its reason; `DRAW_INDEXED_PRIMITIVES` and `DRAW_INSTANCED`: not executed, counted. The core's own layout of a drawn target: the model keeps one of its own, read only by its resolve engine. Timing |
| The vector graphics core (GC355), at `0x02204000`, interrupt 11 (the SoC model names neither) | a stand-in in `vivante.c` with the unit's identity as its drivers read it, answering clock control, reset and idle as the other two cores do; its own front end as far as the stock kernel's driver start uses it: a buffer at a physical address whose state loads are taken, the event state and an `END` raising the interrupt they name | vector drawing: anything else in a buffer is counted as an error and stops the run. The emulator's tree has its node off |
| The NAND controller's DMA engine (APBH), at the SoC's address `0x00110000`, interrupt 13 | every register of the block with its reset value and set, clear and toggle aliases; soft reset and clock gates; command structures fetched from guest memory and run as a chain to its end inside the register write that lets it run; PIO words, both transfer directions, the semaphore, chain, wait-for-ready, wait-for-end, halt-on-terminate; completion and error interrupts; channel reset and freeze. The kernel's `mxs-dma` driver binds to it and the NAND controller is behind channel 0 | channels 1 to 3 have nothing behind them; the sense command and a chain of more than 256 structures stop the channel with its error interrupt, counted. Counters are QOM properties `count-<name>` of `/machine/apbh` |
| The NAND controller (GPMI), at `0x00112000`, interrupt 16 | every register with its reset value; soft reset and clock gate; as the peripheral of DMA channel 0: commands for the chip's command, address and data latches with the address increment, reads, wait-for-ready (it tells the engine when the chip is ready again), any chip select from channel 0 when decoupled; transfers with error correction, where the page goes between the chip and the BCH block; the ready lines in its status register; the chip's write-protect pin follows `CTRL1` | read-and-compare, a word length other than eight bits, a buffer mask other than the whole page, and the processor driving the controller without the DMA engine are refused; no time-out is raised. Counters `count-<name>` of `/machine/gpmi` |
| The BCH block, at `0x00114000`, interrupt 15 | every register with its reset value and aliases, soft reset, the completion status and its enable; the code: binary BCH over GF(2^13), any strength the block has (2 to 40 in twos), pages in whatever layout the layout registers describe (metadata, the first block, later blocks, each followed by its parity, bit-packed), from the chip's current column; decoding corrects each block, writes the data and the metadata to guest memory and a status byte per block after the metadata (clean, the count of bits corrected, uncorrectable, erased), with the erased threshold; encoding makes the page from guest memory | the parity is the Linux kernel's `lib/bch.c` parity with each byte taken least significant bit first, the convention of the tools that write boot control blocks for this hardware; raw pages read off the unit decode with it ([the unit's NAND](../reference/nand/unit.md#against-the-units-raw-pages)). GF(2^14), blocks over 960 bytes and memory-to-memory operations are refused. The completion status is raised at once: nothing is held back while an earlier one is uncleared, which is counted. Counters `bch-<name>`, and its work `bch-stat-<name>`, of `/machine/gpmi` |
| The NAND chip, on chip select 0 | the MX30LF2G18AC's bus behaviour over an image of raw pages (2048 data and 64 spare bytes each): reset, read ID at `00h` and `20h`, parameter page, status, page read, change column, sequential cache read, page program with change column, block erase; get and set feature for the array operation mode (normal only); busy times (zero as built); write protect. Its cells are the file the property `image` names (`-global xdj-xz-gpmi.image=<path>`), mapped shared, so programs and erases are in the file; with no file the chip is blank and forgets. A machine reset is a power cycle of the chip: the cells stay. It does nothing wrong unless a fault is armed ([NAND faults](#nand-faults)) | cache program, two-plane commands, unique ID, OTP, enhanced status and the block-protection status read are refused and counted. The block-protection feature (address `A0h`) answers zeros and is counted: the datasheet says it is not valid with the chip's protection pin low, which the model takes the deck's to be (the stock software programs and erases without unlocking; the pin itself is **unverified**). Chip selects 1 to 3 are empty: writes go nowhere and reads are `0xff`, counted. Counters `chip-<name>` of `/machine/gpmi` |
| The fuse controller (OCOTP), at `0x021bc000` | every register of the block, the 128 fuse words and their shadows: fuse read, program with the unlock key (ones only, shown in the shadow after a reload), shadow override, the lock word's fields with `ERROR` on a locked access, the sticky and lock bits. The part's words come from the device's own table (the unit's lock, configuration and speed-grade words; a calibration word that is no unit's; no unique ID, keys or address) or from the file property `fuses` names (`<word> <value>` a line) | busy time: every operation ends inside the access that starts it; a power-on reset as distinct from any other (a reset keeps what was programmed since the machine started) |
| The temperature sensor, at `0x020c8180` over the words QEMU's clock model keeps there | the two registers with their aliases; a measurement that finishes when it is started; a repeating one that has a new result once the last is acknowledged and follows the die; the alarm count kept. The die's temperature is the property `die-count` (1464: 45 C by the manual's formula with the machine's calibration word), settable while the machine runs | the alarm interrupt (a result at or below the alarm count is counted, not raised); time |
| The power controller (GPC) with its two power-gating blocks, at `0x020dc000` | every register: the two request bits for the graphics and video supply, which clear themselves and switch it (a power-down only with the block's `PCR` set); the interrupt masks, which read back; the sequence registers; the load-tracking block as stored words. A power-gating register reached from user mode is a bus error, as on the unit. Output line `pu-power` is the supply's state: the 2D core takes it as `powered` and without it keeps nothing and answers nothing (its counter `unpowered`) | routing of interrupts through the masks; the ARM domain's gating; load tracking |
| The pad controller (IOMUXC), at `0x020e0000` (`iomuxc.c`) | its 590 registers, GPR0 to GPR13, the pads' mux, pad control and select-input registers, as storage with the reference manual's reset values at a power-on reset and kept at any other ([parity](parity.md) has what of that is measured), each write counted; the window's other offsets read 0 and are counted. Properties `reg-OOO` and `writes-OOO` (OOO the offset in three hex digits), `dump` (every register on a line) and `count-<name>` of `/machine/iomuxc` | any effect of a register: no mux mode routes a signal and no pull drives a line; the reserved bits are kept as written |
| The reset controller's boot-mode words and the silicon revision word | `SBMR1` and `SBMR2` read as the unit's (`0x00000ac3`, `0x02000001`: internal boot from NAND), the revision word reads i.MX 6Quad 1.5 (`0x00630005`), and the three software-reset bits the manual calls self-clearing do not stay set; `GPR10`, where the boot ROM leaves its word to start the second copy, keeps its value over a warm reset and is cleared by a power-on reset (the power controller cycling the supply), as the manual has it ("Reset only by POR"); laid over QEMU's models, which answer everything else | the resets themselves: nothing is reset by those bits. |
| The two DDR memory controllers (MMDC), at `0x021b0000` and `0x021b4000` | the registers as stored words; a configuration request acknowledged while it stands; the power-saving requests acknowledged; the bits that start a calibration, a forced measurement, a reset or a dummy access clear themselves in the write that sets them, with no error, and a dummy read compares equal | the memory behind them: QEMU's memory works whatever is written, so nothing is trained and no calibration can fail |
| The crypto block's secure memory, at `0x00100000` | memory, laid over QEMU's read-only region: the boot ROM keeps its own records there | the crypto block itself, at `0x02100000`: no model, and the ROM goes on without it |
| What no model answers (`void.c`), under everything from `0x00100000` to the start of memory | a read is zero and a write is dropped; each access is counted (`accesses`, `addresses`), and with a chardev called `void` each address is listed the first time it is touched, with the value written and the program counter | |
| The Ethernet switch (RTL8309M), on the Ethernet controller's management port | its registers at MDIO addresses 0 to 8, paged as Realtek's accessors use them; its reset on GPIO4_IO31; each port's cable, set over the monitor (`link-0` to `link-7` of `/machine/rtl8309`); the two registers the loaders write, readable there; each port's PHY page 0 as a 10/100 PHY shows it (status 0x7805 with the link, the unit's; an identity, the unit's 0x001c:0xc860), which the stock 3.0 kernel's FEC driver scans for | no frames pass through it and the controller's link does not depend on it; the reset values, the other ports' identity and the status after the stock software has run are assumed ([parity](parity.md)) |
| The first image processing unit (IPU1), at `0x02400000`, interrupts 6 and 5 | its registers, as a display that runs is told from one that does not: every register of the unit's blocks holds what was written; `IPU_MEM_RST`'s start bit reads clear at once; the reset controller's reset of the unit (`SCR` bit 3, which reads clear) puts every register back; interrupt status bits clear by writing ones; while a display interface and channel 23 are enabled, channel 23's end of frame is set every 16.24 ms and raises the unit's line when asked for. A display plane's ready buffer (channels 23 and 27) is taken 0.48 ms after a frame's end, in the blanking, as measured on the unit (a ready bit set before that instant is taken at it, one set after waits a frame), and `IPU_CHA_CUR_BUF` says which is scanned out, as the kernel's page flip reads it; `IPU_GPR` turns a one written to a ready register to clearing. The picture: what channel 23 scans out, by its parameter memory (the buffer's address, size, line length and pixel layout), is a QEMU display of the device, made the first time a display scans out and read from the guest's memory when looked at: `screendump` over the monitor with device `ipu1` gives it as a PPM, each eight-bit colour unchanged. | the frame's time is a property (`frame-ns`), not the display interface's counters; reset values taken as zero; the picture is channel 23's alone, in interleaved RGB of 16, 24 or 32 bits (anything else is no picture, counted): no second plane, no blending, no colour conversion, and it is shown whatever the display interface, the LVDS bridge and the backlight are set to. Properties `scanning`, `conf`, `cha-en` and `count-<name>` of `/machine/ipu1` |
| The first pulse-width modulator (PWM1), at `0x02080000`: the backlight | its registers: control, status, interrupt, sample, period; the software reset reads clear at once and resets them; a sample written is in use at once, so the FIFO reads empty; the status's event flags clear by ones. Properties `enabled`, `duty-permille`, `period`, `sample` and `count-<name>` of `/machine/pwm1` | no waveform, no time: the counter reads zero and is counted; PWM2 to PWM4 have no model |
| The touch controller, a TSC2007 on I2C3 at `0x48`, with its panel (`tsc2007.c`) | the chip's command byte: a measurement converts when written and is read as twelve bits in two bytes or eight in one; X and Y as the test gives them, Z1 and Z2 from the plates (the X plate 4005 ohms, the unit's) and the touch's resistance, so the kernel's driver computes that resistance back; the pen line, GPIO4_IO14, low while touched and the last command left it enabled. Property `touch` of `/machine/tsc2007`: `"X Y OHMS"` in the controller's raw values, or `"up"`; `count-<name>` | the Y plate's resistance, the readings with nothing touching and the pen line while disabled are assumed; no noise or settling; temperature and the auxiliary input convert to zero and are counted. A touch set takes effect at once, so one set between the driver's reading of one axis and the other is reported in two reports, one axis new and the other old, then both (seen by zlktr-xz's touch cases); a release inside the driver's readings gives one report at the greatest pressure before the key goes up, which the circuit predicts and the unit has not been seen to do or not |
| The sound path: SSI1 and SSI2 (`0x02028000`, `0x0202c000`), the audio mux (`0x021d8000`), SDMA (`0x020ec000`, interrupt 2) | as the kernel's three drivers use them, to their contract (xz-linux, `xz/docs/audio/notes/ssi-model.md`): the SSIs' control registers held from the unit's probe-time values, FIFO 0 of each direction fifteen deep with its counts live, the request to SDMA while enabled with room for (or holding) eight words; the audio mux's ports held, and routing each SSI to its link; SDMA's registers, a channel's context loaded through channel 0 inside the write, a burst of 32 bytes a request between the current descriptor's buffer and the FIFO, a descriptor's word written before its interrupt bit, a channel stopping on a descriptor it does not own. The far end, the mixer DSP's two links: one clock of 44,100.4 frames a second of guest time (`rate-millihertz`), counted at every look and by a timer set to the frame an SSI next asks at; the record input is the decks' mix, each at half. For a test, `/machine/sound`: `clock-1`, `clock-2` hold and release a link's clock, `capture` sends everything the far end sees to the run directory's `sound` socket in records of 20 bytes (the frame on the one clock, 64 bits; kind; link; flags, 16 bits; two words: a frame sent with a flag for a missing word, a frame of the record input, a transmitter or receiver starting or stopping, a clock stopping or returning, records dropped), `frames`, `count-<name>` | SDMA's processor and every script but the two; the SSI's interrupt line (it never rises, as on the unit) and its status flags beyond underrun and overrun; the second FIFOs; a rate of the SoC's own (the SSI is clocked from outside). The transmit watermark's comparison (room for eight words) is the unit's, measured; assumed: one request one burst, `SSIEN` off leaving the FIFOs |
| The machine's resets | `resets` of `/machine`: 1 once started, one more for every reset after; `reset-ns`, the machine's time of the last, in the clock of the power controller's `mute-changes`; `clock-ns`, that clock as the monitor reads it (never ahead; behind on a counted machine), and a mark of it known on both sides (`clock-mark`, `clock-mark-ns`: the interface). `round-ns` of the machine (set at the start, 0 unless the start is counted, at least 1,000 otherwise; reads back over the monitor): the longest round of the processors' turns on a counted clock, in ns of the machine's clock (`board.c`, patch 0014; interface.md, the counted start). No test here starts the machine: the value's read-back, the refusal under 1,000 and the bound's effect on a counted boot are a case of the kernel's (`machine.round`, with its move to the tag that has this) | |
| The acknowledgement, at `0x02301000` (`ack.c`) | the words `asked` and `done` for a check's program in the guest, `asked` and `done` of `/machine` for what drives it; the rest of the page reads 0 and drops writes: [the interface](../interface.md#an-acknowledgement-between-the-guest-and-its-driver) | the SoC has nothing there |
| Entropy | one virtio-mmio transport at `0x02300000`, shared peripheral interrupt 100, carrying QEMU's `virtio-rng-device` | the SoC's own random number generator, in the crypto block |

Each graphics core's stand-in counts what it does in read-only QOM properties of
`/machine/gpu2d` and `/machine/gpu3d`: `draws` (`DRAW_2D` commands on the 2D core,
`DRAW_PRIMITIVES` on the 3D core), `rects` (the 2D core's rectangles),
`events` (event interrupts raised; the driver ends every stream with one) and `errors`
(what it refused); the vector core's `events` and `errors` are in `/machine/gpuvg`. With the cores in one card the kernel numbers the 3D core pipe 0 and
the 2D core pipe 1; a program finds each by its feature word.
With a chardev called `gpu2d` or `gpu3d` a core also writes one line per operation: `clear x0 y0 x1 y1
colour`, `blit x0 y0 x1 y1 from sx sy copy|blend`, `draw3d type start count N fragments`,
`resolve`, `event n`, `error <what>`. Each core's front end runs on a thread of its own, without QEMU's big lock; one that
waits looks at its `WAIT` again every millisecond of host time, because the driver adds work
by rewriting that command in memory. Measured by zlktr-xz's deck-thread session on build
40ae87d0172e, the deck program for 20 s at two periods of 128 frames: underruns per deck with
its draw thread 7/5, 2/2 and 3/3, and without it 3/1, 0/0 and 0/0, at host load 4 to 7, where
before (the cores under the big lock) they were 132/30, 331/179 and 406/224, and 28/28 and
35/19, at load 7 to 14; the longest turn 3.8 to 10.6 ms against up to 114 ms. The host was
quieter for the second runs, so part of the fall may be the host's.

A kernel runs on the emulator variant of the deck's tree, xz-linux's
`arch/arm/boot/dts/nxp/imx/imx6q-xdj-xz-emu.dts`: the deck's tree with three blocks turned off
(the vector graphics core, whose stand-in serves only the stock kernel's driver; the video
codec and the second IPU, which have no model) and the one virtio transport declared. Everything else is the
deck's: the display path, the sound card on the two SSIs, the USB-A hub, the backlight, the
microcontrollers' links. That difference is what is left between the machine's tree and a
deck's (`emulator.release-pair`).

### The board, block by block

The aim is a machine that stands for the XZ's hardware in full, so that the release
kernel, the deck's own device tree and the release root image run on it unchanged and
every device path is exercised before a unit is touched. How far that is, for every part
on the board, with the level of evidence behind each and the task that closes each
difference, is [parity with the board](parity.md).

Once every stand-in is replaced, the machine boots the release pair and the utility kernel's
emulator fragment has nothing left in it (`emulator.release-pair`).

The machine is not tied to one kernel: the ROM starts whatever loader the NAND image holds,
the captured stock one included, on no tree of the emulator's and with no virtio device. The
stock Linux 3.0 started that way is not qualified (`emulator.stock-boot`).

Each model is data and a function of it, like the code it stands for: a device's state is
one structure, its registers are a table, and what a write does is a `switch` over the
register. A model refuses what it does not implement and counts the refusal, as the 2D
core does; it never answers with made-up data.

### A USB stick

A stick is an image file the caller plugs into one of the USB-A hub's two ports (QEMU bus
`usb-bus.1`, ports `1.1` and `1.2`; the kernel's `1-1.1` and `1-1.2`, as on the unit) as a
`usb-storage` device over the monitor, while the machine runs. The hub is the deck's
TUSB4020BI (`tusb4020_dev.c`): on the SoC's second host port, held off it from reset until the
kernel's driver releases it over I2C1, as on the unit, so a kernel whose tree has the hub's
node off never sees a stick. A device added with no port takes a free one of the two; with
none free it is refused (`patches/0008`: QEMU would otherwise put a hub of its own in the
last free port). The guest reaches it through the kernel's own ChipIdea, USB storage and SCSI
disk drivers; nothing is mounted for it by the machine. Reads and writes are slowed through
QEMU's block throttle (a throttle group's `limits`, set while the machine runs). A pull is seen
by the kernel as a USB disconnect.

The throttle slows; it does not hold. The stick behind the hub, 1 MiB written in 64 KiB writes
and synced: unthrottled 1.1 s; `bps-write` at 256 KiB/s 4.1 s (the rate as set); `iops-write`
at 1 a second 8.0 s; `bps-write` at 4 KiB/s, lifted 3 s in, 30.1 s: a request already waiting
keeps the delay it was given when the limit is lifted, so a stall is made by the rate chosen
for the writes it falls on, not ended on demand. The guest sees slow requests, no error and no
reset; a single request held past the kernel's SCSI command timeout (30 s for a USB disk) is
reset.

Read errors are QEMU's blkdebug, placed between the stick's `raw` node and its `file` node
(its rules are armed by the `read_aio` event the raw driver sends its child) and swapped in and
out with `blockdev-reopen` of the raw node's `file` while the stick is plugged. An EIO reaches
the guest as ABORTED COMMAND (ASC 0x00, ASCQ 0x06), which the guest's disk driver retries five
times: one failed read in the guest costs six failing reads of the device (one rule: the
guest's read succeeds; six: one I/O error; twelve: two). Each guest read of up to 128 KiB is one device read. Through a mounted file system and its page cache the count differs: one
failed read of a file costs about seven device reads in zlktr-xz's runner (the readahead's
request, which is not retried, then the page's read and its five retries), and rules spread
over any read are mostly spent by readaheads, so a rule aimed at one sector (`sector`) is the
way to fail a chosen read. The guest's printk rate limit hides most of its I/O error lines.

### A keyboard and a pointer

A USB keyboard and a relative pointer are QEMU's own `usb-kbd` and `usb-mouse`, plugged into
the hub's two ports over the monitor as a stick is; the machine adds no model for them and the
build needs no change. Keys, motion, buttons and the wheel are sent by the monitor's
`input-send-event`. On the kernel's key `5673a1b1` (xz-emu `v20261210-1`) each enumerates
behind the hub and is an event node found by its capability bits; a key held at a pull is
released to its reader; the pointer's node goes at its pull and the keyboard's stays. A key
held repeats on the machine's clock, so a test counts presses and releases, not repeats. Not
modelled: one device with several interfaces, as a keyboard with a pointer built in is (read
on the unit, 2026-12-24: one USB device, four event nodes). Not run: two keyboards or two
pointers at once, where which of the two a sent event reaches is not stated.

### Two machines on one wire

The machine's network is QEMU's user network: a router of its own, with DHCP, for the one
guest. Two machines started `--counted` with the same `--wire` socket keep their routers and share one
segment between the guests: a net filter on each machine's user network (`wire_dev.c` around
`wire.c`) sends the guest's frames addressed to another station, and its broadcasts and
multicasts, to the other machine over the socket, and gives the guest what arrives from it,
never the router. Each router so serves only its own guest, and the two never answer each
other's DHCP or ARP; the routers are told by the Ethernet addresses QEMU's user network gives
them (52:55:...). The guests take distinct addresses from their routers (10.0.2.15 on the
machine that listens on the socket, 10.0.2.16 on the one that connects) and reach each other
directly. The wire is no part of a deck: it stands for the cable and switch between two decks.
A frame the socket has no room for, or that finds no machine at the other end, is dropped
and counted; a machine never waits for the other. `cut` stops every frame on the wire, both
ways, and leaves each machine's own network as it was.

### The boot host

On a unit's network the router gives a loader its address and knows nothing of what serves
its boot image: the development host answers the loader's DHCP broadcast itself, with a
BOOTP reply that gives no address (`yiaddr` zero) and names the host as the server
(`siaddr`), a proxyDHCP answer, and the loader takes its boot server from that answer alone.
QEMU's user network is the router and the file server in one, and names its file server only
in its lease, which such a loader does not read. So the network that serves a boot image
(`--tftp`) has that host's part: a net filter (`boothost_dev.c` around `boothost.c`) that
reads what the guest sends, lets every frame on to the router, and answers a DHCP discovery
or request whose vendor class (option 60) is `zlktr.loader`, an offer for a discovery and an
acknowledgement for a request, 1 ms later, from the file server's own station (10.0.2.2 and
the Ethernet address the user network gives it), broadcast, with the transaction and
hardware address the client sent. Any other client, and any other frame, gets nothing. One
answer waits at a time. The boot host is no part of a deck: it stands for the development
host on the unit's network, whose own answer is zlktr-services' (`xs serve`).

### A USB MIDI device

A class-compliant USB MIDI device (`xdj-xz-usb-midi`) is plugged into the same port the same
way, over the monitor, with a socket the caller makes as its MIDI wire: the bytes a peer
writes to the socket reach the guest as the device's MIDI input, and what the guest sends
comes out of the socket, raw MIDI both ways. It is no part of the deck and stands for no
product: its descriptors are the class definition's own example (one input, one output, two
bulk endpoints), so the kernel's class driver binds it knowing nothing of it. Property `ways`
makes a device of one direction: `out`, the deck writes and the device only receives (a box
that follows a clock: the bulk out endpoint and its two jacks alone), or `in`, the device
only sends; a host can open such a device only in its own direction. The device is
plugged whether or not a peer is connected. It goes behind the deck's hub as a stick does,
beside one. A peer is never waited for: what the guest sends
queues for it, and past the queue is dropped and counted; what a peer sends waits for the
guest to take it.

### Building QEMU

```
zlktr-emu build     # build/qemu/qemu-system-arm, and build/qemu/build.json
```

QEMU 10.2.1 with the machine, built on the host. It needs ninja, pkg-config, glib and
pixman (Homebrew: `ninja pkgconf glib pixman`). Its configure runs under the project's
Python, which the script names to it. Its trees live in the project, under the
main checkout's `.cache/qemu/` (ignored), which the checkout's worktrees share.

The patches under `patches/` correct upstream devices; the build applies the whole series,
in order, to a fresh copy of the release, and a tree whose recorded series is not the
checkout's is made again.

| Patch | Corrects |
|---|---|
| `0001-imx-fec-separate-mac-and-timer-interrupts` | the FEC raises MAC events on its MAC interrupt and timestamp events on its timer interrupt, each on its own line, not MAC events on both; timestamp and PPS timing are not qualified |
| `0002-imx2-wdt-preserve-wcr-locks` | the watchdog's `WCR` locks, backported from the reviewed upstream corrections its header links: locked fields keep `WCR`'s own bits, the sticky `WDE` and `WDT` keep only their own, and reset releases `WDT`'s lock, so Linux's watchdog start followed by `RESTART2` resets the machine; xz-uboot's secondary-loader installation test exercises it through the real driver, ROM and NAND |
| `0003-imx-fec-board-mdio-peer` | the FEC's management port takes a board's peer in place of its built-in PHY: the machine's is the Ethernet switch's registers (`machine/rtl8309.c`), at MDIO addresses 0 to 8; no frames pass through the switch |
| `0004-arm-mptimer-periphclk-from-the-board` | the Cortex-A9's private timers count at PERIPHCLK from the board, taken afresh at each write that starts or changes a count; the board reads it from the clock controller's registers as the kernel's clock driver does, half the ARM clock (498 MHz at 996 MHz), not a fixed 100 MHz. Without it (QEMU's fixed 100 MHz) a kernel that loads counts for the real rate got every timer event 4.98 times later than it asked: sleeps of 23 ms took 47 ms on an idle processor, with wakes seconds late (emu, 2026-11-20) |
| `0005-ui-console-lookup-by-device-skips-text-consoles` | a screen dump that names a device skips text consoles while it looks for the device's, instead of aborting QEMU |
| `0006-util-darwin-poll-timeouts-are-critical-timers` | on macOS the main loop's timed wait is a one-shot `NOTE_CRITICAL` kqueue timer, which the system does not put off: an ordinary timed wait is woken tens of milliseconds late in a process run at a lowered quality of service, as a build host's sessions are (a 5 ms `select` a median 25 to 37 ms late with processors idle, a critical timer 0.05 ms), and every guest timer interrupt and model timer runs from that wait. Measured by emu, 2026-11-20: an idle guest's 23 ms sleeps took 27.3 ms without the patch and 23.3 ms with it; the retired deck project's frames case, whose flips had landed a frame late three times in ten, went from 40 frames a second back to the panel's 61.6 |
| `0007-usb-chipidea-tdi-port-speed` | the ChipIdea host port reports the attached device's speed in `PORTSC` bits 27:26, where the kernel's EHCI driver reads it, so a high-speed device is seen at 480 |
| `0008-usb-no-hub-made-up-for-the-last-free-port` | a device added with no port takes a free one, and with none left is refused; QEMU makes up no hub of its own for a bus's last free port |
| `0009-arm-gic-access-with-no-cpu` | an access to the GIC with no processor behind it (the monitor's `xp`, a debugger) sees CPU 0's banked registers instead of ending QEMU |
| `0010-imx-fec-drop-a-frame-with-no-descriptor` | the FEC takes every frame off the wire and drops one that finds no empty descriptor (`RDAR` clear), as the part does, instead of holding it for the next `RDAR` write; the receive FIFO is not modelled |
| `0011-usb-chipidea-otg-core-device-capable` | the i.MX6's OTG core answers `DCCPARAMS` as host and device capable with 8 endpoints, as the reference manual gives; the three host controllers are unchanged and the device side is not emulated |
| `0012-imx-spi-transfers-take-their-wire-time` | an ECSPI transfer takes its time on the wire: each word at SCLK, the 60 MHz reference over `CONREG`'s pre- and post-dividers, with the RX FIFO filling, the TX FIFO draining and `TC` set at that pace; `PERIODREG`'s wait states are not counted |
| `0013-imx-spi-one-event-a-fifo-load` | the words taken from the TX FIFO at once go out together, in one timer event, when their wire time has passed: only then are they clocked to the device, their replies pushed to the RX FIFO and `TC` set; the timing is `0012`'s |
| `0014-icount-a-bound-on-a-round-of-turns` | under `-icount` a round's budget of instructions, which QEMU shares out among the processors, is capped at `icount_round_ns` when a board sets it (`accel/tcg/tcg-accel-ops-icount.c`, where the budget is made from the timers' deadlines): a processor spinning for another is charged at most its share of that a round. Without a board's setting nothing changes |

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

### The NAND image

The chip's cells are a file the caller brings (`--nand`): 276,824,064 bytes, every page its
2048 data bytes then its 64 spare bytes, mapped shared, so what the machine programs and
erases is in the file. The launcher builds none: the image makers, the boot control blocks
and the packing of error-corrected pages are xz-uboot's. Started without an image the chip
is blank and forgets.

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
file (a caller flips bits or marks a block in it). The controller's own
time-out for a chip that never gets ready (`TIMING1`) is not modelled: a wait on a stuck
chip does not end, is counted (`count-wait-without-end`), and each client gives up on
its own clock, as the stock kernel and mainline do after one second. That matters for
`release`: mainline's driver does not cancel its DMA chain when it gives up, so a chip
that comes back later lets the abandoned chain finish into a buffer the driver has
freed, which corrupts the guest's memory (a kernel panic). On the
deck the controller's time-out ends the wait within milliseconds. While the time-out is not
modelled (`emulator.gpmi-busy-timeout`), a stuck chip is not released under a running
kernel: the machine is reset. The reset a power cut
causes is the SoC's alone: memory, the pad registers, `GPR10` and the power-management chip keep their
contents over it, which they would not on a deck.

## Limits and budgets

| Limit | Value | From |
|---|---|---|
| Unix socket path | 104 bytes | the operating system |

## How it is checked

The launcher and its record of running machines have tests (`uv run pytest`). The models written as cores
have host tests, run by `sh tests/models/run.sh`, compiled with the undefined-behaviour
sanitizer:

| Test | Covers |
|---|---|
| `tests/models/nand_test.c` (22 tests) | the chip one bus cycle at a time: the ID and the ONFI signature; the parameter page, its three copies and its checksum as a host computes it; page read from any column; a status poll and the bare read that returns to the data; programming that only clears bits and leaves bytes not given; change column in both directions; block erase and its neighbours; sequential cache read across a block boundary, with the two address bytes the stock boot loader sends after each; busy times, and commands refused while busy; the feature commands, with the block-protection address answering zeros; write protect; a power cycle keeping the cells; every refusal counted under its own name; the fault table: what it refuses to arm, its eight slots, skip and times; a program and an erase failed part way with FAIL in the status; a chip stuck on a read, an erase and a cache read until reset, or for a set time; a power cut in a program and in an erase, the torn page and block exactly as `keep` says, every cycle ignored until power-on, the fault spent after it; a table not attached doing nothing |
| `tests/models/apbh_test.c` (16 tests; the sense command's branch both ways, whatever the chain bit says) | reset values and the reset sequence in both the stock kernel's and mainline's style; the chains the three clients build, with their exact flag words: command, data in, a byte at a time, one whole operation with a wait for ready, wait for end of command; the boot loader's start with the channel's clock gated and its channel reset after every chain; chain after chain with no reset; the semaphore counting structures; a transfer the peripheral ends early, with and without halt; bus errors; a chain that points at itself, stopped at 256; the longest chain a client can build (215); the sense command, a channel with nothing behind it, freeze; both acknowledge styles |
| `tests/models/gpmi_test.c` (15 tests) | the controller with the engine in front, the BCH block beside and the chip behind, end to end from a register write to the chip's cells, in each client's own chains: the stock kernel identifying the chip a byte per chain and reading a raw page in two transfers; mainline's one-chain operations, its eight-byte ID read and its probe of the empty second chip select; the boot loader's single-structure chains, its start through the channel's clock gate, its channel reset after every chain and its sequential cache read; raw program, a one-byte mark and erase; write protect following `CTRL1` and a soft reset; a busy chip, through the engine's wait flag and through the controller's own wait; error-corrected pages written and read in the boot loader's, the stock kernel's and mainline's chain shapes, with the completion status each of them waits for, wrong bits in the cells corrected and reported per block, an uncorrectable block, an erased page, the handle and chip select in the status register, and mainline's part-page read with a layout of its own; faults through the controller: a failed erase seen in the status read after the chain, a wait on a stuck chip that never ends and asks for no wake-up, a power cut reported to the machine once; every refusal |
| `tests/models/ocotp_test.c` (8 tests) | reset values and the shadows loaded from the fuses; a fuse read as the stock U-Boot does it; a program that needs the key, adds ones only and shows after a reload; a shadow override undone by a reload; locked words: `ERROR` set, nothing changed, cleared only through the clear alias; the read lock of the SJC response; the sticky and lock bits across a reset; what is no register |
| `tests/models/tempmon_test.c` (6 tests) | reset values; the stock U-Boot's five readings from one start; a repeating measurement following the die unacknowledged, as the kernel reads it; one reading after a start, and a single measurement not repeating; what the guest cannot set; the alarm count kept and a result at or below it counted |
| `tests/models/gpc_test.c` (6 tests) | reset values; the boot loader switching the supply off with an unbounded poll; a kernel switching it on for use and off when idle; a power-down that needs `PCR`; the masks reading back; the power-gating registers from user mode, and what is no register |
| `tests/models/iomuxc_test.c` (5 tests) | the pad controller's table: 590 registers in the manual's order, offsets rising inside the window, each kind counted; the reference manual's reset values; storage, the write counts and what is no register; a power-on reset restoring the values, any other keeping them, both keeping the counts |
| `tests/models/mmdc_test.c` (5 tests) | registers keeping what is written; a configuration request acknowledged; each calibration, the forced measurement, the reset and the dummy accesses over when started, with no error; power-saving requests acknowledged; what is no register |
| `tests/models/bch_test.c` (10 tests) | the register window; the parity of eight blocks of different lengths and strengths against `tests/models/bch_vectors.h`, which is generated by `tests/models/bch_vectors.py` from the Python package `bchlib` (the Linux kernel's `lib/bch.c`), an implementation that is not ours; a page encoded and decoded in the deck's layout, with every part of it where the layout puts it, 2112 bytes long with two zero bytes at the end under the stock clients' layout and 2110 under mainline's; one to eight wrong bits in each block, in data and parity, corrected and counted; nine to fourteen reported uncorrectable with the block handed over as read; erased pages and the erased threshold; mainline's part-page layouts and a block with no code; every refusal |
| `tests/models/gc3d_test.c` (13 tests) | the 3D core's pipeline on the states the deck's 3D encoder loads, with its values, and what the core leaves in memory: a clear of both halves; a copy to RGB565 truncating each channel; a textured quad landing every texel on its pixel, upright; the screen's bands whole; a blended quad as the formula; an A8L8 texel; tinted glyphs in one draw within two of the formula; a repeating filtered texture between rows; a fill sampling one texel; a draw with depth on and a resolve with a flip refused, writing nothing; a load outside the core counted; a texture outside memory a bus error |
| `tests/models/ipu_test.c` (9 tests) | a loader's display read back as the kernel's probe reads it; the memory reset and the unit's reset; status bits cleared by ones; channel 23's end of frame and the two lines; a page flip's buffer taken at the frame's end; the loader's picture from the words it writes (800 by 480, RGB565, at its address) and the kernel's XRGB8888 following its flips, pixel for pixel; formats that are no picture; what is no register |
| `tests/models/erp_test.c` (17 tests) | the power controller's firmware on the link: frames by their check, the mute line from a cold start, byte 109 read while muted, the 10 s timer from 0.44 s and the 2000 ms release, the power-down with its 8 ms and 310 ms, the switch's 100 s and a flick, the latch, the supply back, the update and the link off, standby and its wake, the light blocks told dark, the reply's fixed bytes, the standby light and mode, byte 108 setting the side lines from `ERP_CONT`, the log of the line's changes, the replies handed over and carried, none while the link is off |
| `tests/models/pnl_test.c` (10 tests) | the panel on the link: the reply after a reset, the echo one transfer late, refused and short transfers, the write line taken with a frame; its port (`PnlPort`): armed on the fourth high sample after the supply, steady polls all taken, a short select between two samples losing the next period (`unseen`), a poll too soon after the last (`missed`), and both counts against the firmware harness's curves |
| `tests/models/mxr_test.c` (10 tests) | the mixer on the link: the check and the ready line's hold and 2 ms, the counter rule, the 7 s and the start-up flag read from the last frame, on-air and effects only while running, standby's prepared and done, test mode, the inputs, the firmware's own reply bytes, the replies handed over and carried: a first one and more than the queue holds among them |
| `tests/models/ack_test.c` (7 tests) | the acknowledgement: both words 0 from a reset, only the next number asked, `done` only from outside, never past `asked` and never back |
| `tests/models/jog_test.c` (6 tests) | a jog on the link: the 6 s, the check and the 2 ms, the two-transfer reply lag, the version's order, the inputs' bits and the jog's own bytes, test mode only without standby, the lights, ring and backlight (the fifth level before any frame), the replies handed over and carried |
| `tests/models/mcu_check_test.c` (3 tests) | the links' check: the CRC's standard value; the power controller's two replies the kernel's driver took, passing; the all-zero reply, a wrong check and every one-bit change of a good reply, failing |
| `tests/models/sound_test.c` (6 tests) | the sound path against its contract (xz-linux's `ssi-model.md`): the three drivers' probes leaving the unit's values; playback on both links with the first burst landed before the driver's look, the unit's register readings at every frame, the words out in order and a period's descriptor written before its interrupt bit; a late guest stalling a channel and restarting it; a held clock and a port pointed away moving nothing; capture beside playback; stop; what is refused |
| `tests/models/tsc2007_test.c` (6 tests) | the touch controller as the kernel's driver reads it: at rest; a touch's four readings with the pen line off and the resistance the driver computes from them, at six points and resistances; a harder press and a move; a release; twelve and eight bits, and a read with no command; what has no model |
| `tests/models/pwm_test.c` (5 tests) | the loader's backlight read back by the kernel, the kernel's own level, the software reset, the FIFO and the counter as the kernel looks at them, what is no register |
| `tests/models/wire_test.c` (3 tests) | which of a guest's frames go to its router, to the other machine or to both; the stream's frames in one piece, a byte at a time and cut at many places; lengths that are no frame |
| `tests/models/boothost_test.c` (2 tests) | the boot host's answer to a loader of ours, field by field as the loader checks it (a reply, its transaction and hardware address, no address given, the server named, the IP header's sum), an offer for a discovery and an acknowledgement for a request; no answer, and nothing written, for another vendor class, none, one that only begins as ours, a server's reply, a release, another port, another protocol and a frame cut short |
| `tests/models/tusb4020_test.c` (5 tests) | the USB-A hub's SMBus side: held off its port from reset, released by the kernel driver's one write and only once, the SMBus reset reloading and holding it again, writes and reads running on, the fixed bits, the unread registers counted |
| `tests/models/usb_midi_test.c` (8 tests) | the USB MIDI device's two streams by the class definition's table and examples: channel messages, running status, real-time bytes through the middle of a message and of a system exclusive one, system common messages, a system exclusive message in threes with each of its ends, what is dropped and counted; the host's events as bytes for every code index; there and back |
| `tests/models/rtl8309_test.c` (7 tests) | the Ethernet switch's paging in Realtek's accessor sequences; the two registers the loaders write, other bits kept; the link the loaders wait for; what it does not hold, counted; the reset line and a reset of the board; the stock 3.0 kernel's PHY scan finding port 0 with the unit's identity and status |

The tests were run against the models with one deliberate fault at a time (emu, 2026-11-19:
79 faults across the four cores tested then, nand, apbh, bch and gpmi, 30 of them in the fault code): 77 failed a test;
the other two were guards that repeat what a later step already decides, so removing them
changes nothing a test could see.

A machine as a whole is checked by its callers: xz-uboot's suites through `xzboot`, which
starts `zlktr-emu boot` (the ROM, the loaders, their recovery paths, TFTP); xz-linux's harness
`xzk` (the kernel's cases), zlktr-xz's test-deck runner (the program's cases) and
ZLKTR-Services' `tests/emulator/kexec_run.py` (kexec loads of recovery), which start
`zlktr-emu direct`.

Not covered on the host: what has no core of its own (the graphics cores' front ends and the
2D core's operations in `vivante.c`, the vector core, the microcontrollers on their buses in
`mcu.c`, the PMIC, and what no model answers in `void.c`); the Ethernet switch's frames, which
no model passes; the time anything takes on the board. The graphics cores' stand-ins show that
the program's streams pass the kernel's driver and mean what the stand-ins take them to mean;
that the real cores mean the same is settled on a deck.

## Decisions

| Decision | Because |
|---|---|
| One machine, the board's | the stack on the deck talks to the board's buses through the board's drivers; a generic virtual machine tests the program against stand-ins that the deck does not have |
| The board model is a QEMU source file built from a release, not a patch to an installed QEMU | QEMU has no plug-in interface for boards or bus devices |
| Each microcontroller is a model of its firmware's behaviour on the link, and a far end stands only its inputs | xz-linux's mculink spec has each link from the firmwares; a test drives the controls a deck's user would, not the microcontroller's answers |
| a virtio transport for entropy | the SoC's own random number generator has no model; the transport is declared only in the emulator's device tree |
| The graphics cores are stand-ins in the machine, bound by the real driver, and they execute the streams | the program draws with the 2D and 3D cores, so without them it does not start; behind the real driver the submit path, the relocations and the MMU are exercised as on the deck; executing the streams makes the picture the evidence, and refusing what it does not know keeps a wrong stream from passing |

## Gaps

| Gap | Task |
|---|---|
| Two ways to start a machine, of which one is a deck's; what a start attaches differs between them ([How a machine starts](#how-a-machine-starts)) | |
| A kernel on the machine runs on the emulator's variant of the device tree: the deck's with the vector core, the VPU and the second image processing unit turned off, and a virtio transport for entropy | `emulator.release-pair` |
| Every other difference between the machine and the board | [parity with the board](parity.md) |
| The 2D core's stand-in has the unit's model, revision and feature words and blends as the unit's core does for the probe's cases; its limit registers and chip date and time read zero, where the unit's limits do not; its blend arithmetic is fitted to one measured value a channel | `emulator.gpu2d-values` |
| The model's PMIC has zero in every rail register, so Linux rewrites rails at boot; a deck's PMIC holds real values | `emulator.pmic-values` |
