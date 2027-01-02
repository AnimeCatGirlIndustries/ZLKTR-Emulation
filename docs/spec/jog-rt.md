# RT jog input and emulation

The inspected configuration selects the same RT image for both jogs.
The image targets the i.MX RT1050 family. Its display engines suggest
RT1052 ([NXP part comparison](https://www.nxp.com/docs/en/data-sheet/IMXRT1050CEC.pdf)).
The fitted part, board routing and oscillator remain unconfirmed. The
separate SH7269 implementation is outside this target. NORTi and Embedded
Wizard identifiers survive in the application. The kernel revision and
scheduling behavior remain unknown.

## AN500 smoke executable

The Cortex-M7 starts from vectors, copies initialized data, zeros BSS and
enters Zig with 4 KiB reserved for stack. The smoke program checks RAM and
CRC-16/X-25, runs ten samples and exits via semihosting. The single owner
reads one coherent 32-bit encoder value per sample. It drops bit zero,
truncates to 16 bits and retains direction on equality. Differences over
32768 reverse the unsigned ordering. Exactly 32768 follows that ordering.
The initial count and direction are zero for this experiment.

Normalized 24-byte replies use byte 6 bit 0 for inverted direction, byte 7
bit 0 for touch and big-endian halfwords at offsets 8 and 10 for count
and period in capture ticks. Timeout gives 0xffff. The executable constructs
only these four fields in six bytes. A sample has fixed storage and constant work, no
queue, allocation or I/O. Trace output runs outside the sampler. There is
no interrupt deadline or physical direction claim yet.

## AN500 comparison boundary

[QEMU AN500](https://www.qemu.org/docs/master/system/arm/mps2.html) supplies
the CPU and RAM. The runner checks an 8 MiB image by SHA-256 and compares
13 application and nine loader regions against independent saved digests.
It loads reconstructed code into a fresh stopped guest. For the stock
sampler at 0x1c5b8 only the ENC1 base literal at 0x1c640 changes. SRAM
stands in for upper position at +0x0e and held lower at +0x14. Each
synthetic pair is stable through both reads. After each call the stock count
and direction must match the Zig trace after undoing wire inversion.
This checks both wraps, both half-range ties, equality and discarded bits.
This suite does not exercise hardware latching or the serializer.

The separate loader stages 8192 blocks before flash work. USER and SERVICE
preserve the loader and calibration. ALL includes the loader and preserves
the calibration range. The harness relocates staging and an application
SDRAM destination, substitutes loader callees and records flash requests.
Injected request failures can still yield 100 percent progress. This
cannot establish persistence, recovery or safe update behavior.

## One-shot trial

The Python loader owns one volatile slot and an independent recovery image.
Nothing connects to a device. The trial slot is a host byte array, separate
from the stock image. Each program operation invalidates the pending trial,
checks length and vectors, erases the slot and copies up to 192 KiB in
256-byte pages. The expected SHA-256 is calculated from the submitted bytes.
It checks copy integrity only. Use trusted local builds.

Only successful readback creates a pending ticket. Reset consumes it
**before** checking the digest again and entering the guest. Without a
ticket the runner starts the recovery ELF in a fresh machine. Recovery must
emit its ready word and exit successfully. The host tests interrupt an
example at the erase, every page and the readback. The demo exercises post-verification
corruption, a forced one-instruction expiry, a Thumb fault and clean completion. Failure
of a custom guest still fails the command after recovery.

This is a reference policy. There is no physical flash driver, durable
metadata, persistent promotion, device watchdog or proof of power-loss
recovery. A host process killed mid-run loses all trial state. A future
device loader needs independent recovery, readback of protected ranges,
fault injection at each erase, page and metadata write, and a tested
rollback path before any installation.

### Demo ABI

The flat little-endian image starts at ITCM address zero with 16 core
vectors. The initial stack must be eight-byte aligned inside DTCM or at
its upper boundary, with 4 KiB below it. The Thumb reset entry must have
its first halfword inside the image after the vectors. The linker reserves
4 KiB above data. No semihosting or real debug port is needed.

| Synthetic register | 32-bit access |
|---|---|
| `0x50000000` | Read the next event. Zero ends the stream. Bit 4 marks an event. Bits 0 through 3 are PLAY, CUE, touch and port. Service both timer flags before advancing. |
| `0x50000004` | Write a log word. The host streams up to 128 words per run. Overflow fails the guest. |
| `0x50000008` | Write zero to exit successfully. Other values report a fault. |

The instruction budget is 100,000 per guest. The demo emits eight words
per event, encoder state, timer state and six little-endian words containing
the normalized reply. Logging is synchronous and confined to the emulator.

## Board link replay

The demo and stock comparison use a resolved normal header of 01 00 44 00.
The host compiles the same jog.c and mcu_check.c used by the board.
For each event it supplies only reply offsets 4 through 12 to jog_set_inputs.
It sends a 148-byte request with byte 0 set to 1, the CRC over bytes 0–143
stored high byte first at 144, and other bytes zero. Starting at the end of
the six-second startup hold, one exchange occurs per simulated millisecond.
Two extra exchanges drain the pipeline. Compare all 24 bytes for event N
with transfer N+2, including calibration, version, padding and CRC. The
test covers a single wheel and a fixed request. The C model sees resolved
inputs, so the comparison does not validate its own sensor sampling.

## RT stock comparison

Unicorn starts after ROM with 192 KiB ITCM, 320 KiB DTCM at 0x20000000,
8 MiB read-only FlexSPI at 0x60000000 and a synthetic 16 MiB SDRAM window
at 0x80000000. The SDRAM window covers the observed addresses. ROM, DCD,
PLL lock, memory training, caches, watchdogs and interrupt delivery are
not simulated. Outside the PxP probes, mapped register pages hold values without device side
effects. Unmapped access or exhaustion of a stage's instruction budget
fails execution.

1. Read the resident vector address from the IVT. Enter the original reset
   handler at 0x60002408. GPIO1 bit 18 high or a missing application marker
   selects the loader. Otherwise the resident stub selects the application's
   own stack and reset at 0x60022408. Only the missing-marker case edits a
   private in-memory copy. Check the FlexRAM configuration and all nine
   loader or 13 application region hashes at the ITCM entry (0x828).
2. Continue normal startup through the kernel initialization call, stopping
   at 0x1d02a. Check core vector relocation. Call QTMR1 setup (0x1d704)
   separately, skipping board pin and clock setup. Check channel compares,
   control bits and the IRQ priority record. No scheduling claim follows.
3. Inject stable ENC1 pairs and QTMR1 register snapshots at their linked
   addresses. Invoke the stock sampler and timer service directly. Compare
   direction, count, armed, valid, period, acknowledged flags and timeout
   counter reset with the demo contract. A capture wins over a simultaneously
   pending compare. An overlong capture leaves the timer armed. A timeout
   disarms it. The four final events advance a synthetic tick counter to the
   compare boundary and reverse direction. See the [host protocol](https://github.com/AnimeCatGirlIndustries/ZLKTR-Linux/blob/856fd98868ac24743645e8b9df495ab2e69c152e/xz/docs/mculink/spec/jog.md)
   for physical timing evidence.
4. Supply synthetic debounced keys, touch, port state and a fixed resolved
   header. Provide an empty buffer after allocation at 0x1c1f0, stop before
   queue submission at 0x1c288 and run the sender CRC at 0x1c33e through
   the store before 0x1c34a. Compare every byte of 16 normal replies.
   Pool ownership, queues, header negotiation and SPI remain outside the test.

## Graphics in simulated SDRAM

The `rt-stock` check uses the application startup output after checking its
hash. It keeps the flash mapping read-only. The 842,623 bytes beginning at
0x80000000 contain 136 named bitmap resources with 216 frames. Ten resources
have more than one frame. They include digits, tempo characters and cue
symbols. These compiled assets are separate from the host's 0x33 JPEG artwork.

| Offset in bitmap descriptor | Meaning in this image |
|---|---|
| 0, 4 | Little-endian tag 0x626d7064 and format word 1 |
| 8, 12, 20 | Width, height and frame count |
| 28 | Table of 24-byte records immediately before the descriptor. Word at +16 in each is the byte offset from the first frame. |
| 32, 36, 40 | Two pointers to the first frame and the end of the packed allocation |
| 48 | Resource name pointer. Frame data starts at descriptor +52. |

Frames use LSB-first LZW with clear 256, end 257 and 9 to 12 bit codes.
Each starts on a word boundary. The allocation ends in one extra zero
word for lookahead. The host must reproduce every allocation byte including
padding. The stock Thumb routine at 0x800bbdce must produce the same four
bytes per pixel within two 16-byte guards. The runner makes the GUI code
pages executable, supplies a cached dictionary at 0x80800000 instead of
starting the heap, and uses contiguous output at 0x80900000. It bounds
each call to 5,000 instructions plus 80 per decoded byte.

### Logo experiment

The literal at 0x800c9d18 leads through a resource link to the Pioneer DJ
descriptor at 0x800060a0. The stock placement block starting at 0x800c9ad8
produces (78,108) to (242,132), exclusive. Its image dimensions come from
a synthetic widget at 0x80a00000 populated from the descriptor. The harness
starts after the bitmap setter with an empty rectangle and stops before
the view update. It does not select a startup mode.

The replacement occupies the same 1,988-byte slot at 0x800060d4. It changes
the size, clears the first four frame metadata words and uses a generated
96 by 96 opaque yellow-on-black bitmap. The meaning of those metadata
words is still open. Two live register arguments supply x=112 and y=72
in place of the fixed stock coordinates. The guest must decode the fixture
and return the centered rectangle. The runner restores and compares the
entire initialized SDRAM region before exporting any preview. Scratch and
register state are discarded with the guest. The PNG places those verified
pixels as RGBA on a black 320 by 240 host canvas. Colour order, clipping,
alpha blending, display rotation and physical LCD timing remain unverified.

Do not copy the packed frame into the update file. Startup uses a separate
literal/backreference stream and later copies refer back into this slot.
A future repacker must boot a disposable image and compare every region
outside an explicit change list before delivery work.

### PxP register replay

The post-ROM reset helper stops at ITCM entry. The stock check then verifies
the reference region hashes before any probes. The graphics check invokes
the original fill and blit drivers with synthetic arguments on a scratch
stack at 0x20007000. It checks the ordered word writes to 0x402b4000
and calls the completion handler twice, once per operation.

| Thumb interval, exclusive end | Observed behavior |
| --- | --- |
| 19732–19752 and 19756–197b0 | Disable both surfaces and submit a 320 by 240 black fill |
| 197c2–197ee and 197f2–198f4 | Disable process surface, configure opaque alpha surface and submit a rectangle |
| 199dc–199f6 | Read STAT bit 0 and acknowledge through STAT_CLR |

The runner skips semaphore acquisition at each gap, stops before the
wait and semaphore release, and restores CPU registers between probes.
Each interval has a 5,000 instruction budget. The model completes on
CTRL_SET start. The runner invokes the handler directly with status
pending. There is no interrupt delivery, scheduler or timing model.

RT1050 reference manual revision 4 chapter 36 defines output format 14
as RGB565 and alpha format 0 as ARGB8888. The driver writes inclusive
output limits (width minus one, height minus one) and alpha limits
(width, height). Only that full coverage case is modeled. The harness
assumes RGBA bytes, stages opaque BGRA at 0x80b00000 and supplies a
destination at the rectangle origin in a guarded frame at 0x80c00000.
Both pitches are 16-bit byte counts. A separate host calculation checks every little-endian
pixel and both guards. These formats are test inputs. Capturing the GUI's
own submit arguments is still required to establish the scanout format.

### Remaining parity checks

| Boundary | Evidence needed |
| --- | --- |
| Startup to GUI | Run scheduled tasks through the first selected resource, setter and actual DMA submission |
| PxP | Replay observed pitches, alpha and channel order, then test clipping, scaling, rotation, cache visibility and IRQ latency |
| eLCDIF at 0x402b8000 | Observe framebuffer addresses, switches, orientation and VSYNC against the same cold start on the unit |
| Input and link | Correlate encoder edges, QTMR latches, reply bytes and bus timing under load |
| Delivery | Independently qualify recovery boot, interruption and readback before any physical trial |

## Next checks

Trace startup beyond 0x1d02a through pin and clock setup, replace passive
register pages with measured side effects, then require a scheduled tick
and the first ready handshake. Verify continuous encoder and capture edges
under interrupt latency before drawing timing conclusions. For graphics, exercise
the original bitmap setter, resource selection and compositor. Compare the
first stable framebuffer against a stock cold-start observation with display
mode and track state recorded. The host logo flag alone cannot establish
which graphic is visible at power-on.
