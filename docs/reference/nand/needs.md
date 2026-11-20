# NAND sources: what each client needs of the model

The three programs that drive the NAND models and what each asks of the hardware. The
detail, with references into the sources, is in [this directory's README](README.md); this
is the digest.

## The three clients

| | Stock U-Boot 2009.08 | Stock Linux 3.0.101 | Mainline 7.3.4 (ours) |
|---|---|---|---|
| Driver | `gpmi_nfc_hal.c`, `gpmi_nfc_mil.c`, `apbh_dma.c` | `drivers/mtd/nand/gpmi-nand/` (the older `gpmi-nfc/` is in the tree and not built), `mxs-dma.c` | `raw/gpmi-nand/`, `mxs-dma.c` |
| DMA completion | polled: `CTRL1` bit 0, at most 10,000 reads; no interrupt handler exists | interrupt, then a tasklet; 1 s time-out | interrupt; 1 s time-out |
| BCH completion | polled: `BCH_CTRL` bit 0, at most 10,000 reads | BCH interrupt, enabled once and left on, also after an encode | BCH interrupt on reads only, enabled and cleared around each; none on writes |
| Ready/busy | `GPMI_STAT` bit 24 read by the CPU | `GPMI_STAT` bit 24 read by the CPU; never the descriptor's wait-for-ready flag | never reads `STAT`: wait-for-ready descriptors only |
| Chains | one per step; the channel is reset after every chain | one per command group, and one per ID or status byte | one per whole operation, up to seven descriptors |
| PIO words per descriptor | 0, 1, 3, 4, 6 | 2 on plain data, more with ECC | 3 or 6 |
| Reads `APBH_VERSION` | no | yes: the major must be 3 or more, or it uses i.MX23 register offsets | no |
| Channel reset | `CHANNEL_CTRL` bit 16 | the same, no read first | reads the channel's `DEBUG1` first and waits while its low nibble is 8 |
| BCH layout | written once: `FLASH0LAYOUT0 = 0x030A2080`, `FLASH0LAYOUT1 = 0x08402080` | written once after the reset; page size 2112 | rewritten before every operation; page size 2110; also part-page layouts with 0 to 2 extra blocks and no metadata, starting mid-page |
| ECC write transfer count in `CTRL0` | 0 | 0 | 2110 |
| Chip selects probed | 0 | 0 | 0 and 1 |
| Identification | reset, read ID, ONFI probe (`90 20`) | ONFI probe first, then the ID's own geometry bytes | ONFI, then JEDEC (`90 40`), then the ID bytes |
| Page reads | the chip's sequential cache read (`31`, `3F`) for any multi-page read: the environment and the kernel | page read | page read; cache read too if the parameter page offers it |
| Bad blocks | table in RAM; reads byte 2048 of the first page of all 2048 blocks at every boot | table in RAM; first page of each block | table in RAM; first and second page |
| Writes at boot | **yes, conditionally** (below) | none | none |

All three compute the same layout for this chip, the one the unit's boot control block
states: 10 metadata bytes, four 512-byte blocks, strength 8, GF 13, the mark at byte 1999.

## When stock U-Boot writes to the chip

Pioneer DJ's `set_default_env()` calls `saveenv()`. If no block in the environment's
megabyte reads back with a return of exactly 0 and a valid CRC, U-Boot erases eight blocks
and programs 64 pages with the default environment, at boot, unasked. A page that needed
seven or more corrected bits counts as a failed read there. On the model this is a fault
case to provoke on purpose; on a deck it is a reason the environment partition's health
matters.

## What the reference manual settles, and does not

| Settled | |
|---|---|
| Register maps and reset values of all three blocks; `APBH_VERSION` `0x03010000`, `GPMI_VERSION` `0x05010000`, `BCH_VERSION` `0x01000000` | chapters 14, 29, 17 |
| Per-channel registers from `0x100`, `0x70` apart; sixteen sets defined, four channels real on this SoC, all for NAND | table 14-2 |
| After soft reset is set the clock-gate bit reads 1; the reset sequences poll it | 17.5, 29.5 |
| The interrupts: shared peripheral interrupts 13 (DMA), 15 (BCH), 16 (GPMI time-out) | table 3-1 |

| Open | Answered by |
|---|---|
| The direction of the DMA's sense command is stated both ways | no client uses it; the model refuses and counts it |
| How parity is packed between blocks on flash | the three drivers' de-interleaving code, then a raw page from the unit |
| What a channel reset and a soft reset do to each register and the semaphore | the drivers only need the channel usable afterwards and the semaphore at 0 |
| How a part-page erased-threshold applies | `BCH_MODE.ERASE_THRESHOLD` exists; no client writes it |

## What the chip's documents settle, and do not

| Settled | |
|---|---|
| ID `C2 DA 90 95 06`; ONFI signature at address `20h`; a parameter page table with the model string and geometry | datasheet, read ID and table 7 |
| No ECC inside the chip; it asks for 4 bits per 528 bytes | datasheet |
| A factory bad block has `00h` in the first spare byte of its first and second page | datasheet 9-1 |
| Sequential cache read and its end command exist on this part | datasheet command table |

| Open | Answered by |
|---|---|
| The parameter page's CRC value: the datasheet says "set at test" and ONFI's byte order is ambiguous (`EAA8h` or `74D7h` by the two readings) | a parameter page read on the unit |
| How many parameter page copies and what follows; bytes after the fifth ID byte | the same read |
| Status at power-up; what an undefined opcode does; out-of-order or over-limit programming | undocumented: the model refuses and counts |

## What the models do because of it

| The models | Because |
|---|---|
| The chip model has sequential cache read (`31`, `3F`, each followed by two address bytes it must tolerate) from the start | stock U-Boot loads the environment and the kernel with it |
| A chain runs to its end inside the register write that starts it; nothing is deferred to a timer | U-Boot polls by read count, not time |
| Interrupt lines are driven but nothing may depend on their being taken | U-Boot has no handler; Linux has |
| Ready is both `GPMI_STAT` bit 24 and the descriptor's wait-for-ready | two clients use one, the third the other |
| BCH works from the layout registers in force at each operation, from the chip's current column, with any block count and a zero metadata size | mainline's part-page reads |
| BCH raises its completion bit after an encode as well as a decode | stock Linux waits for it |
| The length of an ECC transfer comes from the layout, not from `CTRL0`'s count or a constant | 0, 2110 and 2112 all occur |
| Chip select 1 is empty and answers nothing | mainline probes it, and a second chip answering the ID would be registered |
| `APBH_VERSION` reads as the manual gives it | stock Linux picks its register offsets by it |
| The chip answers the ONFI probe with a valid parameter page, and offers in it only what the model implements | all three probe; what mainline uses follows from the page |
| The clock controller's NAND fields are writable and read back | U-Boot divides by the clock it reads back on every chip select |
| A fault case: an environment page with seven corrected bits, and a blank environment, each followed by a boot and a look at what was written | the conditional write above |
