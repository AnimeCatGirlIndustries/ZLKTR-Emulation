# NAND and DMA qualification

## Purpose

Exercise the existing U-Boot and Linux drivers against emulated i.MX6 storage
hardware. NAND/DMA is a board-model implementation task, not a missing firmware
update for the controller. The utility image can reach SSH from RAM while this
path remains absent; those are different qualifications.

## Interfaces

| Part | Real hardware | Emulator responsibility |
|---|---|---|
| NAND chip | flash pages, OOB, erase blocks, identification and status | a backing image with matching command, address, page, erase and bad-block behaviour |
| GPMI | NAND bus controller | registers, command/address/data phases, ready/busy and reset |
| APBH DMA | executes descriptor chains in RAM and moves GPMI data | descriptor fetch, PIO words, transfers, semaphore, completion/error state and interrupts |
| BCH | NAND error correction and metadata layout | data/OOB layout, correction outcomes, uncorrectable errors and completion status |
| U-Boot/Linux drivers | program those hardware blocks | run their existing instructions against the model, with no debugger replacement of read/write operations |

The board boot reference (xzii's `docs/boards/xdj-xz/boot-and-storage.md`, nand layout)
owns the measured geometry and bad-block convention. The NAND part's identity
in the service manual still needs a live ID/ONFI cross-check; geometry alone
does not settle ECC layout or bad-block markers.

The vendor and mainline drivers are under `drivers/dma/mxs-dma.c` and
`drivers/mtd/nand/` (mainline `raw/gpmi-nand/`). Mainline submits descriptor chains
through `dmaengine_submit`/`dma_async_issue_pending` and waits independently for
DMA and BCH completions. A model that returns successful register reads without
moving data and raising the correct completion cannot qualify those drivers.

SDMA is a separate peripheral DMA engine, implemented by `imx-sdma.c`; its
driver can load firmware scripts. That is distinct from the APBH path used by
NAND. Loading SDMA firmware does not create GPMI, APBH or BCH hardware in QEMU.
The manufacturer's [i.MX6 data sheet](https://cache.nxp.com/docs/en/data-sheet/IMX6DQCPOPEC.pdf)
lists APBH-DMA as the NAND/BCH controller, and the
[Linux reference manual](https://community.nxp.com/pwmxy87654/attachments/pwmxy87654/imx-processors/223533/1/i.MX_6Dual6Quad_Linux_Reference_Manual.pdf)
describes its chained commands and GPMI channel assignments.

## Behaviour

Implement and qualify progressively:

1. Reset/clock/register behaviour, chip identification and geometry. Both the
   installed U-Boot and Linux must detect the same device without read-call substitution.
2. APBH descriptor execution and GPMI reads across page and erase-block boundaries,
   including interrupt completion, channel reset and reported errors.
3. BCH, OOB and the vendor's bad-block-marker swap against independent raw/OOB
   fixtures from the unit. A model reading data written by itself is insufficient.
4. Read the captured environment and kernel through that path; check the same
   CRCs/hashes as the physical captures and load the same stock kernel.
5. On disposable emulated NAND only, exercise erase/program semantics, bad blocks,
   ECC errors, timeouts and power loss at each environment-update boundary. Reset
   with the resulting bytes and observe the bootloader's actual selection.

Network boot additionally needs the FEC/switch path. Full stock userspace also
depends on its root/application partitions and remaining board devices. A passing
NAND read does not establish either of those.

## How it is checked

Keep register-level checks, driver reads and full boot tests separate. Expected
page/OOB data comes from independently captured fixtures with hashes and geometry,
not from the model's own writer. Run both the installed U-Boot and stock kernel,
then the replacement kernel, against the same chip model. Preserve failure logs
and written bytes so interrupted updates can be replayed.

The boot rehearsal (xzii's `docs/components/bench/spec/boot-rehearsal.md`) already checks command
sequencing by substituting hardware calls. Those tests remain useful, but do not
count as NAND/DMA qualification. The utility image (xzii's `docs/components/bench/spec/utility-image.md`)
provides an SSH environment for observing later driver tests.

## Gaps

| Gap | Task |
|---|---|
| GPMI/APBH/BCH and chip models, including fault injection | `emulator.nand` |
| Raw/OOB fixtures, live chip ID and ECC/bad-block layout | `bench.backup` |
| Real SoC Ethernet path in the emulator | `emulator.fec` |
| Full captured bootloader/kernel path and remaining stock GPU initialization | `emulator.stock-boot`, `emulator.stock-gpu-init` |
