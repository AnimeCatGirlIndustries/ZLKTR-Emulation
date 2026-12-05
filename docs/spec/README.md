# The machine: spec

## Purpose

Runs the deck's software without a deck, on a QEMU model of the XZ's main board, so that every
change is exercised before a unit sees it. One machine and one launcher; the checks are their
projects' (xz-uboot's `xzboot`, xzii, xzii-services), which call the launcher
([the interface](../interface.md): the command, the lease, the run directory, the monitor).

For correctness only. QEMU emulates the cores in software, so no timing means anything
for a Cortex-A9.

## How a machine starts

A deck starts one way: the SoC's boot ROM reads the loader from the NAND chip, and the loader
fetches or reads the kernel. `xz-emu boot` is that path and the only one that stands for a
deck: the unit's own ROM image at the reset vector, the NAND chip's cells from a file, four
processors, the board's Ethernet. Nothing is placed in memory for the guest.

| Start | What it skips | Still here because |
|---|---|---|
| `boot` | nothing | |
| `direct` | the ROM and the loader: QEMU places a kernel, a tree and a root and starts the kernel | xzii's check of the deck's program starts this way; it moves to `boot` through xz-uboot's `xzboot boot`, and `direct` goes then (`emulator.one-start`) |

Both put the network on the board's own Ethernet controller, on QEMU's user network: `boot`
restricted to its TFTP and DHCP, `direct` not (its guest reaches the host's loopback at
10.0.2.2). `boot` gives the entropy stand-in and the microcontroller sockets only with
`--deck`; `direct` always gives them. Neither has a stand-in for the display or for touch: the display is the SoC's own unit's
and touch the board's own controller.

## Interfaces

### The `xdj-xz` machine (`machine/`)

A board for QEMU 10.2.1, built by `xz-emu build` (`build_qemu.sh`) into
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
| PF0100 PMIC, I2C2 address 0x08 | answers the driver's identification; a 128-byte register file; inactive `INT_B` drives GPIO7_IO13 high after GPIO reset | no rail or interrupt event does anything; every other register resets to 0 |
| The five microcontrollers | SPI peripherals. `mixer` and the jogs: each a byte pipe to the chardev named `mcu-mixer`, `-jog-l`, `-jog-r`, asserting its ready line while bytes wait. `power` and `panel`, which the driver polls: each answers every select period with its present reply from the first byte, set by the far end writing a whole reply (36 and 20 bytes) to `mcu-power` or `mcu-panel`; of what the SoC sends, the far end gets each period's bytes only when they differ from the period before, the first period included (with the kernel's driver that is a period of zeros before the first frame written to the node); their request lines never move, as on the unit. A gated link's far end that never sends gets nothing, whatever is written to the node: the SoC sends a frame only in an exchange. A far end that writes its reply followed by zeros up to the transfer's length (96 bytes for the mixer, 148 for a jog) in one write has it taken as one frame per transfer (zlktr-xz's runner, as the far end of all five links). The power controller is not a stood reply but its firmware's behaviour (`erp.c`, [the interface](../interface.md#the-power-controller)): it builds its reply from the switch and the second key, accepts a frame only when its check passes, drives the audio outputs' mute line from the SoC's unmute request and power-off command with the firmware's timers, and removes the supply (a shutdown request; QEMU runs with `-no-shutdown`, so it waits, as a unit in standby, for a reset and a continue) | frames, checks, timing: whatever is on the far end of the socket owns them |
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
| The Ethernet switch (RTL8309M), on the Ethernet controller's management port | its registers at MDIO addresses 0 to 8, paged as Realtek's accessors use them; its reset on GPIO4_IO31; each port's cable, set over the monitor (`link-0` to `link-7` of `/machine/rtl8309`); the two registers the loaders write, readable there; each port's PHY page 0 as a 10/100 PHY shows it (status 0x7805 with the link, the unit's; an identity, the unit's 0x001c:0xc860), which the stock 3.0 kernel's FEC driver scans for | no frames pass through it and the controller's link does not depend on it; the reset values, the other ports' identity and the status after the stock software has run are assumed ([parity](parity.md)) |
| The first image processing unit (IPU1), at `0x02400000`, interrupts 6 and 5 | its registers, as a display that runs is told from one that does not: every register of the unit's blocks holds what was written; `IPU_MEM_RST`'s start bit reads clear at once; the reset controller's reset of the unit (`SCR` bit 3, which reads clear) puts every register back; interrupt status bits clear by writing ones; while a display interface and channel 23 are enabled, channel 23's end of frame is set every 16.24 ms and raises the unit's line when asked for. A display plane's ready buffer (channels 23 and 27) is taken 0.48 ms after a frame's end, in the blanking, as measured on the unit (a ready bit set before that instant is taken at it, one set after waits a frame), and `IPU_CHA_CUR_BUF` says which is scanned out, as the kernel's page flip reads it; `IPU_GPR` turns a one written to a ready register to clearing. The picture: what channel 23 scans out, by its parameter memory (the buffer's address, size, line length and pixel layout), is a QEMU display of the device, made the first time a display scans out and read from the guest's memory when looked at: `screendump` over the monitor with device `ipu1` gives it as a PPM, each eight-bit colour unchanged. The pad controller's GPR0 to GPR13 (`0x020e0000`) hold what is written | the frame's time is a property (`frame-ns`), not the display interface's counters; reset values taken as zero; the picture is channel 23's alone, in interleaved RGB of 16, 24 or 32 bits (anything else is no picture, counted): no second plane, no blending, no colour conversion, and it is shown whatever the display interface, the LVDS bridge and the backlight are set to. Properties `scanning`, `conf`, `cha-en` and `count-<name>` of `/machine/ipu1` |
| The first pulse-width modulator (PWM1), at `0x02080000`: the backlight | its registers: control, status, interrupt, sample, period; the software reset reads clear at once and resets them; a sample written is in use at once, so the FIFO reads empty; the status's event flags clear by ones. Properties `enabled`, `duty-permille`, `period`, `sample` and `count-<name>` of `/machine/pwm1` | no waveform, no time: the counter reads zero and is counted; PWM2 to PWM4 have no model |
| The touch controller, a TSC2007 on I2C3 at `0x48`, with its panel (`tsc2007.c`) | the chip's command byte: a measurement converts when written and is read as twelve bits in two bytes or eight in one; X and Y as the test gives them, Z1 and Z2 from the plates (the X plate 4005 ohms, the unit's) and the touch's resistance, so the kernel's driver computes that resistance back; the pen line, GPIO4_IO14, low while touched and the last command left it enabled. Property `touch` of `/machine/tsc2007`: `"X Y OHMS"` in the controller's raw values, or `"up"`; `count-<name>` | the Y plate's resistance, the readings with nothing touching and the pen line while disabled are assumed; no noise or settling; temperature and the auxiliary input convert to zero and are counted. A touch set takes effect at once, so one set between the driver's reading of one axis and the other is reported in two reports, one axis new and the other old, then both (seen by xzii's and zlktr-xz's touch cases); a release inside the driver's readings gives one report at the greatest pressure before the key goes up, which the circuit predicts and the unit has not been seen to do or not |
| The sound path: SSI1 and SSI2 (`0x02028000`, `0x0202c000`), the audio mux (`0x021d8000`), SDMA (`0x020ec000`, interrupt 2) | as the kernel's three drivers use them, to their contract (xz-linux, `xz/docs/audio/notes/ssi-model.md`): the SSIs' control registers held from the unit's probe-time values, FIFO 0 of each direction fifteen deep with its counts live, the request to SDMA while enabled with room for (or holding) eight words; the audio mux's ports held, and routing each SSI to its link; SDMA's registers, a channel's context loaded through channel 0 inside the write, a burst of 32 bytes a request between the current descriptor's buffer and the FIFO, a descriptor's word written before its interrupt bit, a channel stopping on a descriptor it does not own. The far end, the mixer DSP's two links: one clock of 44,100.4 frames a second of guest time (`rate-millihertz`), counted at every look and by a timer set to the frame an SSI next asks at; the record input is the decks' mix, each at half. For a test, `/machine/sound`: `clock-1`, `clock-2` hold and release a link's clock, `capture` sends everything the far end sees to the run directory's `sound` socket in records of 20 bytes (the frame on the one clock, 64 bits; kind; link; flags, 16 bits; two words: a frame sent with a flag for a missing word, a frame of the record input, a transmitter or receiver starting or stopping, a clock stopping or returning, records dropped), `frames`, `count-<name>` | SDMA's processor and every script but the two; the SSI's interrupt line (it never rises, as on the unit) and its status flags beyond underrun and overrun; the second FIFOs; a rate of the SoC's own (the SSI is clocked from outside). The transmit watermark's comparison (room for eight words) is the unit's, measured; assumed: one request one burst, `SSIEN` off leaving the FIFOs |
| The machine's resets | `resets` of `/machine`: 1 once started, one more for every reset after | |
| Entropy | eight virtio-mmio transports at `0x02300000`, 0x200 apart, on shared peripheral interrupts 100 to 103, 110, 111, 115, 116 | the IPU and LVDS, the vector graphics core, the SSIs and the audio mux, SDMA |

Each graphics core's stand-in counts what it does in read-only QOM properties of
`/machine/gpu2d` and `/machine/gpu3d`: `draws` (`DRAW_2D` commands on the 2D core,
`DRAW_PRIMITIVES` on the 3D core), `rects` (the 2D core's rectangles),
`events` (event interrupts raised; the driver ends every stream with one) and `errors`
(what it refused). With the cores in one card the kernel numbers the 3D core pipe 0 and
the 2D core pipe 1; a program finds each by its feature word.
With a chardev called `gpu2d` or `gpu3d` a core also writes one line per operation: `clear x0 y0 x1 y1
colour`, `blit x0 y0 x1 y1 from sx sy copy|blend`, `draw3d type start count N fragments`,
`resolve`, `event n`, `error <what>`. Each core's front end runs on a thread of its own, without QEMU's big lock; one that
waits looks at its `WAIT` again every millisecond of host time, because the driver adds work
by rewriting that command in memory.

A ready-gated microcontroller's bus device (`mixer`, the jogs), exactly (the polled two, `power` and `panel`, are as the table of models above says):

| Direction | Behaviour |
|---|---|
| Socket to SoC | bytes written to the socket are queued (up to 4096) and go out on MISO, one per byte the SoC clocks; with the queue empty MISO is 0x00 |
| SoC to socket | every MOSI byte is written to the socket, four at a time |
| Line | asserted (low) while bytes are queued |
| Chip select | none: these three are always selected. `power` and `panel` ignore the bus unless their GPIO select is low |
| No chardev of that name | the device answers zeros and never asserts its line |
| Reset | queue emptied; the line returns to idle after the SoC's GPIO block has reset |

The stand-ins need a device tree that declares them: the emulator variant of the deck's tree,
xz-linux's `arch/arm/boot/dts/nxp/imx/imx6q-xdj-xz-emu.dts`: the deck's tree with the unmodelled blocks disabled,
the ECSPIs' DMA channels removed, and the eight virtio transports declared. The display is
not one of them: the emulator's tree leaves the panel, the display subsystem, IPU1 and the
LVDS bridge on, and the kernel's own driver draws on the unit's model. Until the tree turns
the sound card on too, the sound card is the kernel's loopback card (`snd-aloop`).
So a kernel on this machine with a display runs on a tree that is not the deck's. That is the
largest difference left between the machine and a deck, and each stand-in replaced by a model
of the board's own block removes part of it (`emulator.release-pair`).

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
stock Linux 3.0 started that way is not yet qualified (`emulator.stock-boot`).
The [NAND/DMA contract](nand-dma.md) separates the hardware blocks, driver
behaviour and independent evidence required to qualify that storage path.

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

The throttle slows; it does not hold. Measured on build e412e597c3ca, the stick behind the hub,
1 MiB written in 64 KiB writes and synced: unthrottled 1.1 s; `bps-write` at 256 KiB/s 4.1 s
(the rate as set); `iops-write` at 1 a second 8.0 s; `bps-write` at 4 KiB/s, lifted 3 s in,
30.1 s: a request already waiting keeps the delay it was given when the limit is lifted, so a
stall is made by the rate chosen for the writes it falls on, not ended on demand. The guest saw
slow requests, no error and no reset; a single request held past the kernel's SCSI command
timeout (30 s for a USB disk) would be reset.

Read errors are QEMU's blkdebug, placed between the stick's `raw` node and its `file` node
(its rules are armed by the `read_aio` event the raw driver sends its child) and swapped in and
out with `blockdev-reopen` of the raw node's `file` while the stick is plugged. On this build an
EIO reaches the guest as ABORTED COMMAND (ASC 0x00, ASCQ 0x06), which the guest's disk driver
retries five times: one failed read in the guest costs six failing reads of the device
(measured on build 096b226d44b0: one rule, the guest's read succeeded; six, one I/O error;
twelve, two). Each guest read of up to 128 KiB is one device read. Through a mounted file system and its page cache the count differs: one
failed read of a file cost about seven device reads in zlktr-xz's runner (the readahead's
request, which is not retried, then the page's read and its five retries), and rules spread
over any read are mostly spent by readaheads, so a rule aimed at one sector (`sector`) is the
way to fail a chosen read. The guest's printk rate limit hides most of its I/O error lines.

### Two machines on one wire

The machine's network is QEMU's user network: a router of its own, with DHCP, for the one
guest. Two machines started with the same `--wire` socket keep their routers and share one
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
xz-emu build        # build/qemu/qemu-system-arm, and build/qemu/build.json
```

QEMU 10.2.1 with the machine, built on the host. It needs ninja, pkg-config, glib and
pixman (Homebrew: `ninja pkgconf glib pixman`). Its configure runs under the project's
Python, which the script names to it. Its trees live in the project, under the
main checkout's `.cache/qemu/` (ignored), which the checkout's worktrees share:

Tracked patches under `patches/` correct upstream devices before the
machine is compiled; the QEMU build stamp includes them. MAC traffic uses the
FEC MAC interrupt and timestamp events use its separate timer interrupt. The
upstream compatibility broadcast onto both lines caused an interrupt storm in
modern Linux's dedicated PPS handler. Older kernels requiring the ERR006687 GPIO
route still need an IOMUX model; timestamp/PPS timing is not qualified here. The
FEC's management port takes a board's peer in place of its built-in PHY: the
machine's is the Ethernet switch's registers (`machine/rtl8309.c`), which answer
at MDIO addresses 0 to 8; no frames pass through the switch. The
Cortex-A9's private timers take their clock, PERIPHCLK, from the board, which
reads it from the clock controller's registers as the kernel's clock driver does:
half the ARM clock, 498 MHz at 996 MHz. QEMU's count at a fixed 100 MHz, so a
kernel that loads counts for the real rate got every timer event 4.98 times
later than it asked: measured as sleeps of 23 ms taking 47 ms on an idle
processor, with wakes seconds late.

The ChipIdea host port reports the attached device's speed in its PORTSC bits 27:26, where the
kernel's EHCI driver reads it (`patches/0007`); QEMU's EHCI did not set them, and every device
on the port was taken for full speed. QEMU no longer makes up a hub for a bus's last free
port (`patches/0008`).

On macOS QEMU's timed waits are critical kqueue timers (`patches/0006`). The system puts an
ordinary timed wait off, by 25 to 40 ms for a process started as a build host's sessions are
(measured: a 5 ms `select` woke a median 25 to 37 ms late with processors idle; a kqueue
timer with `NOTE_CRITICAL`, 0.05 ms), and QEMU ran every one of its timers from such a wait:
each guest timer interrupt and each model's own. An idle guest's 23 ms sleeps took 27.3 ms
before the patch and 23.3 after; xzii's frames case, whose flips had been landing a frame
late three times in ten, went from 40 a second back to the panel's 61.6. A screen dump that
names a device no longer aborts QEMU when a text console stands before the device's own
(`patches/0005`); the Cortex-A9's private timers take their clock from the board
(`patches/0004`).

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
deck the controller's time-out would have ended the wait within milliseconds. Until the
time-out is modelled (`emulator.gpmi-busy-timeout`), a stuck chip is not released under
a running kernel: the machine is reset. Memory keeps its
contents over the reset a power cut causes, which it would not on a deck.

## Limits and budgets

| Limit | Value | From |
|---|---|---|
| Unix socket path | 104 bytes | the operating system |

## How it is checked

The launcher and the lease's use have tests (`uv run pytest`). The models written as cores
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
| `tests/models/mmdc_test.c` (5 tests) | registers keeping what is written; a configuration request acknowledged; each calibration, the forced measurement, the reset and the dummy accesses over when started, with no error; power-saving requests acknowledged; what is no register |
| `tests/models/bch_test.c` (10 tests) | the register window; the parity of eight blocks of different lengths and strengths against `tests/models/bch_vectors.h`, which is generated by `tests/models/bch_vectors.py` from the Python package `bchlib` (the Linux kernel's `lib/bch.c`), an implementation that is not ours; a page encoded and decoded in the deck's layout, with every part of it where the layout puts it, 2112 bytes long with two zero bytes at the end under the stock clients' layout and 2110 under mainline's; one to eight wrong bits in each block, in data and parity, corrected and counted; nine to fourteen reported uncorrectable with the block handed over as read; erased pages and the erased threshold; mainline's part-page layouts and a block with no code; every refusal |
| `tests/models/gc3d_test.c` (12 tests) | the 3D core's pipeline on the streams the deck's program emits |
| `tests/models/ipu_test.c` (9 tests) | a loader's display read back as the kernel's probe reads it; the memory reset and the unit's reset; status bits cleared by ones; channel 23's end of frame and the two lines; a page flip's buffer taken at the frame's end; the loader's picture from the words it writes (800 by 480, RGB565, at its address) and the kernel's XRGB8888 following its flips, pixel for pixel; formats that are no picture; what is no register |
| `tests/models/erp_test.c` (10 tests) | the power controller's firmware on the link: frames by their check, the mute line from the start, the unmute after the 10 s timer and its 2000 ms, the power-off command and its 310 ms, the switch's 100 s, the latch, the update fault, the supply back, the reply |
| `tests/models/mcu_check_test.c` (3 tests) | the links' check: the CRC's standard value; the power controller's two replies the kernel's driver took, passing; the all-zero reply, a wrong check and every one-bit change of a good reply, failing |
| `tests/models/mcu_frames_test.c` (8 tests) | a microcontroller's frames as the SoC's bus sees them: the unit's two failure ratios with the reply's length clocked, a reply taking effect at a frame's end, held away and let go, a selected one's frames, the capture |
| `tests/models/sound_test.c` (6 tests) | the sound path against its contract (xz-linux's `ssi-model.md`): the three drivers' probes leaving the unit's values; playback on both links with the first burst landed before the driver's look, the unit's register readings at every frame, the words out in order and a period's descriptor written before its interrupt bit; a late guest stalling a channel and restarting it; a held clock and a port pointed away moving nothing; capture beside playback; stop; what is refused |
| `tests/models/tsc2007_test.c` (6 tests) | the touch controller as the kernel's driver reads it: at rest; a touch's four readings with the pen line off and the resistance the driver computes from them, at six points and resistances; a harder press and a move; a release; twelve and eight bits, and a read with no command; what has no model |
| `tests/models/pwm_test.c` (5 tests) | the loader's backlight read back by the kernel, the kernel's own level, the software reset, the FIFO and the counter as the kernel looks at them, what is no register |
| `tests/models/wire_test.c` (3 tests) | which of a guest's frames go to its router, to the other machine or to both; the stream's frames in one piece, a byte at a time and cut at many places; lengths that are no frame |
| `tests/models/tusb4020_test.c` (5 tests) | the USB-A hub's SMBus side: held off its port from reset, released by the kernel driver's one write and only once, the SMBus reset reloading and holding it again, writes and reads running on, the fixed bits, the unread registers counted |
| `tests/models/usb_midi_test.c` (8 tests) | the USB MIDI device's two streams by the class definition's table and examples: channel messages, running status, real-time bytes through the middle of a message and of a system exclusive one, system common messages, a system exclusive message in threes with each of its ends, what is dropped and counted; the host's events as bytes for every code index; there and back |
| `tests/models/rtl8309_test.c` (6 tests) | the Ethernet switch's paging in Realtek's accessor sequences; the two registers the loaders write, other bits kept; the link the loaders wait for; what it does not hold, counted; the reset line and a reset of the board |

Each test was also run against the model with one deliberate fault at a time (79 faults
across the four cores, 30 of them in the fault code). 77 failed a test; the other two are
guards that repeat what a later step already decides, so removing them changes nothing a
test could see.

A machine as a whole is checked by its callers, through `xz-emu boot`: xz-uboot's suites (the
ROM, the loaders, their recovery paths, TFTP), and the kernel's and the program's cases.

Not covered: anything timed; the display pipeline, the vector graphics core, the audio links
and the Ethernet switch's frames of the real board. The 2D core's stand-in
shows that the program's streams pass the kernel's driver and mean what the stand-in takes
them to mean; that the real core means the same is settled on a deck.

## Decisions

| Decision | Because |
|---|---|
| One machine, the board's | the stack on the deck talks to the board's buses through the board's drivers; a generic virtual machine tests the program against stand-ins that the deck does not have |
| The board model is a QEMU source file built from a release, not a patch to an installed QEMU | QEMU has no plug-in interface for boards or bus devices |
| The gated bus devices are byte pipes, and the polled ones hold only a reply the test sets: none is a model of a microcontroller's firmware | the frame formats are mostly unknown; the far end of the socket can be a script today and a replay of captured traffic later, with no change to the model |
| virtio transports for entropy | the SoC's own random number generator has no model; the transports are declared only in the emulator's device tree. The display, NAND, sound, touch and the directly started kernel's network each had a stand-in of this kind until the machine got its own model of the block; each went in the change that moved its callers |
| The 2D core is a stand-in in the machine, bound by the real driver, and it executes the streams | the program draws with the 2D core and nothing else, so without one it does not start; behind the real driver the submit path, the relocations and the MMU are exercised as on the deck; executing the streams makes the picture the evidence, and refusing what it does not know keeps a wrong stream from passing |

## Gaps

| Gap | Task |
|---|---|
| Two ways to start a machine, of which one is a deck's; what a start attaches differs between them ([How a machine starts](#how-a-machine-starts)) | `emulator.one-start` |
| A kernel on the machine runs on the emulator's variant of the device tree: the deck's with the blocks that have no model yet turned off (the USB-A hub, the vector core, the VPU, the second image processing unit; the sound card until its key lands) and virtio stand-ins for entropy and `direct`'s network | `emulator.release-pair` |
| The sockets behind the buses are driven by fixed test frames; nothing behaves like a microcontroller. Real frames from the unit, both directions, all five links, are in xzii's capture archive and panel protocol reference: the scripted far end is to answer with those | `emulator.mcu-scripted`, `emulator.mcu-models` |
| Every other difference between the machine and the board | [parity with the board](parity.md) |
| The 2D core's stand-in has the unit's model, revision and feature words and blends as the unit's core does for the probe's cases; its limit registers and chip date and time are zero, unread on the unit; its blend arithmetic is fitted to one measured value a channel | `emulator.gpu2d-values` |
| The 3D core's stand-in executes no 3D state or draw; its limit registers are reconstructed from the limits the stock driver recorded, not read on the unit | `emulator.gpu3d`, `bench.gpu-stock-route` |
| No audio path on the board's own blocks: SSI, audio mux and SDMA have no QEMU models, so the sound card node is never bound | `emulator.audio` |
| The model's PMIC has zero in every rail register, so Linux rewrites rails at boot; a deck's PMIC holds real values | `emulator.pmic-values` |
