# Parity with the board

How far the emulator's machine stands for the XDJ-XZ, part by part. The aim is a machine
on which the release kernel, the deck's own device tree and the release root image run
unchanged, so that every path that touches a device is exercised before a unit is. This
document is the measure of that: every part on the board, what the SoC sees of it, what
the machine has in its place, and the task that closes the difference.

The parts themselves (numbers, wiring, which assembly carries what) are in the board's
hardware reference (xzii's `docs/boards/xdj-xz/hardware.md`); the controls one by one are in
its panel inventory (xzii's `docs/boards/xdj-xz/panel-inventory.csv`). Neither is repeated
here. What the machine's models do in detail is in the [emulator spec](README.md).

## The scale

Every row has one level. A row moves up only on the evidence its level names.

| Level | Means | Evidence it takes |
|---|---|---|
| **unit** | the model's behaviour has been compared with data read off a unit, and agrees | the comparison, repeatable, named in the row |
| **documents** | modelled from the part's datasheet, the SoC's reference manual or the vendor's source, and driven by the kernel's own driver with nothing replaced | the host test or check case that drives it; the documents it was built from |
| **QEMU** | the model that ships with QEMU's i.MX6; the kernel's own driver binds to it | the `bound` case |
| **stand-in** | a device the deck does not have does the job, through another driver | none: a stand-in proves nothing about the deck's driver |
| **absent** | nothing is there: the node is off in the emulator's tree, or its driver fails to bind | |
| **beyond** | the part is on the far side of something the SoC talks to, and the SoC never addresses it. Parity is a question about the nearer part | |
| **unused** | on the board, and neither the stock software's path to it nor ours is in use | |

Two rules follow from the design guide (xzii's `docs/design/design-guide.md`, development):
a path counts as exercised only at **documents** or above, and whatever is below that is
**unverified** on a deck until a unit shows it.

## What keeps this true

| Mechanism | Holds |
|---|---|
| The `bound` case of the [check](README.md#toolsemucheckpy-the-check) | every device the emulator's tree enables has a driver bound, except those it lists with a reason and a task. A block that gains a model must leave that list, or the case fails |
| xz-linux's `arch/arm/boot/dts/nxp/imx/imx6q-xdj-xz-emu.dts` | the whole difference between the deck's tree and the machine's: every node it turns off or adds is a row below at **stand-in** or **absent** |
| xz-linux's `arch/arm/configs/xz-utility.config`, the emulator section | every driver the utility kernel has only for a stand-in. It is empty when no row is a stand-in (`emulator.release-pair`) |
| The models' counters | a model refuses and counts what it does not implement; the check asserts the counts, so a driver that starts using more of a block than the model has is seen |

## The SoC

| Part | What our software uses | In the machine | Level | Difference | Task |
|---|---|---|---|---|---|
| Four Cortex-A9, GIC, timers, clock and reset controllers, SNVS | everything | QEMU | QEMU | no timing means anything; a read of the GIC from the monitor or a debugger sees CPU 0's banked registers (`patches/0009`: QEMU dereferenced a null CPU and ended); clock rates are not checked, but for one: each processor's private timer, the kernel's tick and timer events, counts at half the ARM clock as the clock controller's registers give it (`patches/0004`; QEMU's counts at a fixed 100 MHz, a fifth of what the kernel loads counts for at 996 MHz). The clock controller's PLL registers are QEMU's: plain storage with the lock bit set once at reset, so a PLL reads locked at once and while powered down. SNVS is QEMU's (`hw/misc/imx7_snvs.c`): only the low-power control word and the real-time counter exist. The counter runs at the part's rate whether or not it is enabled (control bit 0), takes a write at any time, and starts about 15 hours after 1970, not at the host's date; the control word is cleared by every reset, where the unit kept bit 0 from one boot to the next; everything else reads zero | |
| DDR3, 1 GB | memory | QEMU RAM | QEMU | no training, no timing | |
| UART1, the console | the kernel's console | QEMU | QEMU | none seen. QEMU's model marks the 32nd character of a full receive FIFO as an overrun, as the SoC's UART does, and a driver drops that character: a line typed before the guest reads its console loses characters to it (seen with the stock kernel, 2026-11-16; the stock-boot probe types only after the prompt) | |
| GPIO banks | chip selects, ready and request lines, the twelve key LEDs, resets | QEMU | QEMU | pad settings are not modelled, so a wrong pad is not caught here (xz-linux's `arch/arm/boot/dts/nxp/imx/pads.py` checks them without booting) | |
| ECSPI2 to ECSPI5 | the five panel buses | QEMU | QEMU | none seen: the buses run by interrupt, without SDMA, as on the deck (kernel spec (xzii's `docs/components/kernel/README.md`)) | |
| I2C1 to I2C3 | the PMIC, the touch controller | QEMU | QEMU | read as GPIOs, the three data lines are high at rest as the board's pull-ups hold them (`machine/pullup.c`); the clock lines are not driven | |
| APBH DMA, GPMI, BCH | NAND | ours | unit | the controller's own busy time-out is not modelled, which lets a driver's abandoned DMA chain outlive its buffer (`emulator.gpmi-busy-timeout`). Raw pages read off the unit decode to the captures and encode back to the unit's cells ([the unit's NAND](../reference/nand/unit.md#against-the-units-raw-pages)) | |
| 2D graphics core (GC320) | everything drawn | ours: executes the program's streams | unit | model, revision and feature words are the unit's, as the kernel's etnaviv driver reads them there; the probe's six cases (fill, copy, blend) leave the same picture on the unit's core and on the stand-in, digest for digest (the probe (xzii's `docs/components/deck/spec/display.md`, the probe)). Limits, date and time read zero, where the unit's limits do not; the blend's arithmetic is fitted to one value a channel; no other operation is modelled | `emulator.gpu2d-values` |
| 3D graphics core (GC2000) | text, sprites and waveforms are drawn by it | ours: executes the program's 3D streams (`emulator/machine/gc3d.c`) | documents | model, revision, feature words and the limits the limit registers decode to are the unit's, as the kernel's etnaviv driver reads them there; date and time read zero. It executes the subset the program's encoder emits (the resolve engine's clear and copy, triangles from one vertex stream, shaders of NOP, MOV, ADD, MUL and TEXLD, one linear texture nearest or bilinear, source-alpha blending, a 32-bit target) and refuses and counts anything else. The front end runs on a thread of its own, without QEMU's big lock, so a submit draws beside the processors and the main loop as the unit's core does; its time is the host's, not the core's. `gfx-probe --3d`'s five cases pass on the stand-in as on the unit (`gpu3d` case), by the probe's own judgement of each pixel within 2 a channel, not digest for digest. Its layout of a drawn target is its own, not the core's; nothing but its resolve engine reads one. No timing | |
| Vector graphics core (GC355) | nothing of ours; the stock kernel's graphics driver starts it and waits for it | ours: answers its identity, clock control and idle as the other two cores do, and its own front end as far as the stock driver's start uses it (state loads taken, the event state and END raising the interrupt they name); no vector drawing | documents | model, revision and feature words are the unit's, as the kernel's etnaviv driver reads them there. The front end's two commands are read from the vendor's driver source and from the buffer the stock kernel gave it on the machine. The node is off in the emulator's tree, so the kernel's etnaviv driver does not probe it there; on the unit it binds it and ignores it | |
| Video codec, HDMI, PCIe, SATA, the second IPU | nothing | off | unused | | |
| IPU1 and the LVDS bridge (LDB) | the panel's scan-out and its vblank | ours (`machine/ipu.c`): IPU1's registers, its two resets, channel 23's end of frame every 16.24 ms as the kernel's vblank, a display plane's page flip, and the picture: what channel 23 scans out, read by a screen dump (`screendump`, device `ipu1`); the pad controller's GPR0 to GPR13, where the bridge's channel modes are, held as written. The kernel's own driver binds and draws on it, from a loader's hand-over and from cold | documents | built from the two clients (the kernel's driver and loader B's sequence), not from the reference manual, except one measurement of the unit: a ready buffer is taken 0.48 ms after the frame's end, not with it (the unit's ready bit was still set at the kernel's flip event and cleared, with the current buffer changing, 474 to 485 us after the event's time; xz-linux's display session, 2026-12-05). Reset values are taken as zero; the picture is channel 23's alone, with no second plane or blending, and is shown whatever the bridge and backlight are set to; the frame's time is the panel's by a property, not read from the display interface's counters; a frame's end that is due when the guest next touches the unit takes effect at that access, before the access, so it falls inside a driver's register sequence (between its reading of the current buffer and its marking the next ready) far more often than on the unit, where it needs a real frame's end in those few microseconds (zlktr-xz's screen: 1 flip in 150 had its event before its buffer was taken); IPU2 has no model | `emulator.display` |
| PWM1 | the backlight | ours: its registers (`machine/pwm.c`): what a loader sets is what a kernel reads (enabled, period, sample), the software reset is over when asked, the sample FIFO reads empty | documents | no waveform and no time: a sample is in use at once and the counter reads zero; reset values beyond the period register's taken as zero. The backlight's level is `duty-permille` of `/machine/pwm1`; with the emulator's tree the node is off and the driver never binds | `emulator.backlight` |
| SSI1, SSI2, the audio mux, SDMA | two stereo deck streams out, one record pair in | ours (`machine/sound.c`): the SSIs' registers and FIFOs, the audio mux's routes, SDMA's registers and the effect of the two ROM scripts the driver uses, clocked by a far end at 44,100.4 frames a second of guest time; built to the kernel's contract (xz-linux, `xz/docs/audio/notes/ssi-model.md`) | documents | SDMA's processor is not run: only the SSIs' channels, by their ROM scripts' effect; the stock 3.0 kernel's SSI path uses the RAM scripts mcu_2_ssish and ssish_2_mcu from the firmware it loads, which the machine refuses (as it refuses the program-memory load), so the stock program's streams do not move; the SSI's status flags beyond underrun and overrun are not kept and its interrupt line never rises; the watermark's comparison, one request one burst and what `SSIEN` off resets are assumed; the emulator's trees leave the card off and the check plays into the loopback card until the trees change | `emulator.audio` |
| FEC (Ethernet) | the network | QEMU's, with three corrections of ours (`patches/0001`, `0003`, `0010`), however the machine starts: the loaders' TFTP and every kernel's network go through it; a kernel placed by `direct` brings it up itself (link at 100 Mbit full duplex, a DHCP lease, SSH; measured) | QEMU | no link changes; timestamps and PPS not qualified; a frame that comes while receiving is not active (RDAR clear) is dropped (`patches/0010`; QEMU held it and delivered it at the next RDAR write, which filled the stock 3.0 kernel's ring with frames from before its start and stalled its receive for good), and the receive FIFO, which on the part holds a little while the DMA waits, is not modelled (assumed: dropped at once) | `emulator.fec` |
| USB host controller and PHY | sticks | QEMU, with the TDI port speed field ours (`patches/0007`) | QEMU | none seen: the hub on it enumerates at high speed, as on the unit | |
| USB OTG controller, as a device | HID and MIDI to a computer | QEMU's is host-only | absent | no gadget function can run | `emulator.usb-device` |
| Watchdog | the supervisor's kick | QEMU | QEMU | the reset is shown: with the kicks stopped QEMU's model reset the machine 62 s after the last one, the kernel driver's default period of 60 s (the `watchdog` case). On the unit the watchdog's line reaches only a test point, so a reset there is the SoC's own as well; not tried on the unit | |
| Fuses (OCOTP) and the temperature sensor | thermal calibration; the SoC's identity | ours | documents | the lock, configuration and speed-grade words are the unit's; the calibration word and the die's temperature are made up, so the temperature read is no unit's; the alarm interrupt is not raised; no operation takes time | |
| Power domains (GPC) | the graphics cores' supply | ours | documents | the supply switches inside the request's write, with no ramp; nothing is reset when it comes back beyond what the graphics cores' stand-ins forget; interrupts are not routed through the masks | |
| USDHC3 | nothing: the board has no socket | off | unused | | |
| Boot ROM | loads U-Boot from the control blocks at the start of `boot`, and runs U-Boot's DDR plugin | the unit's own ROM image, run from the reset vector (`check.py --rom`) | unit | what the ROM touches that has no model answers zero: the crypto block, one HDMI register, the pad controller. The last ROM page could not be read off the unit and is zeros; nothing was seen to enter it. Secure boot is open on the unit, so no signature path is exercised | |
| The DDR controller (MMDC) | set up by U-Boot's plugin, before U-Boot | ours | documents | nothing is trained: every calibration succeeds at once and the delays stay as written | |
| The reset controller (SRC) | the boot mode U-Boot reads; resets | QEMU, with the unit's boot-mode words and the self-clearing bits laid over it | QEMU | the software resets of the graphics and video blocks reset nothing | |

## Chips on the board

| Part | What the SoC sees of it | In the machine | Level | Difference | Task |
|---|---|---|---|---|---|
| NAND, Macronix MX30LF2G18AC | the GPMI bus | ours: the chip's bus behaviour over a file of raw pages, with faults on demand | unit | the ONFI parameter page is the datasheet's, not read from the unit; busy times are the datasheet's or zero; the block-protection pin's level is assumed | `kernel.schematic-sheets` for the pin |
| PMIC, PF0100 | I2C2, and an interrupt line | ours: a register file that identifies itself, the interrupt idle | documents | rails read as zero and switch nothing; no interrupt events. The unit's whole register map is saved | `emulator.pmic-values` |
| Authentication IC, H337S3959 | I2C2 and a reset line | nothing at its address | unused | our software has no use for it; its address is unread | |
| Touch controller, TSC2007 | I2C3 at 0x48, the pen line on GPIO4_IO14 | ours: the chip's command byte, conversions and pen line, and the panel as two resistive plates touched at a point a test gives (`machine/tsc2007.c`) | documents | the Y plate's resistance, what X and Y read untouched (where the last touch left them), and the pen line's level while a command has it disabled are assumed; no noise, no settling, no chatter at a light touch; temperature and the auxiliary input convert to zero. What resistance a finger gives is not known from the unit. | `emulator.touch` |
| LVDS receiver BU90R104 and the 800x480 panel | the LVDS pairs; the panel's timing is in the tree | nothing: the picture is taken at the image processing unit | absent | the bridge's and the panel's own behaviour (a wrong lane mapping or timing would still show a picture here) | `emulator.display` |
| Backlight driver and its enable line | PWM1, one GPIO | off | absent | | `emulator.backlight` |
| Mixer DSP, D810 | two I2S links on which it drives both clocks, 44.1 kHz | the loopback card | stand-in | no clock master, no sample rate of its own, no record input with content | `emulator.audio` |
| The converters: AK4458, AK4384, two AK5386, two AK5358 | nothing: they are the DSP's | | beyond | | |
| The mixer's flash (W25Q16), the DSP's SDRAM, the jog boards' SDRAM and flash | nothing | | beyond | | |
| Ethernet switch, RTL8309M | RMII as a fixed 100 Mbit link; MDIO, over which the loaders write two registers and wait for port 0's link; a reset and an interrupt line | its registers on the controller's MDIO port, paged as Realtek's accessors use them (`machine/rtl8309.c`); the reset line; each port's cable set over the monitor (`link-0` to `link-7` on `/machine/rtl8309`) | documents | no data sheet: the paging is Realtek's accessor source; a port's status with its link is the unit's (0x7805, read by the stock kernel's generic PHY driver); port 0's identity is the unit's (0x001c, 0xc860, read under the stock image) and every port is given it (only port 0 was read); the unit's status read later under the running stock software was 0x782d (auto-negotiation able and complete), which the model does not give: it keeps the stock boot's 0x7805; the reader wrote nothing (read about 30 s after the stock program started, its network up), so the stock software or the link changed it, and how is not known; that a select showing no page the switch has shows each port's PHY page 0 is inferred from the unit's stock boot; the reset values (all zero), that a reset of the machine resets the switch, and that any low level on its reset line resets it, however short (the stock loader's pulse, between making the pin an output and setting it high, is a few instructions long), are assumed; no frames pass through it and the controller's link does not depend on what is written; no interrupt line | `emulator.fec` |
| USB-A hub, TUSB4020BI, and its two redrivers | the host port's first hub (`0451:8027`); reset lines; its release over I2C1 (0x44) | ours: the hub with the unit's own descriptors (high speed, two ports, multi-TT), held off the port from reset until the host clears cfgActive at 0x44 on I2C1 (`machine/tusb4020.c`, `tusb4020_dev.c`) | unit | the hub class descriptor (power switching, power-on-to-good time, removable ports) is assumed, not readable on the unit; its serial string is made up (the unit's identifies it); ID register writes do not change the descriptors; no over-current; a port change signals remote wakeup only as it happens, so a connect pending when the host arms remote wakeup and suspends the hub raises none (whether the part does is not known; our kernel never autosuspends it from xz-linux ebd59b5e); the reset lines and the redrivers have no model | |
| USB-B hub, TUSB4041 | the SoC is one of three devices behind it | | beyond | a computer sees the hub; the SoC does not | |
| USB Ethernet adapter, RTL8152B | nothing: it is the computer's, behind the USB-B hub | | beyond | | |
| The two USB-A ports' over-current lines | two GPIO inputs | QEMU's GPIO, never driven | QEMU | no over-current event is ever raised | `emulator.usb-port` |
| 24 MHz crystal, the 22.5792 MHz audio oscillator | clocks | | beyond | the audio clock reaches the SoC only as the DSP's bit clock | |

## The microcontrollers and what is behind them

The SoC reaches every control, light and jog display through five microcontrollers. To
the SoC each is an SPI peripheral with a ready or request line; what a control is, is a
field in a frame.

| Part | What the SoC sees of it | In the machine | Level | Difference | Task |
|---|---|---|---|---|---|
| ERP and PNL (two M16C/64A), MIXER (SH7269), the two jog display controllers (SH7269) | five SPI devices on four buses; ready lines on three, request lines on two | ours: `mixer` and the jogs a byte pipe from each bus to a socket, with its ready line; `power` and `panel`, which the driver polls, answer every transfer with a reply the test sets | documents | the wire is modelled: bytes, select, the ready and request lines. Nothing answers as a microcontroller does: the far end is a test's fixed frames. The frame lengths, the check and both directions are known from the unit's captures (panel protocol (xzii's `docs/boards/xdj-xz/panel-protocol.md`)) | `emulator.mcu-scripted`, then `emulator.mcu-models` |
| The ERP as power controller: standby, the supply, the SoC's reset, the common reset of the other four | the power switch in its reply; the last frame, after which it removes the supply; reset and power; two more lines (`CONT`, `WRITE`) | ours: the switch is a byte of the reply the test sets, and the machine is stopped when the last frame arrives with the switch off (`mcu.c`) | unit | the handshake is the unit's (hardware (xzii's `docs/boards/xdj-xz/hardware.md`, power reset and the power switch)). The comparison: the frame the driver sends at power-off is held to the captured one byte for byte in the link driver's tests (the kernel project's `xz/mculink/link.zig`), and the model acts on that frame in the `power_switch` case. Not modelled: its reset of the SoC when the switch goes on again, the common reset of the other four, a power-up order; a last frame with the switch on is ignored, which is a guess. The switch is read as the driver reads it, from a reply that passes the links' check: with no peer the reply is all zeros, which fails, and the supply stays | `emulator.power-controller` |
| The mixer controller's own link to PNL, its DSP host port, its USB device | nothing | | beyond | | |
| The deck boards' touch-strip controllers (SAM D20) | nothing: they report to a panel microcontroller | | beyond | their values are fields in a frame | |
| The controls: 97 buttons, 38 pots, 16 pads, 11 switches, 7 faders, 4 encoders, 2 rotary selectors, the jog wheels' sensors (183 inputs) | fields of the frames the microcontrollers send | none: a test puts bytes in a frame | absent | no control can be pressed or turned in the machine by name. Of the 378 inventory rows, 5 are validated against a capture and 349 are unmapped | `mculink.frame-layouts` for the fields; `emulator.mcu-models` to drive them |
| The lights and meters: 77 LEDs, 48 LED channels, 66 meter segments, 3 displays (194 outputs) | fields of the frames the SoC sends; twelve key LEDs are the SoC's own GPIO | the twelve GPIO LEDs: QEMU's GPIO, each lit and read by the `leds` case. The rest: bytes arrive at the socket and nothing decodes them | QEMU for the twelve; absent for the rest | | as above |
| The jog displays | messages to their controllers | bytes at the socket | absent | nothing draws or checks a jog display | `emulator.mcu-models` |

## Summary

Counted over the rows above that our software uses (those not **beyond** or **unused**):

| Level | Rows | Which |
|---|---|---|
| unit | 6 | the NAND controller path, the NAND chip, the 2D core, the boot ROM, the power controller's switch and last frame, the USB-A hub |
| documents | 12 | the PMIC, the five microcontrollers' wire, fuses and thermal, power domains, the memory controller, the 3D core, the vector core, the Ethernet switch's registers, the backlight's PWM, the sound path, the image processing unit, the touch controller |
| QEMU | 11 | the CPU and its companions, memory, the console, GPIO, the SPI and I2C controllers, the Ethernet controller, the USB host controller, the watchdog, the over-current lines, the reset controller |
| stand-in | 1 | the DSP |
| absent | 6 | the LVDS receiver and panel, the backlight's driver chip, the USB device port, the controls, the lights, the jog displays |

## Gaps

| Gap | Task |
|---|---|
| The levels are assigned by hand in this document. The board described once as data (`build.board-data`) is where they should come from, with a check that every node of the deck's tree has a row | `emulator.parity-check` |
| No control can be operated in the machine: there is no model of a microcontroller, and most fields are unmapped | `mculink.frame-layouts`, `emulator.mcu-models` |
| Nothing here says how the machine's timing compares with a deck's, and nothing can: the machine runs at the host's speed | measurements are made on a unit |
| The stock software on the machine (the captured U-Boot and kernel) is a separate question from our software on it. The captured stock kernel now passes the graphics driver's start and reaches a shell from its initial RAM root (`tests/e2e/stock_boot/probe.py --only kernel`); characters typed at its console arrive damaged, and nothing boots it from NAND | `emulator.stock-boot` |
