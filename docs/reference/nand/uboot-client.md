# Vendor U-Boot 2009.08 on i.MX6: how it drives GPMI / BCH / APBH-DMA

Source tree: `pioneerdj_xdj_xz/BUILD/u-boot-2009.08/` in the XDJ-XZ GPL release (`../xz-vault/vendor/pioneer-dj/xdj-xz/gpl-sources/pioneerdj_xdj_xz.tar.bz2`). Everything below is read from that code.
"Evaluated" values are arithmetic on the code's formulas for the known chip (2048+64, 64 pages/block, 2048 blocks).

File abbreviations used in references:

| Abbrev | File |
|---|---|
| HAL | `drivers/mtd/nand/gpmi_nfc_hal.c` |
| MIL | `drivers/mtd/nand/gpmi_nfc_mil.c` |
| GH | `drivers/mtd/nand/gpmi_nfc_gpmi.h` |
| BH | `drivers/mtd/nand/gpmi_nfc_bch.h` |
| DMA | `drivers/dma/apbh_dma.c` |
| DMAH | `include/asm-arm/apbh_dma.h` |
| NB | `drivers/mtd/nand/nand_base.c` |
| BBT | `drivers/mtd/nand/nand_bbt.c` |
| IDS | `drivers/mtd/nand/nand_ids.c` |
| UTIL | `drivers/mtd/nand/nand_util.c` |
| ENV | `common/env_nand.c` |
| ENVC | `common/env_common.c` |
| CFG | `include/configs/mx6q_sabresd.h` |
| BRD | `board/freescale/mx6q_sabresd/mx6q_sabresd.c` |
| CLK | `cpu/arm_cortexa8/mx6/generic.c` |
| MX6 | `include/asm-arm/arch-mx6/mx6.h` |

## 0. Build configuration that selects the code paths

| Symbol | Value / state | Where | Effect |
|---|---|---|---|
| `CONFIG_PDJ` | set on the compiler command line (`PLATFORM_CPPFLAGS`); tree default is `=2`, this build `=3` | `config.mk:45-52` | `>=3` only adds `CONFIG_PDJ_RMII_LANHUB` and 1 GiB RAM (CFG:27-29, 395-397); no NAND code tests the numeric value |
| `CONFIG_FSL_ENV_IN_NAND` | set on the command line | `config.mk:51` | `CONFIG_ENV_IS_IN_NAND`, offsets below (CFG:427-434) |
| `CONFIG_CMD_NAND`, `CONFIG_NAND_GPMI` | defined | CFG:359, 366 | driver built, `setup_gpmi_nand()` called |
| `CONFIG_GPMI_NFC_SWAP_BLOCK_MARK` | defined | CFG:367 | block-mark swapping |
| `CONFIG_GPMI_NFC_V2` | defined | CFG:368 | i.MX6 register layout / chains |
| `CONFIG_APBH_DMA`, `CONFIG_APBH_DMA_V2` | defined | CFG:378-379 | GPMI0 = DMA channel 0 |
| `CONFIG_APBH_DMA_BURST`, `CONFIG_APBH_DMA_BURST8` | not defined | CFG | both burst bits are cleared |
| `CONFIG_ARCH_MMU` | `#undef` | CFG:81 | DMA addresses are the raw pointers (no `iomem_to_phys`) |
| `CONFIG_NAND_TIMEOUT_DEBUG` | defined under `CONFIG_PDJ` | CFG:34-36 | "gpmi_reset_block N" prints |
| `CONFIG_SYS_NAND_MAX_CHIPS` | 1 (default) | `include/linux/mtd/bbm.h:21-22` | only CS0 is probed; `NAND_MAX_PAGESIZE`=8192, `NAND_MAX_OOBSIZE`=1024 (`include/linux/mtd/nand.h:53-54`) |
| `CONFIG_SYS_MAX_NAND_DEVICE` | 1 | CFG:375 | one MTD |
| `CONFIG_ENV_OFFSET` / `_SIZE` / `_SECT_SIZE` / `_RANGE` | 4 MiB / 128 KiB / 128 KiB / 1 MiB | CFG:430-433 | env location |
| `CONFIG_ENV_OFFSET_REDUND` | not defined | CFG | single-copy env code path |
| `CONFIG_MTD_NAND_VERIFY_WRITE` | not defined | CFG | no read-back after program |
| `CONFIG_SYS_HZ` | 1000 | CFG:240 | ready timeouts in ms |

Register bases (MX6:154, 202-204, 265): APBH `0x00110000`, GPMI `0x00112000`, BCH `0x00114000`, CCM `0x020C4000`, IOMUXC `0x020E0000`.
`REG_SET/REG_CLR(base, reg, v)` write `v` to `reg+4` / `reg+8` (MX6:33-36). All accesses are 32-bit.

## 1. Init sequence, as register operations in order

### 1a. Board: pins and clocks — `setup_gpmi_nand()` (BRD:986-1029, called from `board_init` BRD:2047-2049)

| # | Operation | Value | Ref |
|---|---|---|---|
| 1 | IOMUXC mux writes (mux mode only; pad-control register not written because `NO_PAD_CTRL`) | CLE `+0x2D4`=0, ALE `+0x2D8`=0, WP_B(RESETN) `+0x2DC`=0, RB0(READY0) `+0x2E0`=0, CS0(CE0N) `+0x2E4`=0, SD4_CMD(RDN) `+0x2F4`=1, SD4_CLK(WRN) `+0x2F8`=1, D0..D7 `+0x2FC..+0x318`=0 | BRD:968-984, 991; `mx6_pins.h:3076-3348`; `iomux-v3.c` `mxc_iomux_v3_setup_pad` |
| 2 | CCM CCGR2 (`+0x70`) read, `&= 0xFFFF3FFF`, write | gate "enfc_clk_root" off | BRD:996-998 |
| 3 | CCM CS2CDR (`+0x2C`) read, `&= 0xF800FFFF`, `\|= 0x00170000`, write | ENFC_CLK_SEL=3, PRED=5, PODF=0 | BRD:1001-1004 |
| 4 | CCM CCGR2 read, `\|= 0x0000C000`, write | gate back on | BRD:1007-1009 |
| 5 | CCM CCGR4 (`+0x78`) read, `\|= 0xFF003000`, write | "gpmi and bch clock gating" | BRD:1019-1021 |
| 6 | CCM CCGR0 (`+0x68`) read, `\|= 0x0030`, write | "apbh clock gating" | BRD:1024-1026 |

Clock the driver computes from this: `__get_nfc_clk()` re-reads CS2CDR; SEL=3 → `PLL2_PFD2_FREQ` 396 MHz constant, `/(PRED+1)/(PODF+1)` = 396/6/1 = **66 MHz** (CLK:74-76, 308-338; field masks `crm_regs.h:215-220`). `mxc_get_clock(MXC_GPMI_CLK)` → this function (CLK:476-479). `clk_config(..., NFC_CLK)` is compiled out under `CONFIG_PDJ` (HAL:198-201; NB:2837-2840 is inside `#if 0`).

### 1b. `nand_init()` → `board_nand_init()` → `nfc->init()` (lib_arm/board.c:388-391; nand.c:41-51; MIL:1110-1137; HAL:163-234)

| # | Step | Register operation | Poll / bound | Ref |
|---|---|---|---|---|
| 1 | buffers | `memalign(8, 8192+1024)`; `data_buf` = start, `oob_buf` = start+8192 | — | MIL:1071-1099 |
| 2 | descriptors | 4 × `memalign(8, sizeof(struct mxs_dma_desc))`, zeroed, reused for every operation | — | HAL:40, 172-183; DMA:546-572 |
| 3 | APBH soft reset release | write `0x80000000` to APBH CTRL0_CLR | read CTRL0 until SFTRST=0, ≤1,000,000 tries, `udelay(2)` each; on failure probe returns before registering channels (return value ignored) | DMA:242-251 |
| 4 | APBH clock gate | write `0x40000000` to CTRL0_CLR | none | DMA:252 |
| 5 | APBH burst bits | write `0x20000000` (AHB_BURST8_EN) to CTRL0_CLR; write `0x10000000` (APB_BURST_EN) to CTRL0_CLR | none | DMA:254-268; DMAH:40-41 |
| 6 | per channel 0..7 | `mxs_dma_request`; CHANNEL_CTRL_SET = `1<<(16+ch)` (reset); CTRL1_CLR = `1<<ch`; CTRL2_CLR = `1<<ch` | none | DMA:748-764, 163-167, 221-226 |
| 7 | GPMI block reset | `gpmi_reset_block(GPMI_BASE, 0)` (table 1c), repeated up to 10 times while it fails; final failure ignored | see 1c | HAL:192-196 |
| 8 | NAND mode | GPMI CTRL1_CLR = `0x00000001` (GPMI_MODE) | — | HAL:204-205 |
| 9 | ready polarity | GPMI CTRL1_SET = `0x00000004` (ATA_IRQRDY_POLARITY) | — | HAL:208-209 |
| 10 | release WP/reset pin | GPMI CTRL1_SET = `0x00000008` (DEV_RESET) | — | HAL:212-213 |
| 11 | BCH mode | GPMI CTRL1_SET = `0x00040000` (BCH_MODE) | — | HAL:216-217 |
| 12 | busy timeout | GPMI TIMING1_SET (`+0x84`) = `0x05000000` (DEVICE_BUSY_TIMEOUT=0x500) | — | HAL:229-230; GH:301-307 |

No interrupt handler is installed anywhere; nothing in these files reads GPMI/BCH/APBH `VERSION` or GPMI `DEBUG`.

### 1c. `gpmi_reset_block(addr, just_enable=0)` (HAL:63-156) — used for GPMI CTRL0 and BCH CTRL

| Step | Write | Then | Failure print (HAL line) |
|---|---|---|---|
| 1 | `0x80000000` → `addr+8` (clear SFTRST) | `udelay(1)`; read `addr` until bit31=0, ≤0x400 reads | "gpmi_reset_block 1" (111) |
| 2 | `0x40000000` → `addr+8` (clear CLKGATE) | — | — |
| 3 | `0x80000000` → `addr+4` (set SFTRST) | `udelay(1)`; read `addr` until **bit30 (CLKGATE) reads 1**, ≤0x400 reads | "gpmi_reset_block 2" (128) |
| 4 | `0x80000000` → `addr+8` | `udelay(1)`; read until bit31=0, ≤0x400 | "gpmi_reset_block 3" (138) |
| 5 | `0x40000000` → `addr+8` | `udelay(1)`; read until bit30=0, ≤0x400 | "gpmi_reset_block 4" (146) |

Any failure prints `gpmi_reset_block(%p): module reset timeout` and returns `-ETIMEDOUT` (HAL:153-155). The loops count register reads, not time.

### 1d. Timing registers — `begin()`, run on every `select_chip()` (MIL:189-202; HAL:915-1069)

| Condition | What is written | Ref |
|---|---|---|
| Always | reads CS2CDR (via `mxc_get_clock`); computes `1000000000 / freq` (freq must be non-zero and ≤1 GHz or this divides by zero here / in `ns_to_cycles`) | HAL:930-933, 301-312, 395-396 |
| `chip->onfi_params.async_timing_mode == 0` (chip did not identify as ONFI) | **nothing** — on V2 the register writes are inside `if (async_timing_mode != 0)`; TIMING0 keeps its reset value, TIMING1 keeps `0x0500xxxx` | HAL:935-938, 997-1063 |
| `async_timing_mode != 0` (ONFI parameter page accepted, see §7) | `chip->async_mode` is never assigned (its only assignment is in `#if 0`, NB:2755-2842) so it is 0 → "mode 4" branch: TIMING0 (`+0x70`) = `0x00000101` (ADDR_SETUP 0, DATA_HOLD 1, DATA_SETUP 1); TIMING1 (`+0x80`) = `0x90000000`; CTRL1_CLR `0x00C00000` then CTRL1_SET `0x00C00000` (WRN_DLY_SEL=3); CTRL1_CLR `0x00020000` (DLL_ENABLE); CTRL1_CLR `0x0000F000` (RDN_DELAY); CTRL1_CLR `0x00010000` (HALF_PERIOD); CTRL1_SET `0x00010000`; CTRL1_SET `0x0000E000` (RDN_DELAY=0xE); CTRL1_SET `0x00020000`; `udelay(1)` | HAL:314-346, 998-1062 |

`begin()` skips the writes only if `memcmp(&hw_timing, &nfc->lastTiming)` is equal (HAL:940-941); `hw_timing` is a partly-initialised stack struct, so the writes may repeat on any `select_chip`. `gpmi_nfc_scan_bbt` also stores the "safe" timing (80/60/25 ns, sample delay 6) in software only (MIL:1025-1033; HAL:820-835).

### 1e. BCH setup — `set_geometry()` (HAL:241-292), called from `gpmi_nfc_scan_bbt` after identification (MIL:1017-1018)

| # | Operation | Value for this chip | Ref |
|---|---|---|---|
| 1 | `gpmi_reset_block(BCH_BASE+HW_BCH_CTRL, 0)` — full soft reset (the comment says "just enable", the argument is 0); return value ignored | sequence 1c on `0x00114000` | HAL:269 |
| 2 | BCH FLASH0LAYOUT0 (`+0x80`) = NBLOCKS(3)<<24 \| META_SIZE(10)<<16 \| ECC0(4)<<11 \| DATA0_SIZE(512>>2) | **`0x030A2080`** (GF bit 10 = 0 → GF13) | HAL:272-276; BH:201-245 |
| 3 | BCH FLASH0LAYOUT1 (`+0x90`) = PAGE_SIZE(2112)<<16 \| ECCN(4)<<11 \| DATAN_SIZE(512>>2) | **`0x08402080`** | HAL:278-281; BH:252-291 |
| 4 | BCH LAYOUTSELECT (`+0x70`) = 0 | all CS use layout 0 | HAL:284 |
| 5 | BCH CTRL_SET = `0x00000100` (COMPLETE_IRQ_EN) | — | HAL:287-288; BH:62 |

### 1f. Every register READ the code depends on

| Register | Bits | Expected | Bound | Ref |
|---|---|---|---|---|
| APBH CTRL0 | 31 SFTRST | 0 after clear | 1e6 × 2 µs | DMA:244-249 |
| GPMI CTRL0, BCH CTRL | 31 SFTRST | 0 after clear | 0x400 reads | HAL:77 |
| GPMI CTRL0, BCH CTRL | 30 CLKGATE | **1 after SFTRST is set**, 0 after clear | 0x400 reads | HAL:124, 143 |
| APBH CTRL1 | bit `ch` (CMDCMPLT_IRQ) | becomes 1 when the chain ends | 10000 reads | DMA:782-784 |
| APBH CHn_SEMA (`0x140+n*0x70`) | 23:16 PHORE | 0 after the chain (see §2) | single read | DMA:115-116, 195-196, 413 |
| BCH CTRL | 0 COMPLETE_IRQ | 1 after an ECC page operation | 10000 reads | HAL:1451-1457 |
| GPMI STAT (`+0xB0`) | 24 (READY_BUSY for CS0; mask is fixed, not per chip) | 1 = ready | 20 ms, or unbounded (§4) | HAL:1113-1119 |
| CCM CS2CDR | 26:16 | a divisor giving non-zero Hz | — | CLK:308-338 |
| CCM CCGR0/2/4 | read-modify-write only | — | — | BRD:996-1026 |
| GPMI TIMING0, CTRL1 | timing fields | only in `get_timing()`, which nothing calls on this path | — | HAL:851-891 |
| APBH CTRL2, CHn_BAR | error status / buffer address | only in `mxs_dma_get_info` / `irq_is_pending`, not called by the GPMI driver | — | DMA:180-188, 210-219 |

## 2. The DMA layer (`apbh_dma.c`)

### 2a. Descriptor (`struct mxs_dma_cmd`, DMAH:624-663) — what the hardware sees, little-endian words

| Word | Field | Content |
|---|---|---|
| 0 | `next` | address of the next descriptor; `mxs_dma_desc_append` sets it to the descriptor's **own** address, then patches the previous one to point here (DMA:596-616) — the last descriptor points to itself |
| 1 | `cmd` | bit-field below |
| 2 | `address` | buffer address (0 when no transfer) |
| 3.. | `pio_words[0..14]` | written to GPMI registers CTRL0, COMPARE, ECCCTRL, ECCCOUNT, PAYLOAD, AUXILIARY in that order |

| `cmd` bits | Name | Meaning in this driver |
|---|---|---|
| 1:0 | `command` | 0 `NO_DMA_XFER`, 1 `DMA_WRITE` (device → memory), 2 `DMA_READ` (memory → device), 3 `DMA_SENSE` (**never used**) |
| 2 | `chain` | set by the HAL per descriptor; `mxs_dma_desc_append` also forces it to 1 on the previous descriptor (DMA:615) |
| 3 | `irq` | set on the last descriptor of every chain |
| 4 | `nand_lock` | always 0 |
| 5 | `nand_wait_4_ready` | set on the two wait descriptors of the ECC read chain only |
| 6 | `dec_sem` | set on the last descriptor of every chain (V2: 0 on the first three of the ECC read chain) |
| 7 | `wait4end` | set on every descriptor except the terminator of the ECC read chain |
| 8 | `halt_on_terminate` | 1 on command and raw-read descriptors (V2), else 0 |
| 9 | `terminate_flush` | always 0 |
| 15:12 | `pio_words` | 0, 1, 3, 4 or 6 |
| 31:16 | `bytes` | transfer length |

Software-only flags in `struct mxs_dma_desc` (DMAH:680-689): `MXS_DMA_DESC_READY`, `_FIRST`, `_LAST`. Descriptors are 8-byte aligned (`MXS_DMA_ALIGNMENT`, DMAH:615).

### 2b. Channel numbering

`dma_channel = MXS_DMA_CHANNEL_AHB_APBH_GPMI0 + chip` (HAL:1145, 1238, 1321, 1485, 1602); with `CONFIG_APBH_DMA_V2`, GPMI0 = **channel 0** (DMAH:585-607). Chip select 0 → channel 0. `MXS_MAX_DMA_CHANNELS` = 9. Channels 1..7 are requested, reset and acked at init but never run (max chips = 1).

### 2c. `mxs_dma_go(chan)` — one call per chain (DMA:795-823), register order

| # | Operation | Ref |
|---|---|---|
| 1 | APBH CTRL1_SET = `1<<(ch+16)` (CMDCMPLT_IRQ_EN) | DMA:803, 200-208 |
| 2 | read CHn_SEMA (value unused when channel not BUSY) | DMA:115-116 |
| 3 | CHn_NXTCMDAR (`0x110+n*0x70`) = address of first descriptor | DMA:147-148 |
| 4 | CHn_SEMA (`0x140+n*0x70`) = `active_num` = **1** (INCREMENT_SEMA) | DMA:150 |
| 5 | APBH CTRL0_CLR = `1<<ch` (un-gate channel clock) | DMA:151 |
| 6 | poll: read APBH CTRL1 until bit `ch` set; `timeout = 10000` loop iterations (a read count, not µs) | DMA:782-784, 797 |
| 7 | on timeout: CHANNEL_CTRL_SET = `1<<(ch+16)`; `mxs_dma_go` returns `-ETIMEDOUT`; callers print `[<func>] DMA error` | DMA:786-790; HAL:1207, 1289, 1426, 1559, 1784 |
| 8 | read CHn_SEMA; PHORE==0 → descriptors moved off the active list and BUSY cleared | DMA:399-434 |
| 9 | APBH CTRL1_CLR = `1<<ch`; CTRL2_CLR = `1<<ch` (ack completion and error) | DMA:816, 221-226 |
| 10 | CHANNEL_CTRL_SET = `1<<(ch+16)` (**channel reset after every chain**) | DMA:817 |
| 11 | APBH CTRL1_CLR = `1<<(ch+16)` | DMA:818 |
| 12 | `mxs_dma_disable`: returns immediately if BUSY was cleared in step 8; otherwise CTRL0_SET = `1<<ch` (gate channel) and the list is dropped | DMA:359-378, 155-161 |

Completion is detected only by polling CTRL1; CTRL2 error bits are cleared but never examined, so the only DMA error the driver can see is the poll running out. Freeze (`CHANNEL_CTRL` low bits) is defined (DMA:169-178) but never called. If PHORE still reads 1 at step 8 the code still functions (step 12 gates the channel, step 5 of the next chain un-gates it) — but that is the non-hardware path.

## 3. DMA chains per NAND operation

GPMI CTRL0 fields (GH:34-92): COMMAND_MODE [25:24] (0 write, 1 read, 2 read-and-compare, 3 wait-for-ready), WORD_LENGTH bit 23 (1 = 8-bit), CS [22:20], ADDRESS [19:17] (0 data, 1 CLE, 2 ALE), ADDRESS_INCREMENT bit 16, XFER_COUNT [15:0]. LOCK_CS (bit 27 on V2) is never set. All values below are for chip 0.

### 3a. Command + address cycles — `send_command()` (HAL:1130-1213), one descriptor

`gpmi_nfc_cmd_ctrl` queues every CLE/ALE byte in a 10-byte buffer and sends the whole run in one chain when both latches drop (MIL:76-163; GH:714).

| Desc | `cmd` word | Flags | PIO | CTRL0 | COMPARE | ECCCTRL | Buffer |
|---|---|---|---|---|---|---|---|
| 1 | `0x000031CA \| len<<16` | DMA_READ, IRQ, DEC_SEM, WAIT4END, HALTONTERMINATE; CHAIN=0 | 3 | `0x00830000 \| len` (WRITE, 8-bit, CLE, ADDRESS_INCREMENT) | 0 | 0 | `cmd_queue`, `len` bytes: first byte goes out as command, the rest as address |

### 3b. Raw data out (write) — `send_data()` (HAL:1223-1296), via `gpmi_nfc_write_buf` (copies into `data_buf` first, MIL:247-275)

| Desc | `cmd` word | Flags | PIO | CTRL0 | words 1-3 | Buffer |
|---|---|---|---|---|---|---|
| 1 | `0x000040CA \| len<<16` | DMA_READ, IRQ, DEC_SEM, WAIT4END | 4 | `0x00800000 \| len` (WRITE, 8-bit, DATA) | COMPARE=0, ECCCTRL=0, ECCCOUNT=0 | `data_buf`, `len` |

Used only for the 1-byte bad-block mark write (MIL:794-796) on this build; page programming always goes through 3e.

### 3c. Raw data in (read) — `read_data()` (HAL:1306-1445), via `gpmi_nfc_read_buf` / `read_byte` (MIL:211-293)

| Desc | `cmd` word | Flags | PIO | CTRL0 | Buffer |
|---|---|---|---|---|---|
| 1 | `0x000011C9 \| len<<16` | DMA_WRITE, IRQ, DEC_SEM, WAIT4END, HALTONTERMINATE | 1 | `0x01800000 \| len` (READ, 8-bit, DATA) | `data_buf`, `len`; then `memcpy` to the caller |

The second "wait for ready" descriptor exists only for non-V2 (HAL:1371-1422). `read_byte` is a separate 1-byte chain per byte (MIL:282-293), so ID bytes, status and the block mark each arrive as individual 1-byte reads and the chip must keep its output position across chains. Uses: ID bytes, ONFI signature (1 byte each), ONFI parameter page (256 bytes, `sizeof(struct nand_onfi_params)`), status (1), block mark (1), raw OOB (64, only for `MTD_OOB_RAW`).

### 3d. ECC page read — `read_page()` (HAL:1584-1799), four descriptors

| Desc | `cmd` word | Flags | PIO | Register values |
|---|---|---|---|---|
| 1 | `0x000010A4` | NO_XFER, CHAIN, NANDWAIT4READY, WAIT4END | 1 | CTRL0 = `0x03800000` (WAIT_FOR_READY, 8-bit, DATA, count 0) |
| 2 | `0x00006084` | NO_XFER, CHAIN, WAIT4END | 6 | CTRL0 = `0x01800840` (READ, count 2112); COMPARE = 0; ECCCTRL = `0x000011FF` (ENABLE_ECC, ECC_CMD=DECODE(0), BUFFER_MASK=0x1FF); ECCCOUNT = 2112; PAYLOAD = data buffer; AUXILIARY = `oob_buf` |
| 3 | `0x000030A4` | NO_XFER, CHAIN, NANDWAIT4READY, WAIT4END | 3 | CTRL0 = `0x03800840` (WAIT_FOR_READY, count 2112); COMPARE = 0; ECCCTRL = 0 (ECC off) |
| 4 | `0x00000048` | NO_XFER, IRQ, DEC_SEM | 0 | none |

Then: poll BCH CTRL bit 0 (≤10000 reads), write BCH CTRL_CLR = 1 (HAL:1787-1794, 1086-1092). The payload address is the caller's buffer when it is 8-byte aligned, otherwise `data_buf` (MIL:377-399).

### 3e. ECC page write — `send_page()` (HAL:1468-1574), one descriptor

| Desc | `cmd` word | Flags | PIO | Register values |
|---|---|---|---|---|
| 1 | `0x000060C8` | NO_XFER, IRQ, DEC_SEM, WAIT4END | 6 | CTRL0 = `0x00800000` (WRITE, 8-bit, DATA, count 0); COMPARE = 0; ECCCTRL = `0x000031FF` (ENABLE_ECC, ECC_CMD=ENCODE(1), BUFFER_MASK=0x1FF); ECCCOUNT = 2112; PAYLOAD = `data_buf`; AUXILIARY = `oob_buf` |

Then the same BCH CTRL bit-0 poll and clear (HAL:1562-1569). The return value of `mxs_dma_go` is overwritten by the BCH result (HAL:1557-1564).

### 3f. Byte streams sent with 3a (large-page command function `nand_command_lp`, NB:647-759; chip > 128 MiB → 3 page-address bytes, NB:680-682)

| Operation | Chains, in order | Ref |
|---|---|---|
| RESET | cmd `[FF]`; wait-ready (§4) | NB:2710, 606-608, 714-716 |
| READ ID (before the page size is known the small-page `nand_command` is used) | cmd `[90 00]`; wait-ready; N × 1-byte read | NB:2713-2717, 542-634 |
| ONFI probe | cmd `[90 20]`; wait-ready; up to 4 × 1-byte read; if "ONFI": cmd `[EC 00]`; wait-ready; up to 3 × 256-byte read | NB:2633-2646 |
| Page read setup | cmd `[00 c0 c1 p0 p1 p2]` (6 bytes), cmd `[30]` (separate chain), wait-ready | NB:660-685, 734-758 |
| Sequential cache read next / last | cmd `[31 00 00]` / `[3F 00 00]` (called with column 0 so two address bytes follow), wait-ready | NB:1258, 1280, 1285, 741-758 |
| Status | cmd `[70]`; 1-byte read (no wait) | NB:463-464, 699-701 |
| Block mark / OOB read | cmd `[00 00 08 p0 p1 p2]` (column = 2048), cmd `[30]`, wait-ready, 1-byte read (or 64-byte read for raw OOB) | MIL:708-739 |
| Program page | cmd `[80 00 00 p0 p1 p2]`; chain 3e; cmd `[10]`; `nand_wait` (cmd `[70]`, poll ready, 1-byte read) | NB:1851-1880, 858-895 |
| Erase block | (status check first: cmd `[70]`, 1-byte read, bit 7 must be 1) cmd `[60 p0 p1 p2]`; cmd `[D0]`; `nand_wait` | NB:2317, 2221-2227, 2354-2356 |
| Mark bad | cmd `[FF]`, wait, status; cmd `[80 00 08 p0 p1 p2]`; chain 3b with 1 byte `00`; cmd `[10]`; `nand_wait` | NB:2147-2159; MIL:754-809 |

`DMA_SENSE`, READ_AND_COMPARE and the COMPARE register (always written 0) are never used; no chain needs compare state to succeed.

## 4. Ready / busy

| Mechanism | Where used | Detail | Ref |
|---|---|---|---|
| GPMI STAT bit 24 via `dev_ready` | everywhere generic code waits | `is_ready()` returns `STAT & (1<<24)` regardless of chip number (V2 path; V0 would use DEBUG) | HAL:1100-1120; MIL:170-178 |
| `nand_wait_ready()` | after RESET, READ ID, PARAM, `00..30`, `31`, `3F`, and after each non-fast-path page/OOB read | loops while `get_timer(0) < 20` ms, breaks when ready; **on timeout it just continues**, no error | NB:516-529, 754-758, 1360-1372, 1646-1657 |
| `nand_wait()` | after program and erase | sends `70`, then loops **forever** until `dev_ready` (the timeout branch is commented out), then reads one status byte; bit 0 = fail | NB:858-895 |
| DMA wait-for-ready | descriptors 1 and 3 of the ECC read chain only | `nand_wait_4_ready` + CTRL0 COMMAND_MODE=3; a hardware timeout (TIMING1) is not examined by software | HAL:1605-1641, 1716-1758 |
| Status command polling | not used for readiness (`dev_ready` is non-NULL); status is read for WP (bit 7 must be 1, else "write protected") and FAIL (bit 0) | NB:459-465, 881-894 |

The 20 ms loop needs `reset_timer`/`get_timer` to advance; the unbounded loop needs STAT bit 24 to go to 1.

## 5. BCH

### 5a. Geometry rule — `common_nfc_set_geometry()` (MIL:874-983)

| Quantity | Rule | Value (2048 + 64) | Ref |
|---|---|---|---|
| metadata size M | fixed | 10 | MIL:897 |
| Galois field G | fixed | 13 | MIL:900 |
| chunk size C | 512, doubled while `C < oobsize` | 512 | MIL:903-905 |
| chunk count N | `writesize / C` | 4 | MIL:907 |
| ECC strength E | `round_down(((oobsize - M) * 8) / (G * N), 2)` = `round_down(432/52 = 8, 2)` | **8** | MIL:874-884, 910 |
| register strength | `E >> 1` | 4 | HAL:257 |
| auxiliary layout | status offset = `ALIGN(M,4)`; size = that + `ALIGN(N,4)` | status at byte 12, aux size 16 | MIL:922-926 |
| block mark position | `bit = writesize*8 - (E*G*(N-1) + M*8)` = 16384 − (312 + 80) = 15992 | byte **1999**, bit **0** | MIL:976-981 |

Physical page implied by the layout registers: 10 metadata bytes, then 4 × (512 data bytes + 104 ECC bits), bit-packed; 2110 of 2112 bytes used.

### 5b. Completion, status, presentation

| Topic | Behaviour | Ref |
|---|---|---|
| Completion | after the DMA chain returns, `wait_for_bch_completion(10000)`: read BCH CTRL until bit 0 set, 10000 reads; failure → `[read_page] bch timeout!!!` / `[send_page] bch timeout!!!`, `-ETIMEDOUT` | HAL:1447-1458, 1562-1567, 1787-1792 |
| Clear | BCH CTRL_CLR = `0x1`, always, after every ECC operation | HAL:1086-1092 |
| BCH STATUS0 | never read | — |
| Status bytes | read from the auxiliary buffer at `oob_buf[12..15]`, one per chunk: `0x00` or `0xFF` → ignored (clean / erased); `0xFE` → `failed++`; anything else → added to `corrected` | MIL:415-429 |
| Reporting | stats updated only if `failed` or `corrected >= E-1` (7); then `nand_do_read_ops` returns `-EBADMSG` (failed) or `-EUCLEAN` (corrected) | MIL:435-438; NB:1411-1414 |
| Block-mark swap (read) | after decode: swap the byte at payload bit offset 15992 (byte 1999, bit 0) with `oob_buf[0]` (first metadata byte) | MIL:307-348, 408-409 |
| Block-mark swap (write) | `oob_buf` ← `oob_poi` (all `0xFF` from generic code), swap with `data_buf[1999]`, then encode | MIL:488-499; NB:2005 |
| OOB to callers (ECC view) | 64 × `0xFF` with byte 0 = `oob_buf[0]` after the swap (= physical byte 2048) | MIL:449-451 |
| `read_oob`, non-raw | `0xFF` fill, then raw read of 1 byte at column 2048 into `oob_poi[0]` | MIL:703-740 |
| `read_oob`, `MTD_OOB_RAW` | raw read of the 64 bytes at column 2048 | MIL:703-712 |
| `write_oob` | only writes a single `0x00` at column 2048 (the `m_u8MarkingBadBlock` test at MIL:773 is inverted: the write is refused when the flag is **set**, i.e. `nand markbad` prints "This driver doesn't support writing the OOB") | MIL:754-809, 585-600 |
| ECC layout given to MTD | empty (`eccbytes` 0, no free OOB); `ecc.size` 512, `ecc.bytes` 9, mode `NAND_ECC_HW` | MIL:1139, 1222-1225 |

## 6. Bad blocks

| Question | Answer | Ref |
|---|---|---|
| Table type | **RAM only.** `NAND_USE_FLASH_BBT` is never set for this driver (`options \|= NAND_NO_SUBPAGE_WRITE` only), so `bbt_td = bbt_md = NULL` | MIL:1206; BBT:1184-1199 |
| "Bbt0" / "1tbB" | descriptors `bbt_main_descr` / `bbt_mirror_descr` are compiled in (hence the strings) but unreachable: used only when `NAND_USE_FLASH_BBT` or `NAND_IS_AND` | BBT:1130-1151, 1173-1191 |
| Pattern | driver's own `gpmi_bbt_descr`: offset 0, length 1, pattern `0xFF`, options 0 | MIL:45-51, 1182 |
| Scan at boot | yes, the whole chip: `nand_scan_tail` → `gpmi_nfc_scan_bbt` → `nand_default_bbt` → `nand_scan_bbt` → `nand_memory_bbt` → `create_bbt`; for each of the 2048 blocks, **first page only** (no `SCAN2NDPAGE`), `mtd->read_oob` in `MTD_OOB_PLACE` mode | NB:3273-3276; MIL:1060; BBT:970-994, 770-776, 383-454, 342-369 |
| What each probe does | `select_chip`; cmd `[00 00 08 p0 p1 p2]`; cmd `[30]`; wait-ready; 1-byte raw read; wait-ready. Block is bad iff that byte (physical byte 2048 of the block's first page) ≠ `0xFF` | MIL:726-740; BBT:128-141; NB:1640-1657 |
| Later bad-block queries | answered from the RAM table, no chip access | NB:477-492; BBT:1211-1235 |
| Writes a table to NAND? | **No.** `check_create`/`write_bbt` are reached only with a flash table descriptor | BBT:988-996 |

### When this U-Boot writes to NAND during an unattended boot

| Condition | Write | Ref |
|---|---|---|
| Environment not loadable: `readenv()` finds no block in 4 MiB..5 MiB that is (a) not bad, (b) read with `nand_read()` returning exactly 0, and (c) has a matching CRC32 | `use_default()` → `set_default_env()` → **`saveenv()`** (PDJ addition): erases the 8 blocks 0x400000..0x4FFFFF, then programs 64 pages of default environment into the first block that accepts it | ENV:270-306, 369-389; ENVC:341-361 |
| `gd->env_valid == 0` at `env_relocate` | same `set_default_env()` → `saveenv()`; not reachable here because `env_init` sets `env_valid = 1` | ENVC:409-420; ENV:151-153 |
| Anything else at boot (ident, BBT scan, `nand read`, `bootm`) | no program or erase commands | — |

Note (b): `nand_read` returns `-EUCLEAN` when a page needed ≥7 corrected bits and `-EBADMSG` on an uncorrectable chunk; the PDJ `readenv` treats both as "try the next block" (ENV:283-286).

## 7. Chip identification (`nand_scan_ident` → `nand_get_flash_type`, NB:2694-3009)

| # | Action | Bytes | Ref |
|---|---|---|---|
| 1 | `select_chip(0)` | — | NB:2704 |
| 2 | RESET | cmd `[FF]`, wait-ready | NB:2710 |
| 3 | READ ID, 2 bytes | cmd `[90 00]`, two 1-byte reads → maker `C2`, device `DA` | NB:2713-2717 |
| 4 | READ ID again, 2 bytes, must match | same | NB:2725-2737 |
| 5 | table lookup by device ID | `0xDA` → `{"NAND 256MiB 3,3V 8-bit", 0xDA, pagesize 0, 256, 0, LP_OPTIONS}` | NB:2740-2745; IDS:98 |
| 6 | because the entry has `pagesize == 0`, **the ONFI probe runs**: cmd `[90 20]`, read bytes one at a time, stops at the first that is not 'O','N','F','I' | NB:2748-2752, 2633-2636 |
| 7a | if the signature matched: cmd `[EC 00]`; read 256 bytes up to 3 times until CRC16 (poly 0x8005, init 0x4F4E, over bytes 0..253) equals bytes 254-255; revision bits 1..5 must give a version; geometry from the parameter page (`byte_per_page`, `pages_per_block`, `spare_bytes_per_page`, `blocks_per_lun`, `lun_count`); bus width from `features` bit 0; prints "ONFI flash detected"; jumps to `ident_done` (SET/GET FEATURES code is `#if 0`) | NB:2638-2689, 2753-2844 |
| 7b | otherwise: cmd `[90 00]`, **eight** 1-byte reads into `id_data[0..7]`; chip size from the table (256 MiB); extended-ID decode below | NB:2848-2916 |
| 8 | `ident_done`: page/erase shifts, `badblockpos` = 0, options from table minus `NAND_SAMSUNG_LP_OPTIONS` (non-Samsung with extended ID → `NAND_NO_READRDY` cleared, so the generic code waits for ready after reads), `NAND_NO_AUTOINCR` set, `erase_cmd = single_erase_cmd`, `cmdfunc = nand_command_lp` | NB:2961-3000 |
| 9 | only CS0 is tried (`maxchips` = 1) | NB:3044; nand.c:45 |

Extended-ID decode of `C2 DA 90 95 06` on path 7b (not Samsung, so the "old style" branch, NB:2903-2916):

| Byte | Use | Result |
|---|---|---|
| `id_data[2]` = `0x90` | `cellinfo` | bits 3:2 = 0 → SLC |
| `id_data[3]` = `0x95`, bits 1:0 = 1 | `writesize = 1024 << 1` | 2048 |
| after `>>2` → `0x25`, bit 0 = 1 | `oobsize = (8 << 1) * (2048 >> 9)` | 64 |
| after `>>2` → `0x09`, bits 1:0 = 1 | `erasesize = 64 KiB << 1` | 128 KiB |
| after `>>2` → `0x02`, bit 0 = 0 | bus width | 8-bit |
| `id_data[4..7]` | read but unused for this maker | — |

Both paths give 2048/64/128 KiB/256 MiB. The path taken changes only: the 256-byte parameter-page reads, the device name printed, and whether the timing/DLL registers in §1d are written.

## 8. Environment and boot reads

### 8a. `nand_do_read_ops` — the page-read loop (NB:1188-1415)

| Path | Condition | Sequence |
|---|---|---|
| Sequential cache read (vendor addition, not behind an `#ifdef`) | not raw, no OOB buffer, length a multiple of 2048, ≥ 2 pages, column 0 (NB:1216-1222) | per run of up to 64 pages: cmd `[00 00 00 p0 p1 p2]`, `[30]`, wait; cmd `[31 00 00]`, wait; then for each page: ECC read chain (3d), followed by `[31 00 00]` if more than one page remains in the run, `[3F 00 00]` if exactly one remains, nothing after the last (NB:1254-1289). For a full block: 1 × `00/30`, 63 × `31`, 1 × `3F`, 64 page reads. A single leftover page uses plain `00/30` + 3d (NB:1233-1248, 1292-1307) |
| Generic | everything else (single page, unaligned, raw, with OOB) | per page: cmd `00/30`, wait, 3d (or raw reads), wait-ready |

The run length is `min(remaining, 64 pages)` and is **not** aligned to the block containing the start address (NB:1250, 1287); with block-aligned starts (the cases below) each run is exactly one block. A read-chain error (`ret < 0`: DMA or BCH timeout) prints "Seq cache read failed" / "Normal read only one page in block failed" and aborts the read.

### 8b. Commands

| Operation | Behaviour | Ref |
|---|---|---|
| Env load | `readenv(0x400000)`: for each 128 KiB block up to 0x4FFFFF: skip if bad (RAM table); `nand_read` 128 KiB (path: sequential cache read, one block); on non-zero return or CRC mismatch go to the next block; success when one block passes | ENV:270-306, 369-380 |
| Env load failure | default environment + `saveenv()` (see §6) | ENV:383-389; ENVC:341-361 |
| `saveenv` | `nand_erase_opts(offset 4 MiB, length 1 MiB)`: for each of 8 blocks, skip if bad, else `mtd->erase` one block (status/WP check, `60`+addr, `D0`, wait, status); an erase failure prints and continues. Then `writeenv`: 128 KiB (`nand_write`, 64 × program sequence) to the first non-bad block in the range; on write failure tries the next block; fails if none accepted | ENV:240-266, 168-196; UTIL:72-175; NB:2278-2391 |
| `nand read addr off size` (boot: `nand read ${loadaddr} 0x500000 0x700000` or `0xF00000 0x700000`) | `nand_read_skip_bad`: counts bad blocks in the range from the RAM table; if none, **one** `nand_read` of 7 MiB (56 block-sized sequential-cache runs); if some, one `nand_read` per good block, bad ones skipped and the read extended past the end | ENVC:139-141; `cmd_nand.c:654-661`; UTIL:439-463, 563-616 |
| ECC failure on `nand read` | all pages are still read; then `-EBADMSG` → "NAND read from offset %llx failed %d", and the command prints `... bytes read: ERROR`. `bootcmd_nand` separates `bootm` from the read with `;` (ENVC:141), so whether `bootm` still runs depends on the command parser, not on NAND code. `-EUCLEAN` is treated as success | UTIL:577-583, 604-610; `cmd_nand.c:678-679` |
| `nand write` | `nand_write_skip_bad`, page-aligned only, skips bad blocks; each page: `80`+addr, encode chain, `10`, wait, status | UTIL:480-547; NB:1960-2060 |
| `nand erase` / `nand test` (PDJ) | `nand_erase_opts` per block; `nand test` with no argument erases, writes and reads the whole chip | `cmd_nand.c:218-472, 754-790` |

## 9. i.MX6 versus i.MX23/28/50/53 paths

| Site | Other variants | This build (V2) | Ref |
|---|---|---|---|
| DMA channel of CS0 | `CONFIG_APBH_DMA_V1`: channel 4 (after SSP0-3) | channel 0 | DMAH:585-607 |
| Ready test | V0: GPMI DEBUG `READY0 << chip` | GPMI STAT bit 24 | HAL:1108-1116 |
| Command descriptor | non-V2: CHAIN=1, HALTONTERMINATE=0 | CHAIN=0, HALTONTERMINATE=1 | HAL:1159-1173 |
| Raw read | V0: CHAIN=1, IRQ=0 plus a second wait-for-ready descriptor (also on V1) | single descriptor, IRQ=1, HALTONTERMINATE=1 | HAL:1332-1347, 1371-1422 |
| ECC read chain DEC_SEM | V0: set on all four | only on the last | HAL:1617-1621, 1665-1669, 1728-1732 |
| ECC command values | V0 names `BCH_DECODE`/`BCH_ENCODE` | `DECODE`=0 / `ENCODE`=1 (same numbers) | HAL:1490-1494, 1647-1651; GH:119-131 |
| BCH layout fields | others: ECC at bit 12 (4 bits), DATA size unshifted (12 bits) | ECC at bit 11 (5 bits), GF select bit 10, DATA size stored `>>2` (10 bits) | BH:211-245, 259-291 |
| CTRL0 LOCK_CS | V0: bit 22 | bit 27 (unused) | GH:49-74 |
| Timing programming | V0: always programs TIMING0 and the DLL | only when the ONFI parameter page reported a timing mode | HAL:943-996 vs 997-1063 |
| HAL description | "4-chip GPMI and BCH" | "8-chip GPMI and BCH", version 2 | HAL:1802-1815 |
| NFC clock set-up | `clk_config(..., 100, NFC_CLK)` | skipped under `CONFIG_PDJ`; fixed 66 MHz from the board file | HAL:198-201; BRD:1000-1004 |
| MMU address translation | `CONFIG_ARCH_MMU`: `iomem_to_phys` on every address | not compiled | CFG:81 |

## What a model must provide for this U-Boot

| # | Requirement | Why (file:line) |
|---|---|---|
| 1 | CCM CS2CDR, CCGR0, CCGR2, CCGR4 readable/writable; CS2CDR must read back a value whose ENFC fields give a non-zero clock (as written: `0x0017xxxx` in bits 26:16 → 66 MHz) | BRD:996-1026; CLK:308-338; HAL:930-933 (division by the result on every chip select) |
| 2 | IOMUXC accepts the 15 mux writes | BRD:968-992 |
| 3 | APBH CTRL0 with SET/CLR/TOG aliases; SFTRST reads 0 after being cleared | DMA:242-251 |
| 4 | APBH CTRL0 bits 29, 28 (burst) and 15:0 (channel clock gates) writable without side effects | DMA:151, 159-160, 254-268 |
| 5 | GPMI CTRL0 and BCH CTRL: bit 31/30 SET/CLR semantics, and **CLKGATE (bit 30) must read 1 once SFTRST (bit 31) is set**, then both clear on write-to-CLR, each within 0x400 reads | HAL:102-156, 194, 269 |
| 6 | Block resets of GPMI and BCH must not break later use (BCH is fully soft-reset on this build) | HAL:192-196, 269 |
| 7 | GPMI CTRL1 SET/CLR (bits 0, 2, 3, 18; and 12-17, 22-23 on the ONFI path), TIMING0, TIMING1 and TIMING1_SET (`+0x84`) writable; repeated DLL re-programming tolerated | HAL:204-230, 998-1062 |
| 8 | APBH channel 0: NXTCMDAR at `0x110`, SEMA at `0x140`; a chain starts from the SEMA write of 1 (NXTCMDAR is written just before, the channel clock-gate clear just after) | DMA:147-151 |
| 9 | Chain execution must finish **synchronously or within 10000 reads of CTRL1**; completion sets CTRL1 bit 0 for a descriptor with IRQ set | DMA:782-790, 797 |
| 10 | Descriptor format: next / cmd bit-field / buffer / PIO words; PIO words load CTRL0, COMPARE, ECCCTRL, ECCCOUNT, PAYLOAD, AUXILIARY in order; PIO counts 0, 1, 3, 4, 6 | DMAH:624-663; HAL:1156-1201, 1502-1553 |
| 11 | Honour CHAIN (follow `next`) and stop at CHAIN=0; the last descriptor's `next` points to itself and must not be followed | DMA:596-616; HAL:1763-1778 |
| 12 | DEC_SEM decrements the semaphore; SEMA PHORE (bits 23:16) reads 0 after a chain. Three of the four ECC-read descriptors have DEC_SEM=0 while only 1 was written to SEMA | DMA:399-434; HAL:1617-1621 |
| 13 | CTRL1/CTRL2 write-to-CLR of bit 0 acks; CHANNEL_CTRL_SET bit 16 (channel reset) is issued **after every chain** and at init for channels 0-7, and must leave the channel usable | DMA:762-763, 816-818 |
| 14 | No CPU interrupt needs to be delivered; if the model raises the APBH/BCH lines they must be harmless (no handler exists) | DMA:795-823; HAL:1447-1458 |
| 15 | GPMI write with ADDRESS=CLE and ADDRESS_INCREMENT: first byte as command, remaining bytes as address; lengths 1-6 | HAL:1184-1190; MIL:124-152 |
| 16 | GPMI raw read (COMMAND_MODE=1) and raw write (0) of arbitrary length 1..256 (and 64, 2112 if raw commands are used) to/from the DMA buffer; consecutive 1-byte reads continue the chip's output stream | HAL:1247-1283, 1330-1368; MIL:282-293; NB:2848-2850 |
| 17 | COMMAND_MODE=3 (wait for ready) descriptors with NANDWAIT4READY complete when the chip is ready | HAL:1605-1641, 1716-1758 |
| 18 | ECC read: one NO_XFER descriptor with CTRL0 READ count 2112, ECCCTRL `0x11FF`, ECCCOUNT 2112 → BCH-decoded 2048 data bytes to PAYLOAD and 16 auxiliary bytes to AUXILIARY (metadata 0..9, status bytes at 12..15); followed by a descriptor that writes ECCCTRL=0 | HAL:1659-1758; MIL:415-429, 922-926 |
| 19 | ECC write: one NO_XFER descriptor, CTRL0 WRITE count 0, ECCCTRL `0x31FF`, ECCCOUNT 2112 → BCH-encode PAYLOAD (2048) + AUXILIARY (10 metadata bytes) into the 2112-byte page and send it | HAL:1502-1553 |
| 20 | BCH FLASH0LAYOUT0 = `0x030A2080`, FLASH0LAYOUT1 = `0x08402080`, LAYOUTSELECT = 0 accepted and used: 10 metadata bytes, 4 × 512 data, strength 8, GF13, DATA size field in units of 4 bytes | HAL:272-284; BH:211-245 |
| 21 | BCH CTRL bit 0 (COMPLETE_IRQ) set after every ECC encode and decode, visible within 10000 reads after the DMA completion; cleared by CTRL_CLR=1; bit 8 writable | HAL:287-288, 1447-1458, 1086-1092 |
| 22 | Status byte per chunk: `0x00` clean, `0xFF` erased chunk, `0xFE` uncorrectable, else corrected-bit count; an erased page must come back as all-`0xFF` data with `0x00`/`0xFF` status and metadata byte 0 = `0xFF` (else every block is "bad" / the env read fails and triggers a write) | MIL:420-438, 449-451 |
| 23 | Metadata byte 0 = physical page byte 0; driver swaps it with data byte 1999 so physical byte 2048 carries the block mark | MIL:307-348, 976-981 |
| 24 | GPMI STAT bit 24 = 1 when the chip is ready; it must return to 1 after program/erase (unbounded wait) and after read set-up (20 ms wait, silently ignored on timeout) | HAL:1113-1119; NB:516-529, 875-888 |
| 25 | A timer behind `reset_timer`/`get_timer` and `udelay` that advances | NB:519-528; HAL:74 |
| 26 | Chip: RESET `FF`; READ ID `90 00` returning `C2 DA 90 95 06 ...` over 1-byte reads (at least 8 bytes readable); a defined answer to `90 20` (either not "ONFI", or "ONFI" plus a CRC-valid 256-byte parameter page at `EC 00` with consistent geometry) | NB:2710-2752, 2633-2689, 2848-2850 |
| 27 | Chip: READ `00`+5 address bytes+`30` with column 0 and column 2048 (`00 08`); 3 page-address bytes | NB:660-685; MIL:736 |
| 28 | Chip: **sequential cache read** `31` and cache read end `3F`, each arriving as command + two `00` address bytes; first `31` after `00..30` outputs the addressed page, each further `31`/`3F` the next page | NB:1254-1289 |
| 29 | Chip: STATUS `70` with bit 7 set (not write-protected), bit 6 ready, bit 0 fail | NB:459-465, 894, 1873-1881 |
| 30 | Chip: PROGRAM `80`+5 addr / data / `10`; ERASE `60`+3 addr / `D0`; a 1-byte program at column 2048 (mark bad) | NB:1851-1880, 2221-2227; MIL:794-796 |
| 31 | First-page byte 2048 of every block readable raw and `0xFF` for good blocks: 2048 probes at every boot | BBT:342-369, 383-454; MIL:726-740 |
| 32 | A valid environment (CRC32 over 128 KiB − 4) in a good block in 4 MiB..5 MiB that reads with fewer than 7 corrected bits per page — otherwise U-Boot erases 8 blocks and writes 64 pages at boot | ENV:270-306; ENVC:341-361; MIL:435-438 |
| 33 | DMA to arbitrary RAM addresses: the kernel load reads straight into `${loadaddr}` when 8-byte aligned; otherwise into the malloc'd `data_buf`; auxiliary always at `data_buf + 8192` | MIL:377-399, 1083-1094 |
| 34 | Not required: DMA_SENSE, READ_AND_COMPARE, COMPARE register behaviour, NANDLOCK, LOCK_CS, channel freeze, BCH STATUS0, any VERSION register, GPMI DEBUG, channels 1-8 running, chip selects other than 0 | HAL (whole file); DMA:169-178 |
