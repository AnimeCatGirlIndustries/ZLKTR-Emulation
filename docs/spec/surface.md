# XDJ-XZ surface integration

The board owns the hardware clock. A viewer may lose updates without
delaying an SPI transfer or touching the audio path. The first integration
is a bounded observer. It sends no replies and drives no controller.
See the [command contract](../interface.md#surface-monitor).

## What connects where

| Owner and component | Present path | Next boundary to model |
| --- | --- | --- |
| i.MX6 Quad, Cortex-A9 ×4 | Board QEMU, Linux and deck program. Twelve key LEDs on GPIO. | Read GPIO levels and the IPU frame at one virtual timestamp |
| ERP, Renesas M16C/64A | ECSPI4 CS0. Power, mute, reset and two deck light blocks in erp.c | Standby rail, key grid, LED current and multiplex timing |
| PNL, second M16C/64A | ECSPI4 CS1, update echo in pnl.c. The mixer is master of a separate PNL CS2 bus. | Scan keys, pots and encoder, and drive two LED shift chains plus direct pins |
| MIXER, Renesas SH7269 | ECSPI5 and mxr.c. Startup, control records and standby. W25Q16 flash is external. | Execute tasks, model flash, DSP boot and host port, CS2 traffic and USB audio/MIDI |
| D810 mixer DSP | The board's sound.c models two I²S clocks and a record mix. Monitor follows reset from the mixer. | Identify the exact silicon and ISA, model SDRAM, parameter mailbox, levels, FX and routing |
| ADC and DAC | Two AK5386, two AK5358, AK4458 and AK4384. Analog inputs, attenuators and output paths are unavailable. | Map gain, clock and mute domains independently of digital mixing |
| XPAD | Four bytes each way under PNL. Its three lights come from the mixer. | Confirm controller part, handshake and touch coordinates |
| Left and right i.MX RT1050 family | ECSPI3 and ECSPI2 respectively. Two jog.c instances. [RT probes](jog-rt.md) run separately. | Confirm fitted part, run two M7s with separate flash, RAM, timer, encoder, IRQ, PxP and LCD scanout |
| Main screen, touch and storage | Existing board models, [parity](parity.md) | Timeline endpoints for panel pixels, touch, card/USB, network and NAND events |

D810 is the board and codec name. Do not infer an instruction set from it.
The assignment of LEDs is distributed. There is no single SoC command for
the entire surface. The mixer controls its panel over a link invisible to
the i.MX6. The SoC's 20-byte panel port cannot set the meters.

## Vector faceplate

The offline SVG is drawn in schematic units from the XDJ-XZ top view
(DRI1625-B, page 29). The seven regions group controls by location.
They are not PCB boundaries. Both decks have pitch on the right.
PLAY, CUE, loop IN/OUT, ring and LCD level come from the jog link.
ERP drives deck keys, pad modes, pads and USB STOP. Both USB sockets
and REC/WAKE sit above the right deck. GPIO drives the browse section.
LINK is the physical caption for the source called MIDI in the host.
GPIO 114 blinks in grid adjust and list jump. Its exact lamp is unknown,
so the selector area has a provisional 114 ? indicator.

The physical faders and CUE keys run **3, 1, 2, 4** left to right.
Assign CS2 meter words 0–3 to logical channels 1–4 and words 4–5 to
master L/R provisionally. The master meters are horizontal. Bit zero
is drawn at the bottom or left. Compare isolated channel levels and
a walking segment against a deck before treating this as measured.
The signal detail view retains wire order. Color FX positions use
SPACE, DUB ECHO, SWEEP above NOISE, CRUSH, FILTER.

Each of 162 SVG lights reads a snapshot path, optionally followed by
a colon and a zero-based bit. Dashed edges mark unavailable data.
The display outline reserves space for scanout. The jog centers show
backlight commands. Knobs and faders are static landmarks. Geometry,
color and illuminated area are approximate. No vendor artwork is used.

## What is verified

The observer compiles the board's ERP, panel, mixer and jog cores on the
host. Time is supplied by a timeline, a completed-transfer window or
the legacy 50 ms preset. Warm places ERP running, arms the mixer and
makes the jogs ready. Cold uses erp_power_up (first request deaf), the
6 s jog delay and 7 s mixer arm delay. Mixer exchanges can precede arm.
The cold origin aligns core reset calls synthetically. Rail sequencing
and the relative boot offsets on a deck still need measurement.

At each timestamp advance ERP and mixer deadlines, apply inputs, clock
ERP, propagate ERP_WRITE, then clock panel, mixer, left and right jogs
in that order. Apply lamps and GPIO before snapshot. Use separate rows
for a different order. Mixer and jogs check ready before each atomic
exchange. Their default 50 µs busy interval is a model parameter (mixer
measured 13–81 µs, jog assumed). The cores also implement longer rearm
after a refusal. See mxr.h, jog.h and erp.h. Port sampling, transfer
duration, reset propagation, wake and IRQ delivery require the board.
The monitor does not reboot the peers when ERP takes the supply.

The board records repeated and refused requests before socket filtering
can lose them. A fixed circular buffer under QEMU's big lock costs one
bounded copy per completion with no waiting on readers. Only a QMP read
formats the window. That read uses host time and can slow the machine.
The first retained ordinal measures overwritten history. Requests and
post-transfer counts are observations. Rendered state derives from the
chosen start and stimuli. See [window semantics](../interface.md#completed-transfers).

Run `sh tests/models/run.sh events` and
`uv run --locked pytest -q tests/models/test_surface.py`. Tests cover
overflow, same-time order, both sides of ready and standby deadlines,
ERP_WRITE to panel, N+2 jog input isolation, deterministic replay and
set/hold/release for every stub. The machine-readable inventory is
`machine/surface/components.json`. Its parent denotes logical ownership.
Probes let tests schedule unavailable signals. They implement no bus,
audio processing, pixel generation or analog transfer function.

The device headers and the Linux mculink power-controller, panel, mixer
and jog specs describe transfer length, CRC-16/X-25 and timing. The
firmware analysis gives the following display commands.

* ERP offsets 0 and 52 each start twelve RGB plus dim records. The first
  four are HOT CUE, BEAT LOOP, SLIP LOOP and BEAT JUMP. Pads 1–8 follow.
  Full counts are 30 except pad blue at 90. Saturate above full. Dim is
  a current flag. The viewer estimates 40% for dim and leaves pad blue
  unchanged, an inference. Logical color order outside the traced group
  and physical brightness need a unit comparison. The next scan can be
  about 11 ms later. Display the command immediately here.
* Per deck, byte 49 bits 0–7 select RELOOP, SLIP, REV, VINYL, MASTER,
  SYNC, MASTER TEMPO, TEMPO RESET. Byte 51 bit 0 selects USB STOP.
  Global 104 bit 0 selects REC/WAKE. Byte 105 bits 7–6 select 11 or 21
  scans of 21 for deck keys. USB source keys are GPIO.
* The jog core interprets header 6 bits 0–3, the ring enable and level
  at 7 and 5 and the LCD backlight. The circles show level, never artwork
  or measured wheel position. Transport key intensity is omitted.
* SH7269 builder 0x1c014314 supplies PNL consumer 0xc6e24. The mock
  enters **after** the internal link check, with just its 24 data bytes.
  Six big-endian words at 0–11 carry the low 11 segments each, including
  any held peak. See the provisional meter mapping above.
  Bytes 12–17 carry XPAD bits 0–2, MIC1 plus talkover, MIC2, beat FX
  and master clip, six color effects and five CUE lights. Frequency order
  is inferred. Byte 20 is test state, 21 bits 7–6 brightness and 23
  standby. No test sequence or local blinking is synthesized.
* The mixer's request byte 7 bits 5–4 reach panel byte 21 bits 7–6.
  The demo bridges those bits. Real CS2 is unobserved. Values 0–1 give
  11/21 duty, 2–3 full. The MIC input, clip and on pins are exempt.
  The display is a logical view before the eight-slot shift scan.

The archived cold start supplied a 30 s smoke check. Select the last
full-length outgoing transfer per link per 50 ms interval, reversing
each logged 32-bit word into wire order. ERP and panel each accepted
599 samples, mixer and each jog 600, with no CRC refusals. This checks
framing and replay, not light output or absence of losses between samples.
No private data is required by the automated tests.

## Development plan and acceptance gates

1. **Observer, implemented.** Use synthetic cases for full, dim, rejected
   frames and standby. Check all five links, side isolation and unavailable
   lamps. Compare with recorded requests. The viewer has no network runtime.
2. **Clock and event ownership, first window implemented.** Next capture
   an initial checkpoint, peripheral inputs and rail edges. Compare
   guest replies, counts and deadlines across identical counted runs
   with and without continuous monitor reads. Promote probes to typed
   component interfaces only against a reference trace.
3. **Panel differential tests.** Run each M16C independently. Existing
   instruction-level harnesses model chip select and scan interrupts.
   Reproduce DMA, UART and SI/O3–4 completion first. Compare all walking
   bits, 21 dim phases, direct pins and shifted words against firmware.
   A 20-byte echo cannot prove LED scan correctness.
4. **Mixer and DSP.** Feed a deterministic six-level source to the SH7269
   boundary. Require 2 s peak hold and 40 ms per falling segment before
   replacing segment mocks. Compare the actual CS2 frame, CUE toggles,
   effect timers and reset loss. Keep D810 DSP execution, converters and
   USB independently replaceable. Verify channels with isolated stimuli.
5. **Whole system.** Run both M7 instances to scheduled ready and exchange
   through the same clock. Compare N+2 replies, deck GPIO, main screen,
   LCD frame hashes, audio counters and panel outputs across cold boot,
   wake and faults. Review each divergence against an aligned bench trace
   before claiming physical parity. Run the deck suite with both the
   existing behavioral models and each replacement enabled separately.

The emulator owns observation and simulation. Firmware guests, packaging
and any future recovery-only flash tooling are separate. A successful
simulation grants no authority to write hardware.

## Guest acceptance check

A separate counted, warm QEMU machine (v20270101-1) with a Linux
mculink driver and a synthetic RAM init exercised all five sockets. To
repeat, mount devtmpfs **in the disposable guest**. Alternate two legal
ERP states with the first mode key red at 0 and 30 via MCULINK_IOC_ERP_SET.
Alternate two distinct panel echo requests. Keep the mixer start bit set,
left jog header bytes 4–7 at 02 42 03 81 and right at 02 21 04 81.
Supply valid checks. Sample while this runs. Require a nonzero accepted
count on every link, both 0 and 255 in the first rendered red channel,
jog triples [3,2,5] and [4,1,3], mixer running and CS2 lamps unavailable.
Do not assert a wall-clock sample count per link. A constant ERP or CS1
request can be invisible when the observer attaches after its first send.

For the virtual clock check, run the socket observer and read
`./surface --events DIR --json` concurrently on the same counted guest.
Check consecutive ordinals after wrap, nondecreasing timestamps and all
five links. Compare differences of per-link observed counters from the
second event onward to replay deltas. A warm synthetic guest produced
600 consecutive completions in about 114 ms of virtual time, with all
five links accepted and the socket observer still receiving both colors.
This is a single integration result. Neither the duration nor per-link
counts are fixtures.

## Jog LCD timing

Scope is the circular jog screen. The main IPU and audio path are
unchanged. The full board has no running RT display task. Use the
[offline experiment](../interface.md#jog-lcd-timing) to test when
commands would be available to an ideal frame-locked renderer.

The Linux mculink jog spec and the XZ sender in
`src/deck/links/jog_display.zig` agree on the local playhead path.
After the compiled core accepts a transfer, check the first 64-byte
record at 8, local deck at 12 and sequence at 10–11 (big endian).
Compare consecutive sequences across all first-record kinds. A new status
(kind 0x21) supplies the time at 23–26 when 21 bit 7 is set. Decode
seven minute bits, seconds and little-endian milliseconds. The XZ sender
writes eight minute bits. The model follows the kernel spec for the RT
reader. Tracks over 127 minutes need a separate check. Invalid or
empty clocks clear the value. Standby ends this display until reset.
The PC-control angle in the second record is a separate path.
The experiment uses elapsed playhead time only. It does not model
remaining-time conversion, test patterns or SLIP graphics.

Keep only the latest accepted status for each side. At deadline n,
first event time plus floor(n × 1,000,000,000 / Hz), consume all events
through that deadline in input order. Stop at the last input timestamp.
This assumes zero render lead and an arbitrary phase at the first event.
No interpolation, velocity extrapolation or FIFO. A repeated position with
a new sequence still refreshes command age. Transfer age excludes audio,
tracking, scheduling before the transfer, RT drawing and panel latency.

The XZ configuration uses 6480 counts and 1800 ms per turn. The view
truncates heard frames to whole ms. The experiment maps each ms to
0.2 degrees. One ms spans 3.6 counts. In the generated left sweep one
count per 10 ms produces 28 different times over the first second
including zero, even at 60 Hz. The right advances 10 ms per update.
This isolates encoding resolution. It bypasses the tracker and audio.
The 24-count resting-hand band applies after rest under touch. Changing
that band also changes audio behavior and needs a separate jitter test.

Next compare the same slow reversals across encoder, touch, heard frame,
status, RT render and eLCDIF buffer swap timestamps. Check VSYNC period
and a visible marker against the same clock before choosing a target.
At 60 Hz the total frame budget is about 16.67 ms. Test replacing pending
positions at render start and redrawing just the marker region before
changing transmitter rates. Preserve explicit jumps, cue resets and
direction changes. A display-only fractional phase would need a finer
source than the local wire clock.
