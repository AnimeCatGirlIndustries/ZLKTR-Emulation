# i.MX6 Quad boot ROM, NAND boot path: reference for a model

A digest made on 2026-11-14 for a model of the boot ROM that starts the deck's stock U-Boot
from a raw NAND image. It is an extract, not a spec: one reader, one pass. Check a line
against its source before building on it. It extends, and does not repeat,
[the unit's NAND](nand/unit.md#what-the-boot-partition-holds) and
boot and storage (xzii's `docs/boards/xdj-xz/boot-and-storage.md`). The sources are not in the
repository.

Every row says where it comes from:

| Mark | Means |
|---|---|
| RM | *i.MX 6Dual/6Quad Applications Processor Reference Manual*, Rev. 2, 06/2014, with section and printed page (the PDF page index equals the printed page) |
| FH, CFG, LDS, MK, ST, LL, CAL, BRD, MB | the vendor's U-Boot 2009.08, file and line (table in section 1) |
| MXS | `tools/mxsboot.c` of a newer U-Boot in another vendor package (section 1): an i.MX28 tool, used here only for the FCB and DBBT layouts and the Hamming code |
| unit | decoded on 2026-11-14 from the unit's boot partition: the raw pages (`mtd0.raw`, 2112 bytes a page) and the error-corrected read (`mtd0.bin`) |
| QEMU | QEMU 10.2.1 source, file and line |
| inferred | not stated by any source; the reasoning is given |

## 1. Sources

| Source | Where | What it settled |
|---|---|---|
| RM chapter 8, System Boot, pp. 371-451 | `../xz-vault/references/nxp-imx6/imx6dq-reference-manual-r2-part1.pdf` | boot modes, fuses and pin overrides, the NAND flow, the FCB and DBBT tables, the IVT, boot data, DCD, plugin interface, serial downloader, HAB when open, clocks and caches |
| RM chapter 5, Fusemap, pp. 337-349 | part 1 | fuse addresses (0x450, 0x460, 0x470), the NAND read command fuses; contradicts chapter 8 on row address cycles (section 2) |
| RM chapter 60, SRC, pp. 5068-5086 | `../xz-vault/references/nxp-imx6/imx6dq-reference-manual-r2-part2.pdf` | `SRC_SBMR1`, `SRC_SBMR2`, `SRC_GPR10` |
| FH: `board/freescale/mx6q_sabresd/flash_header.S` (996 lines) | `pioneerdj_xdj_xz/BUILD/u-boot-2009.08` in the XDJ-XZ GPL release, `../xz-vault/vendor/pioneer-dj/xdj-xz/gpl-sources/pioneerdj_xdj_xz.tar.bz2` | the image carries two IVTs and a plugin, not a DCD; what the plugin does |
| CFG: `include/configs/mx6q_sabresd.h` | same tree | `CONFIG_SD_PLUGINBOOT` is defined for every `CONFIG_PDJ` build, NAND included; header offset 0x400; no relocation |
| LDS: `board/freescale/mx6q_sabresd/u-boot.lds`; MK: `.../config.mk` | same tree | link order and `TEXT_BASE` 0x17800000 |
| ST: `cpu/arm_cortexa8/start.S`; LL: `board/freescale/mx6q_sabresd/lowlevel_init.S` | same tree | what U-Boot assumes at entry |
| CAL: `board/freescale/mx6q_sabresd/mmdc_calibration.S` (716 lines) | same tree | the DDR calibration the plugin runs, its polls and its failure path |
| BRD: `board/freescale/mx6q_sabresd/mx6q_sabresd.c` | same tree | U-Boot reads `SRC_SBMR1`, `SRC_SRSR` and an MMDC register the plugin wrote |
| MB: `make_boot` | `pioneerdj_xdj_xz/` in the same release | the NAND build is `mx6q_sabresd_config` with `-DCONFIG_FSL_ENV_IN_NAND -DCONFIG_PDJ=3`; output `u-boot.bin.nand`; no step writes it to NAND |
| MXS: `tools/mxsboot.c` | `../xz-vault/vendor/pioneer-dj/xdj-az/gpl-sources/unpacked-tree/u-boot/` (an identical file is in the XDJ-AN release, `../xz-vault/vendor/pioneer-dj/xdj-an/gpl-sources/`) | `struct mx28_nand_fcb`, `struct mx28_nand_dbbt`, the checksum, the (13,8) Hamming parity, the placement of FCB and parity in the raw page, kobs-ng's default layout |
| kobs-ng | not in any of the GPL releases in `../xz-vault/vendor/pioneer-dj/` | nothing. The XZ package's configuration selects it (`config/platform/imx/packages.lkc:81-88`, `.tmpconfig.h:124`) but ships no source. The stock Linux 3.0.101 tree has no FCB or DBBT definition |
| unit, raw | `../xz-vault/unit/xz-1/flash/20261114-nand-raw-01/mtd0.raw`, 3,244,032 bytes, 1536 pages | the FCB page as the ROM reads it, the DBBT page's raw form, which pages are programmed |
| unit, error-corrected | `../xz-vault/unit/xz-1/flash/stock-boot-kernel-env-capture/mtd0.bin`, 3,145,728 bytes | DBBT fields, IVTs, boot data, image length and hashes |
| QEMU 10.2.1 | `hw/arm/boot.c`, `hw/arm/fsl-imx6.c`, `hw/arm/sabrelite.c`, `hw/misc/imx6_src.c`, `include/hw/arm/fsl-imx6.h` | what reset leaves, what exists at the ROM and OCRAM addresses |
| Our machine | `tools/qemu/xdj-xz/board.c`, `tools/boot/probe-stock.py` | how U-Boot is started today |

## 2. Boot mode selection

### 2.1 What selects the path

| Item | Values | Comes from | Source |
|---|---|---|---|
| `BOOT_MODE[1:0]` | `00` boot from fuses; `01` serial downloader; `10` internal boot; `11` reserved | pins `BOOT_MODE1`, `BOOT_MODE0`, sampled on the rising edge of `POR_B`; later pin changes have no effect | RM 8.2.1 Table 8-1 p. 373 |
| `BT_FUSE_SEL` | with `BOOT_MODE` = `10`: 0 = the options marked "GPIO" are taken from pins, 1 = from fuses. With `BOOT_MODE` = `00`: 0 = go straight to the serial downloader, 1 = boot from fuses | fuse 0x460[4] | RM 8.2.3 p. 374, 8.2.5 p. 377, Table 8-4 p. 382, Table 5-9 p. 344 |
| `BOOT_CFG1[7:4]` | `1xxx` = raw NAND (others: `0000` EIM, `0010` SATA, `0011` serial ROM, `010x` SD, `011x` MMC) | fuse 0x450[7:4] or pins `EIM_DA7..4` | RM 8.5 Table 8-8 p. 388, Table 8-3 p. 381 |
| `BOOT_CFG1[5]` `BT_TOGGLEMODE` | 0 raw NAND, 1 toggle-mode NAND | fuse or pin `EIM_DA5` | RM Table 8-11 p. 392 |
| `BOOT_CFG1[4]` | 0 default pad settings, 1 use `PAD_SETTINGS` fuses (0x6D0[5:0]) | fuse or pin `EIM_DA4` | RM Table 8-11 p. 392 |
| `BOOT_CFG1[3:2]` number of devices | `00` 1, `01` 2, `10` 4, `11` reserved | fuse or pins `EIM_DA3..2` | RM Table 8-11 p. 392 |
| `BOOT_CFG1[1:0]` row address cycles | chapter 8: `00` 3, `01` 2, `10` 4, `11` 5. Chapter 5: `00` 3, `01` 4, `10` 5, `11` 6. The two tables disagree for every value but `00` | fuse or pins `EIM_DA1..0` | RM Table 8-11 p. 392; RM Table 5-9 p. 343 |
| `BOOT_CFG2[7:5]` | toggle mode preamble delay and read latency: `000` 16 GPMI clock cycles, `001`..`111` 1..7 | fuse 0x450[15:13] or pins `EIM_DA15..13` | RM Table 8-11 p. 392 |
| `BOOT_CFG2[4:3]` boot search count | `00` 2, `01` 2, `10` 4, `11` 8 | fuse or pins `EIM_DA12..11` | RM Table 8-11 p. 392 |
| `BOOT_CFG2[2:1]` pages in block | `00` 128, `01` 64, `10` 32, `11` 256 | fuse or pins `EIM_DA10..9` | RM Table 8-11 p. 392 |
| `BOOT_CFG2[0]` reset time | 0 = 12 ms, 1 = 22 ms (LBA NAND) | fuse or pin `EIM_DA8` | RM Table 8-11 p. 392 |
| `BOOT_CFG3[7]` | L1 instruction cache disabled by the ROM when 1 | fuse 0x450[23] or pin `EIM_A23` | RM Table 8-2 p. 379 |
| `BOOT_CFG3[6]` `BT_MMU_DISABLE` | MMU, L1 data cache and PL310 not used by the ROM when 1 | fuse or pin `EIM_A22` | RM Table 8-2 p. 379 |
| `BOOT_CFG3[2]` `BT_FREQ` | 0 = ARM 792 MHz, DDR 396 MHz, AXI 264 MHz; 1 = ARM 396, DDR 352, AXI 176 | fuse or pin `EIM_A18` | RM Table 8-2 p. 379 |
| `BOOT_CFG4[7]` | infinite loop at ROM start, for debug; ignored when `DIR_BT_DIS` = 1 and `FIELD_RETURN` = 0 | fuse or pin `EIM_EB3` | RM Table 8-2 p. 380 |
| `BOOT_CFG4[6]` | EEPROM recovery device enabled when 1 | fuse or pin `EIM_EB2` | RM 8.10 p. 448 |
| `NAND_READ_CMD_CODE1`, `2` | "First command word to be used for Nand read", "Second command word" | fuses 0x470[7:0], 0x470[15:8]; no pin | RM Table 5-10 p. 348 |
| `SEC_CONFIG[1:0]` | `01` open (shipped value), `1x` closed | fuses 0x440[1] and 0x460[1] | RM Table 8-2 p. 379, 60.7.6 p. 5081 |
| `WDOG_ENABLE` | watchdog used during the serial downloader when 1 | fuse 0x460[21] | RM Table 8-2 p. 380, Table 5-10 p. 347 |
| A "stride size" fuse | named in the search flowcharts ("Search Stride = Stride Size Fuse Value"); no fuse of that name is in Table 8-11, Table 5-9 or Table 5-10 | not stated | RM Fig. 8-5 p. 394, Fig. 8-6 p. 395 |

### 2.2 Where software reads it back

| Register | Address | Fields | Source |
|---|---|---|---|
| `SRC_SBMR1` | 0x020D8004, read-only | [7:0] `BOOT_CFG1`, [15:8] `BOOT_CFG2`, [23:16] `BOOT_CFG3`, [31:24] `BOOT_CFG4`; the value is the pins when the `gpio_bt_sel` fuse is clear, the fuses when set | RM 60.6.3.1 p. 5068, Fig. 60-6 p. 5069, 60.7.2 p. 5074 |
| `SRC_SBMR2` | 0x020D801C, read-only | [25:24] `BMOD[1:0]`, the latched `BOOT_MODE`; [4] `BT_FUSE_SEL`; [3] `DIR_BT_DIS`; [1:0] `SEC_CONFIG[1:0]` | RM 60.7.6 pp. 5080-5081 |
| `SRC_GPR10` | 0x020D8044, read-write, kept across a warm reset | [30] `PERSIST_SECONDARY_BOOT`; [29] `PERSIST_BLOCK_REWRITE`; [27:25] error status of cores 3..1 | RM 8.4.7 Table 8-7 p. 387; 60.7.16 p. 5085 ("Reset only by POR") |
| `OCOTP_CFG4`, `OCOTP_CFG5` | 0x021BC450, 0x021BC460 | the shadow of fuse words 0x450 (`BOOT_CFG1..4`) and 0x460 | RM part 2 memory map, pp. 4044-4045 |

The stock U-Boot reads `SRC_SBMR1` once: bits [7:4] of 8 to 15 make its boot device "NAND",
0 makes it "NOR" (or "ONE NAND" with bit 3 set) (BRD:135-169, printed at BRD:2504). It
reads `SRC_SRSR` (0x020D8008) to print the reset cause: 0x1 "POR", 0x9 "RST", 0x10 or 0x11
"WDOG" (BRD:2488-2501).

### 2.3 The XZ

| Item | Value | Source |
|---|---|---|
| `BOOT_MODE[1:0]` | `10`, internal boot. The board's other strap positions: `01` serial downloader, `00` fuses | service manual, sheet 9/15, as recorded in hardware.md (xzii's `docs/boards/xdj-xz/hardware.md`) |
| `OCOTP_CFG5` (fuse word 0x460) | `0x0`, read on the unit | stock-software.md (xzii's `docs/boards/xdj-xz/stock-software.md`, secure boot open) |
| So: `BT_FUSE_SEL` | 0: the boot options come from the pins | inferred from the row above and RM Table 5-9 p. 344 (bit 4 of 0x460) |
| So: `SEC_CONFIG[1]`, `DIR_BT_DIS`, `WDOG_ENABLE` | 0, 0, 0: open; no watchdog in the serial downloader | inferred the same way (bits 1, 3, 21) |
| `BOOT_CFG` pins | a boot configuration table on MAIN 7/15 with two unfitted DIP switch footprints that turn the NAND straps into the SD card ones | service manual, as recorded in hardware.md (xzii's `docs/boards/xdj-xz/hardware.md`); the resistor values have not been transcribed |
| `BOOT_CFG1` as it must be | bit 7 = 1 (NAND); bit 5 = 0 (raw); bits [1:0] = `00` (3 row cycles: the chip takes 2 column and 3 row address cycles, [chip.md](nand/chip.md)) | inferred: the unit boots from this chip |
| `BOOT_CFG2[2:1]` as it must be | `01` (64 pages a block) if the ROM uses it for the search stride (section 3, step 6) | inferred |
| Boot search count | not known. The unit has four FCB copies; 2, 4 or 8 all find the first | unit; open |
| `SRC_SBMR1`, `SRC_SBMR2`, `OCOTP_CFG4` on the unit | not read | open (section 9) |

## 3. The NAND boot flow

"manual" means the RM states the step; "inferred" means it does not and the row says why.
The RM names no NAND command code anywhere in chapter 8.

| # | Step | Detail | Basis |
|---|---|---|---|
| 1 | Reset entry | check the core number (MPIDR) and the reset type. Core 0 after a normal reset goes on; a wake from low power jumps to `PERSISTENT_ENTRY0` (`SRC_GPR1`); cores 1 to 3 jump to their `PERSISTENT_ENTRY` | manual: RM 8.1 p. 372, Fig. 8-1 p. 374 |
| 2 | Boot mode | section 2. `01`: serial downloader at once. `10` or `00` with `BT_FUSE_SEL`: internal boot | manual: RM 8.2 pp. 373-377 |
| 3 | Clocks | PLL1 792 MHz, PLL2 528 MHz, PLL3 480 MHz; ARM 792 MHz, AHB 132 MHz, IPG 66 MHz with `BT_FREQ` = 0. The clocks of Table 8-6 are gated off except the boot device's | manual: RM 8.4.3 Tables 8-5, 8-6 pp. 384-385 |
| 4 | GPMI and BCH clock | raw NAND: source PLL3, 24 MHz (toggle mode: PLL2 PFD4, 66 MHz) | manual: RM 8.5.2.6.1 p. 400 |
| 5 | Pads | `NANDF_CLE`, `NANDF_ALE`, `NANDF_WP_B`, `NANDF_RB0`, `NANDF_CS0..3`, `NANDF_D0..7` at ALT0; `SD4_CMD` (RD_N) and `SD4_CLK` (WR_N) at ALT1; `SD4_DAT0` (DQS) at ALT2. Boot is on chip select 0 only | manual: RM 8.5.2.8 Table 8-14 pp. 403-404 |
| 6 | Chip reset | the fuse table has a "Reset time" of 12 ms (22 ms for LBA NAND), so the ROM resets the chip and waits. The command (FFh) is not named | fuse: manual, RM Table 8-11 p. 392; the command: inferred |
| 7 | FCB search | current page = 0; read; if not a valid FCB, add the search stride and read again, until the search count (`BOOT_CFG2[4:3]`: 2, 2, 4 or 8) of reads is used up. The flowchart box says "Read 4K, ReadCount++" | manual: RM 8.5.2.2 p. 393, Fig. 8-5 p. 394 |
| 7a | How the FCB page is read | "Driver reads raw 2112 bytes of first sector and runs through software ECC engine": no BCH, safe timings | manual: RM 8.5.2.2 p. 393 |
| 7b | The search stride | "Stride Size Fuse Value": no such fuse is documented. Taken to be the pages-in-block value (`BOOT_CFG2[2:1]`): the FCB "should be present at each search stride", "the search area should span over at least two NAND blocks", and the unit's four copies are 64 pages apart, as is `STRIDE_PAGES` in the tool | text: RM 8.5.2.3 p. 396; unit; MXS:26; the equality: inferred |
| 7c | The read command and address | the command words can be set by the `NAND_READ_CMD_CODE1`, `2` fuses; what is used when they are not blown is not stated. Taken to be 00h, then 2 column and `BOOT_CFG1[1:0]` row address cycles, then 30h, then wait for ready | fuses: manual, RM Table 5-10 p. 348; the rest: inferred |
| 7d | A valid FCB | the Hamming check passes and the fingerprint matches. Whether the ROM also checks the checksum word or the version is not stated | manual: RM 8.5.2.2 p. 393; the silence: open |
| 8 | No FCB | "the NAND driver responds with an error and the boot ROM enters into serial download mode"; the flowchart's box reads "Recovery Device/Serial Loader" | manual: RM 8.5.2.2 p. 393, Fig. 8-5; RM 8.10 p. 448 |
| 9 | Apply the FCB | load the timings (the ROM uses only `data_setup`, `data_hold`, `address_setup`, `dsample_time`); program the BCH page layout from the ECC fields; `BCHType` chooses BCH20 or BCH40 | manual: RM 8.5.2.2 p. 393, Table 8-12 pp. 396-398 |
| 10 | DBBT search | if `DBBTSearchAreaStartAddress` is 0 the ROM assumes no bad blocks. Otherwise: current page = that address, same stride, search count fixed at 4; "Is Valid DBBT?"; found: "Copy to IRAM" | manual: RM 8.5.2.2 pp. 394-395, Fig. 8-6 |
| 10a | How a DBBT page is read | with BCH in the FCB's layout: the unit's DBBT pages are stored in that layout (section 5) | inferred from the unit |
| 10b | DBBT not found | the flowchart ends at "DBBT Not Found"; what the ROM then does is not stated | open |
| 11 | Choose the copy | `PERSIST_SECONDARY_BOOT` (`SRC_GPR10[30]`) clear: `Firmware1_startingPage`; set: `Firmware2_startingPage` | manual: RM 8.4.7 Table 8-7 p. 387, Fig. 8-1 ("primary or secondary depending on persistent bit"), 8.5.2.2 p. 393 |
| 12 | Read the initial load region | 4 KiB from the start of the firmware: 2 pages of 2048. The IVT is at offset 0x400 in it | manual: RM 8.7.1 Table 8-28 p. 431 |
| 12a | Each firmware page | read through BCH; then the byte at `BadBlockMarkerByte` (bit offset `BadBlockMarkerStartBit`) of the page data is swapped with the first metadata byte, unless `DISBBM` is 1 | manual: RM Table 8-12 pp. 397-398, 8.5.2.5 p. 399, 8.5.2.7.2 p. 403 |
| 12b | Where the initial load region is put | not stated. The ROM's free OCRAM is 0x00907000 to 0x00937FFF | open; RM Fig. 8-3 p. 383 |
| 13 | Read the IVT | header tag 0xD1, length 0x0020 (big-endian), version 0x40 or 0x41; then `entry`, `dcd`, `boot data`, `self`, `csf` | manual: RM 8.7.1.1 Tables 8-29, 8-30 pp. 432-433 |
| 14 | DCD | if `dcd` is not null the ROM interprets it; at most 1768 bytes; targets limited to Table 8-37. That it runs before the rest of the image is loaded is the purpose stated ("components such as DDR require some sequence of register programming ... before it is ready to be used") | manual: RM 8.7.2 pp. 433-438; the order: inferred |
| 15 | Load the image | `boot data.length` bytes to `boot data.start`. The destination of file offset 0 is `boot data.start`; `self` minus 0x400 equals it in both of the unit's IVTs | fields: manual, RM 8.7.1.2 Table 8-31 p. 433; the arithmetic: inferred |
| 15a | Bad blocks while loading | "at the block boundary, the Bad Block table is searched for a match to the next block ... If a match is found, the block must be skipped and the next block checked". With no table ("start page is null") the ROM checks the factory marker: one spare byte in the first 3 or last 3 pages of a block, 0xFF good | manual: RM 8.5.2.5 p. 399 |
| 15b | `DISBB_Search` | FCB offset 216: "Disable the badblock search function when reading the firmware, only using DBBT". Which search it disables when a DBBT exists is not clearer than that | manual: RM Table 8-12 p. 398; open |
| 15c | Uncorrectable page, first copy | set `PERSIST_SECONDARY_BOOT`, software reset; the second copy is used after the reset | manual: RM 8.5.2.2 p. 395 |
| 15d | Uncorrectable page, second copy | "the boot ROM will go to serial loader" | manual: RM 8.5.2.2 p. 396 |
| 15e | Many corrected bits | "monitors the ECC correction threshold and sets the `PERSIST_BLOCK_REWRITE` persistent bit if the threshold exceeds the maximum ECC correction ability". The threshold's value is not stated | manual: RM 8.5.2.2 p. 395; the value: open |
| 16 | Authenticate | open device: HAB runs, errors are logged and ignored. With `csf` null and `SEC_CONFIG` open, enabling the MMU "has no impact on the boot performance" | manual: RM 8.2.6 p. 377, 8.4.4 p. 386 |
| 17 | Plugin | if `boot data.plugin` is 1 the ROM calls `entry` as `plugin_download_f(void **start, size_t *bytes, UINT32 *ivt_offset)`; return 1 is success, 0 failure. On return `*start` is the image load address, `*bytes` its size, `*ivt_offset` the offset of the next IVT from `*start`. "The function must initialize the boot device and copy the program image to the final location". The ROM then authenticates the program image | manual: RM 8.8 pp. 438-439 |
| 17a | A plugin that returns 0 | not stated; "any error" in internal boot goes to the serial downloader | manual for the general rule: RM 8.2.5 p. 376; this case: inferred |
| 18 | Second IVT | read at `*start + *ivt_offset`; its boot data has plugin 0 | inferred from RM 8.8 and the vendor's image (section 6) |
| 19 | Jump | to the `entry` of the last IVT | manual: RM 8.2.5 p. 376 |

Fallback order, all from the rows above: next FCB copy, up to the search count; first
firmware copy; second firmware copy after a software reset; the recovery device if
`BOOT_CFG4[6]` is set (RM 8.10 p. 448; not the XZ's case so far as known); the serial
downloader.

### 3.1 The serial downloader

| Item | Value | Source |
|---|---|---|
| Entered | `BOOT_MODE` = `01`; `BOOT_MODE` = `00` with `BT_FUSE_SEL` = 0; any error in internal boot; and the RAM exception vectors point at it during the boot of core 0 | RM 8.2.3 p. 374, 8.2.5 p. 376, 8.4.5 p. 386 |
| Port | USB OTG1 only, high speed, HID class | RM 8.9.1 pp. 440-441 |
| Identity | vendor 0x15A2, product 0x0054; HID report 3 answers 0x56787856 on an open device, 0x12343412 closed | RM Tables 8-43, 8-44 p. 441 |
| Watchdog | WDOG1 at 32 s only if `WDOG_ENABLE` = 1; then a reset when no USB activity. Otherwise it polls for ever | RM 8.2.4 pp. 375-376, 8.9 pp. 439-440 |
| Commands | READ REGISTER, WRITE REGISTER, WRITE_FILE, ERROR_STATUS, DCD WRITE, JUMP ADDRESS | RM 8.9.2 pp. 442-448 |

## 4. The FCB

### 4.1 The page on flash

The FCB page is not in the BCH layout of the other pages. On this SoC it is Hamming coded,
and three things say so:

| Evidence | Source |
|---|---|
| "The FCB data structure is protected using software ECC (SEC-DED Hamming Codes). Driver reads raw 2112 bytes of first sector" | RM 8.5.2.2 p. 393 |
| The unit's raw page 0 holds the FCB in clear from byte 12 and, from byte 524, one parity byte per data byte. All 512 parity bytes equal the (13,8) parity of MXS:332-353 computed from the data byte before them (31 of the 512 data bytes are non-zero, 31 parity bytes are non-zero, none has a bit above bit 4). Nothing else in the page is programmed to a non-zero value | unit |
| The page does not decode with the firmware's BCH layout | [the unit's NAND](nand/unit.md#against-the-units-raw-pages) |

| Raw page bytes | Holds | Source |
|---|---|---|
| 0 to 11 | zero | unit; MXS:372-373 ("FCB is at offset 12") |
| 12 to 523 | the FCB, 512 bytes, fields below, zero after field offset 219 | unit; MXS:373 |
| 524 to 1035 | parity: byte 524 + i is the parity of byte 12 + i, in bits [4:0] | unit; MXS:375-380 ("ECC is at offset 12 + 512") |
| 1036 to 2047 | zero | unit |
| 2048 to 2111 (spare) | 0xFF, all 64. The first spare byte is the factory bad-block mark, left good | unit; MXS:398-400 |

The parity of a data byte `b` (bit 7 is the top bit), from MXS:332-353, confirmed on the
unit:

| Parity bit | XOR of data bits |
|---|---|
| 0 | 6, 5, 3, 2 |
| 1 | 7, 5, 4, 2, 1 |
| 2 | 7, 6, 5, 1, 0 |
| 3 | 7, 4, 3, 0 |
| 4 | 6, 4, 3, 2, 1, 0 |

The tool writes parity only for the bytes of its structure (MXS:379); the unit's page has
the code's parity (zero) for the zero bytes after it, so the two cannot be told apart
here. How the ROM corrects a single-bit error and what it does with a double-bit error in
one 13-bit word is not in any source: the RM says only SEC-DED.

Copies on the unit: raw pages 0, 64, 128 and 192 (the first page of blocks 0 to 3), byte
for byte identical over all 2112 bytes, SHA-256
`5701cc8c31438d055d79b8edb2e7d858d8a3583d7952b1155aebd29666b9e8b0`; the other pages of
those blocks are erased. That is the tool's layout: a copy every `STRIDE_PAGES` = 64 pages,
`STRIDE_COUNT` = 4 of them (MXS:26-27, 396-401).

Through the stock driver's error-corrected read the same page shows the FCB from data byte
2 (raw byte 12 less the 10 metadata bytes), intact for the first block's worth only.

### 4.2 The fields

Offsets are from the start of the FCB (raw page byte 12). All words are little-endian.
"ROM" says whether the RM states the ROM uses the field. Names are the RM's; the
structure in MXS:58-101 agrees to offset 135 and ends there.

| Offset | Size | Name | Meaning | ROM | Unit's value |
|---|---|---|---|---|---|
| 0 | 4 | Checksum (RM: "Reserved for Fingerprint #1 (Checksum)") | the inverted sum of bytes 4 to 511 (MXS:226-235, 370) | not stated | 0xFFFFFBF8; equals the value computed from the unit's bytes |
| 4 | 4 | FingerPrint | the RM gives "0x4E434220, in ascii FCB" (those bytes spell "NCB"); the tool writes 0x20424346 (MXS:254) | yes | 0x20424346: bytes `46 43 42 20`, "FCB " |
| 8 | 4 | Version | RM: 0x00000001; the tool writes 0x01000000 (MXS:255) | not stated | 0x01000000: bytes `00 00 00 01` |
| 12 | 1 | m_NANDTiming[0] data_setup | GPMI timing | yes | 80 |
| 13 | 1 | [1] data_hold | | yes | 60 |
| 14 | 1 | [2] address_setup | | yes | 25 |
| 15 | 1 | [3] dsample_time | | yes | 6 |
| 16 | 4 | [4..7] nand_timing_state, REA, RLOH, RHOH | "ROM only uses first 4 parameters" | no | 0, 0, 0, 0 |
| 20 | 4 | PageDataSize | data bytes in a page | yes | 2048 |
| 24 | 4 | TotalPageSize | bytes in a page with spare | yes | 2112 |
| 28 | 4 | SectorsPerBlock | pages in a block | yes | 64 |
| 32 | 4 | NumberOfNANDs | | no | 0 |
| 36 | 4 | TotalInternalDie | | no | 0 |
| 40 | 4 | CellType | | no | 0 |
| 44 | 4 | EccBlockNEccType | "Value from 0 to 16 used to set BCH Error Correction level 0, 2, 4, .. or 40" for blocks N: half the strength | yes | 4 (BCH 8) |
| 48 | 4 | EccBlock0Size | size of block 0 | yes | 512 |
| 52 | 4 | EccBlockNSize | size of blocks N | yes | 512 |
| 56 | 4 | EccBlock0EccType | as offset 44, for block 0 | yes | 4 (BCH 8) |
| 60 | 4 | MetadataBytes | metadata bytes at the start of the page | yes | 10 |
| 64 | 4 | NumEccBlocksPerPage | blocks N, not counting block 0 | yes | 3 |
| 68 | 4 | EccBlockNEccLevelSDK | | no | 0 |
| 72 | 4 | EccBlock0SizeSDK | | no | 0 |
| 76 | 4 | EccBlockNSizeSDK | | no | 0 |
| 80 | 4 | EccBlock0EccLevelSDK | | no | 0 |
| 84 | 4 | NumEccBlocksPerPageSDK | | no | 0 |
| 88 | 4 | MetadataBytesSDK | | no | 0 |
| 92 | 4 | EraseThreshold | | no | 0 |
| 96 | 4 | not in the RM's table (it jumps from 92 to 104); `boot_patch` in MXS:91 | | not stated | 0 |
| 100 | 4 | not in the RM's table; `patch_sectors` in MXS:92 | | not stated | 0 |
| 104 | 4 | Firmware1_startingPage | page of the first copy | yes | 512 (byte 0x100000) |
| 108 | 4 | Firmware2_startingPage | page of the second copy | yes | 1024 (byte 0x200000) |
| 112 | 4 | PagesInFirmware1 | "Size of first copy of firmware in pages" | yes | 113 |
| 116 | 4 | PagesInFirmware2 | the same, second copy | yes | 113 |
| 120 | 4 | DBBTSearchAreaStartAddress | page of the DBBT search area; 0 means no bad blocks | yes | 256 |
| 124 | 4 | BadBlockMarkerByte | offset in the page's data of the byte swapped with metadata byte 0 | yes | 1999 |
| 128 | 4 | BadBlockMarkerStartBit | bit offset within that byte | yes | 0 |
| 132 | 4 | BBMarkerPhysicalOffset | where the maker leaves the mark in the raw page | yes | 2048 |
| 136 | 4 | BCHType | 0 = BCH20, 1 = BCH40 | yes | 0 |
| 140 | 4 | TMTiming2_ReadLatency | toggle mode | toggle only | 0 |
| 144 | 4 | TMTiming2_PreambleDelay | toggle mode | toggle only | 0 |
| 148 | 4 | TMTiming2_CEDelay | toggle mode | toggle only | 0 |
| 152 | 4 | TMTiming2_PostambleDelay | toggle mode | toggle only | 0 |
| 156 | 4 | TMTiming2_CmdAddPause | toggle mode | toggle only | 0 |
| 160 | 4 | TMTiming2_DataPause | toggle mode | toggle only | 0 |
| 164 | 4 | TMSpeed | toggle mode GPMI clock. Table 8-12 says 0 = 33 MHz, 1 = 40, 2 = 66; 8.5.2.6.3 says 0 = 24 MHz up to 9 = 200 | toggle only | 0 |
| 168 | 4 | TMTiming1_BusyTimeout | toggle mode | toggle only | 0 |
| 172 | 4 | DISBBM | 0: the ROM swaps the marker byte after each BCH page read; 1: it does not | yes | 0 |
| 176 | 4 | BBMark_spare_offset | "The offset in mata data place which stores the data in Bad block marker place" | not clear | 0 |
| 180 | 4 | Onfi_sync_enable | ONFI synchronous mode | yes | 0 |
| 184 | 4 | Onfi_sync_speed | 0 = 24 MHz up to 9 = 200 MHz | sync only | 0 |
| 188 | 28 | Onfi_syncNANDData | seven words of synchronous timing | sync only | all 0 |
| 216 | 4 | DISBB_Search | section 3, step 15b | yes | 0 |
| 220 | 292 | not defined | | | all 0 |

Sources: RM 8.5.2.3 Table 8-12 pp. 396-398; values from the unit's raw page 0.

Two readings of the unit's values against the sources:

| Point | Detail |
|---|---|
| The values are the tool's defaults | timings 80, 60, 25, 6 (MXS:261-264, "default values as found in kobs-ng"); metadata 10; ECC type = strength / 2; firmware at twice the control block area and 1 MiB later (MXS:296-298: pages 512 and 1024); DBBT area at `STRIDE_PAGES * STRIDE_COUNT` = 256 (MXS:305) |
| The layout fits the RM's rule | 10 + 4 x 512 + (8 x 13 x 4) / 8 = 2110 bytes, within 2112 (RM 8.5.2.7.1 p. 402). The mark's place, byte 1999 bit 0, is the data position that lands on raw byte 2048 (RM Fig. 8-7 p. 400; MXS:163-224) |

## 5. The DBBT as the unit has it

| Item | Value | Source |
|---|---|---|
| Where | the first page of blocks 4 to 7: pages 256, 320, 384, 448; four copies, identical; the other pages of those blocks are erased | unit |
| Raw form | the firmware's BCH layout, not the FCB's: raw byte 0 is the data byte moved out of the mark's way (0x00 here), raw bytes 1 to 9 are 0xFF (the rest of the metadata, never written), the data starts at raw byte 10, parity follows each block, spare byte 2048 reads 0xFF. Raw page SHA-256 `1ff26b9a70443262e6e55201a27572e7111efc1be0c9cdf8c6460defdde738b2` | unit |
| Offset 0, reserved (`checksum` in MXS:104) | 0 | unit |
| Offset 4, FingerPrint | 0x54424244: bytes `44 42 42 54`, "DBBT". The RM gives 0x44424254; the tool writes 0x54424244 (MXS:326) | unit; RM Table 8-13 p. 399 |
| Offset 8, Version | 0x01000000: bytes `00 00 00 01`. The RM gives 0x00000001; the tool's source assigns 0x1 (MXS:327), which is not what the unit holds | unit |
| Offset 12, reserved (`number_bb` in MXS:107) | 0 | unit |
| Offset 16, DBBT_NUM_OF_PAGES (`number_2k_pages_bb` in MXS:108) | 0 | unit |
| Offset 20 to 2047 | zero | unit |
| The table proper | the RM puts it 4 pages on: at byte `4*PageSize` a reserved word, at `+4` the number of entries, from `+8` the bad block numbers. On the unit pages 260, 324, 388 and 452 are erased: there is no table page | RM 8.5.2.4 Table 8-13 p. 399; unit |
| So | a header that says zero pages, and no entries: no block is skipped | unit |
| Bad-block marks in `boot` | the first spare byte of the first page of each of the 24 blocks reads 0xFF | unit |

## 6. The image

### 6.1 What is on flash

| Item | Value | Source |
|---|---|---|
| Copies | pages 512 to 625 and 1024 to 1137: 114 pages each (233,472 bytes), then erased pages | unit |
| The two copies | identical through error correction over all 114 pages. Raw, they differ in one bit: page 59 of the copy, raw byte 1198, bit 5: a wrong cell in one of them, corrected by BCH | unit |
| Content | the vendor's `u-boot.bin` from its first byte: word 0 is a branch (`b _start`, FH:111-112), bytes 4 to 0x3FF are zero, the first IVT is at 0x400 (`.org CONFIG_FLASH_HEADER_OFFSET`, FH:113; CFG:72). No padding is added in front | unit; FH |
| Last non-zero byte | offset 0x38693; zero from 0x38694 to the end of page 113 (0x38FFF) | unit |
| Binary length | 0x38698 = 231,064 bytes: the second boot data's length less 0x400 (FH:167). 112.8 pages: 113 pages, which is the FCB's `PagesInFirmware` | inferred from FH:167 and the unit |
| Length the ROM is told | 0x38A98 = 232,088 bytes (second boot data; the plugin's `COPY_SIZE`). 113.3 pages: 114 pages, which is what is programmed | unit; FH:167, 976 |
| So the 113 against 114 in the NAND plan | the FCB counts the file; the boot data adds the 0x400 header offset to a file that already contains it, and the writer programmed a zero-filled 114th page. What wrote it that way is not known | inferred |
| SHA-256, first 0x38A98 bytes | `c7638832f55cb4c410887956f7a5689890af9ef93ef7e9e1159e48cbe99a6ef8` (equal to the capture's `u-boot.bin`) | unit |
| SHA-256, first 0x1000 bytes (the initial load region) | `8979e692826d89ce4c3c7fe9c7ce044d43891c7fb67f384d3943d6a3966bf4ee` | unit |
| SHA-256, first 0x4000 bytes (what the first boot data loads) | `05a5db87b70333479ab2b3c38978888297799e58c087c5029afac2d1c6205723` | unit |
| SHA-256, all 114 pages | `3ac541e668e7b540da605b293bbc7aaf5770b397ce4795fd2a1f2348b87ff936` | unit |

### 6.2 It is a plugin image, with no DCD

`flash_header.S` has three header variants. The one built is the second, because the board
header defines `CONFIG_SD_PLUGINBOOT` under `CONFIG_PDJ` with no further condition (CFG:38,
44) and nothing in the tree defines `CONFIG_NANDBOOT` or `CONFIG_NAND_BASEADR`. The name
says SD; the NAND build uses it all the same, and the unit's bytes confirm it.

| Variant | Condition | In the unit's image |
|---|---|---|
| One IVT at `CONFIG_NAND_BASEADR`, with a DCD | `CONFIG_NANDBOOT && CONFIG_PDJ` (FH:115-128) | no |
| Two IVTs and a plugin | `CONFIG_SD_PLUGINBOOT && CONFIG_PDJ` (FH:130-168) | yes |
| One IVT at `TEXT_BASE`, with a DCD of 85 writes (`dcd_hdr` 0x40B002D2, FH:423-424) | otherwise (FH:170-191) | no |

First IVT and boot data, at image offset 0x400:

| Offset | Field | Unit's value | The source says | Source |
|---|---|---|---|---|
| 0x400 | header | 0x402000D1: tag 0xD1, length 0x0020, version 0x40 | the same | FH:141; RM Table 8-30 p. 433 |
| 0x404 | entry | 0x00907458 | `IRAM_FREE_START + (plugin_start - origin)`: the plugin, "address after the second IVT table" | FH:142 |
| 0x408 | reserved1 | 0 | 0 | FH:143 |
| 0x40C | dcd | 0 | 0: no DCD | FH:144 |
| 0x410 | boot data | 0x00907420 | `IRAM_FREE_START + (boot_data - origin)` | FH:145 |
| 0x414 | self | 0x00907400 | `IRAM_FREE_START + (ivt_header - origin)` | FH:146 |
| 0x418 | csf | 0 | 0 | FH:147 |
| 0x41C | reserved2 | 0 | 0 | FH:148 |
| 0x420 | boot data: start | 0x00907000 | `IRAM_FREE_START` (CFG:49): the start of the ROM's free OCRAM | FH:150; RM Fig. 8-3 p. 383 |
| 0x424 | boot data: length | 0x4000 (16 KiB, 8 pages) | "plugin can be upto 16KB in size" | FH:151 |
| 0x428 | boot data: plugin | 1 | "Enable plugin flag" | FH:154 |

Second IVT and boot data, at image offset 0x42C:

| Offset | Field | Unit's value | The source says | Source |
|---|---|---|---|---|
| 0x42C | header | 0x402000D1 | the same | FH:157 |
| 0x430 | entry | 0x17800B40 | `_start`, "Entry point for uboot": the first word of `start.o`, linked straight after the flash header | FH:158; LDS:41-42; ST:37 |
| 0x434 | reserved1 | 0 | 0 | FH:159 |
| 0x438 | dcd | 0 | 0 | FH:160 |
| 0x43C | boot data | 0x1780044C | `boot_data2` | FH:161 |
| 0x440 | self | 0x1780042C | `ivt2_header` | FH:162 |
| 0x444 | csf | 0 | 0 | FH:163 |
| 0x448 | reserved2 | 0 | 0 | FH:164 |
| 0x44C | boot data: start | 0x17800000 | `TEXT_BASE`, 0x17800000 under `CONFIG_PDJ` | FH:166; MK:5-10 |
| 0x450 | boot data: length | 0x38A98 | `_end_of_copy - TEXT_BASE + CONFIG_FLASH_HEADER_OFFSET` | FH:167; LDS:70 |
| 0x454 | boot data: plugin | 0 | 0 | FH:168 |
| 0x458 | the plugin's first instruction | a push of r0-r4 and lr | `plugin_start` | FH:408-410 |

The plugin's parameter words, near its end:

| Image offset | Word | Unit's value | Source |
|---|---|---|---|
| 0x978 | `DDR_DEST_ADDR` | 0x17800000 | FH:975 |
| 0x97C | `COPY_SIZE` | 0x38A98 | FH:976 |
| 0x980, 0x984, 0x988 | `BOOT_DATA`: start, length, plugin | 0x17800000, 0x38A98, 0 | FH:977-979 |

### 6.3 What the plugin does

Read from the source; not run. Under `CONFIG_SD_PLUGINBOOT` the macro that would emit a DCD
entry emits three instructions that perform the write (FH:34-39), so the DDR set-up is
code.

| # | Action | Source |
|---|---|---|
| 1 | save r0-r4 and lr: r0, r1, r2 are the ROM's three pointer arguments | FH:410 |
| 2 | write the DDR pad and MMDC registers: IOMUXC at 0x020E0000, MMDC0 at 0x021B0000, MMDC1 at 0x021B4000. The `CONFIG_PDJ >= 3` values are the XZ's: 1 GB as two 4 Gbit parts, chip select 0 ending at 1024 MB, 15 row bits, 10 column bits, 32-bit bus (`MDASP` 0x27, `MDCTL` 0x84190000), then the mode-register commands headed "Initialize 1GB DDR3" | FH:427-738; the XZ lines FH:662-669, 694-699 |
| 3 | for calibration, switch off the power-down timers (`MDPDC`, `MAPSR`) | FH:721-730 |
| 4 | calibrate (`CONFIG_CALIBRATION`; write levelling is commented out, CFG:51-52): call `mmdc_calibration` up to `CONFIG_DDRCAB_NUM` = 5 times until it returns 0; after five failures write fixed delay values instead | FH:828-912; CFG:54 |
| 4a | inside the calibration: polls of MMDC0 registers, each with a count limit of `CONFIG_CALIB_TIMEOUT` = 5 delays: bit 14 of offset 0x1C set (configuration acknowledge), the busy bit of 0x894 clear, bit 31 of 0x83C clear (FIFO reset), then the DQS gating (0x83C), read delay (0x860) and write delay (0x864) calibrations | CAL:17-49, 205-233, 253-278, 294-464; CFG:55 |
| 4b | a poll that times out resets the SoC: it writes 4 to WDOG1's control register | CAL:159-162, and each `*_timeout` label |
| 4c | with `CONFIG_CALIB_DEBUG` (CFG:53) the attempt count and failure flags are left in MMDC0 and MMDC1 offset 0x440; U-Boot reads MMDC0's back | FH:877-902; BRD:2093-2094 |
| 5 | call a ROM function, `pu_irom_hwcnfg_setup(void **start, size_t *bytes, const void *boot_data)`, with pointers to `DDR_DEST_ADDR`, `COPY_SIZE` and `BOOT_DATA`: "This function is used to copy data from the storage media into DDR" | FH:914-926 |
| 5a | how it finds the function: read the word at ROM address 0x48 (the ROM version); if it is 0x12 or more use the API table at 0xC4, else at 0xC0; the function pointer is the word at table + 8 | FH:132-138, 933-941 |
| 6 | restore the registers; store `DDR_DEST_ADDR` through the ROM's first pointer, `COPY_SIZE` through the second, 0x400 + 0x2C = 0x42C through the third; return 1 | FH:959-973 |

The RM agrees on the tables' addresses: the ROM API vector table is at 0xC0 on silicon
before revision 1.3 and 0xC4 from 1.3 (RM 8.12.1 Table 8-69 p. 451). The source's
threshold constant is named for another chip (`ROM_VERSION_TO12`, used with
`ROM_API_TABLE_BASE_ADDR_MX6DL_TO12`, while `..._MX6DQ_TO15` is defined and unused,
FH:133-138). The unit's kernel reports revision `63715` (capture (xzii's `docs/components/bench/spec/boot-rehearsal.md`),
`cpuinfo.txt`), read here as silicon 1.5: inferred. The RM documents neither the function
nor the table's contents.

So on the deck the sequence is: the ROM loads 16 KiB to OCRAM at 0x00907000, runs the
plugin at 0x00907458, the plugin brings up DDR and has the ROM copy 0x38A98 bytes of the
same firmware to 0x17800000, and the ROM enters U-Boot at 0x17800B40 through the IVT at
0x1780042C.

### 6.4 DCD, for completeness

The unit's image has none. The format, should a model interpret one:

| Item | Value | Source |
|---|---|---|
| Header | tag 0xD2, 2-byte big-endian length including the header, version 0x41 (the vendor's unused variants write 0x40, FH:196, 423) | RM 8.7.2 Table 8-33 p. 434 |
| Limit | 1768 bytes | RM 8.7.2 p. 433 |
| Write data, tag 0xCC | parameter byte: bits [2:0] width 1, 2 or 4; bit 3 mask; bit 4 set. Then address and value pairs, big-endian. Mask 0: write the value; mask 1, set 0: clear the bits; mask 1, set 1: set the bits. A misaligned address, an over-wide value or an address outside the allowed ranges and none of the command's values is written | RM 8.7.2.1 pp. 434-435 |
| Allowed targets | IOMUXC 0x020E0000-0x020E3FFF; CCM 0x020C4000-0x020C7FFF; ANADIG 0x020C8000-0x020C8FFF; MMDC 0x021B0000-0x021B7FFF; free OCRAM 0x00907000-0x00937FF0; EIM memory 0x08000000-0x0FFEFFFF; EIM registers 0x021B8000-0x021BBFFF; DDR 0x10000000-0xFFFFFFFF | RM Table 8-37 pp. 435-436 |
| Check data, tag 0xCF | address, mask, optional count; polls until the condition holds or the count is used; no count polls for ever; count 0 is a no-op. Conditions by mask and set bits: all clear, all set, any clear, any set | RM 8.7.2.2 pp. 436-437 |
| NOP, tag 0xC0 | length 4 | RM 8.7.2.3 p. 437 |
| Unlock, tag 0xB2 | engine and values; not allowed on a closed device | RM 8.7.2.4 pp. 437-438 |

## 7. The state at the jump

### 7.1 What the manual states

The RM has no section on the state handed to the image. These are the statements that
bear on it.

| Item | State | Source |
|---|---|---|
| Register contents (r0 and the rest), CPU mode, stack pointer | not stated | open |
| Interrupts | "disabled during boot ROM execution" | RM 8.4.6 p. 387 |
| MMU, L1 data cache, L2 cache | enabled during authentication, disabled by the ROM when HAB completes; not used at all with `BT_MMU_DISABLE` | RM 8.4.4 pp. 385-386 |
| L1 instruction cache | "enabled at the start of image download"; the fuse disables it for the "entire execution". Whether it is left on at the jump is not stated | RM 8.4.4 p. 386, Table 8-2 p. 379 |
| PLLs and root clocks | section 3, step 3 | RM Table 8-5 p. 384 |
| Gated clocks | the ROM "will disable" the Table 8-6 list "except for the boot devices": APBH DMA, ECSPI1-4, FEC, EPIT1-2, I2C1-3, OpenVG, PWM1-4, SDMA, SPDIF, SSI1-3, UART, USBOH3, USDHC1-4, EIM. The table names no exception for NAND, though the ROM uses the APBH DMA for it | RM 8.4.3 Table 8-6 p. 385; 8.4.2 p. 383 |
| Blocks the ROM uses for NAND | APBH, BCH, GPMI, CCM, OCOTP, IOMUXC, SRC, and CAAM and SNVS for HAB. Whether GPMI, BCH and the DMA are reset or left configured at the jump is not stated | RM 8.4.2 pp. 383-384; open |
| WDOG1 | programmed only in the serial downloader, and only with `WDOG_ENABLE` | RM 8.2.4 p. 375 |
| OCRAM | ROM use: 0x00900000-0x00906FFF reserved, 0x00907000-0x00937FFF free, 0x00938000 MMU table (24 KB), 0x0093E000 stack (8120 bytes), 0x0093FFB8 RAM exception vectors. "The entire OCRAM region can be used freely post boot" | RM 8.4.1 Fig. 8-3 p. 383 |
| Exception vectors | the ROM's vectors at 0 jump through the RAM table; during core 0's boot the RAM vectors point at the serial downloader; the image may overwrite them | RM 8.4.5 p. 386 |
| ROM contents an image may read | reset handler from 0; version and copyright from 0x48; HAB API table at 0x94 (0x98 from silicon 1.3); ROM API table at 0xC0 (0xC4 from 1.3); log buffer pointer at 0xD0 | RM Fig. 8-3 p. 383; Table 8-69 p. 451 |
| `SRC_SBMR1`, `SRC_SBMR2` | reflect the pins and fuses | section 2.2 |
| `SRC_GPR10` | `PERSIST_SECONDARY_BOOT` set if this boot is from the second copy; `PERSIST_BLOCK_REWRITE` set if a boot block needs rewriting | RM Table 8-7 p. 387 |
| Secondary cores | not started by the ROM: "Code that enables the secondary cores is not part of ROM" | RM 8.2 p. 373 |
| Security | open device: SNVS left in the non-secure state; HAB errors logged only | RM 8.2.6 p. 377 |

### 7.2 What the vendor's U-Boot relies on

| Assumption | Detail | Source |
|---|---|---|
| It is already at its link address | no relocation (`CONFIG_SKIP_RELOCATE_UBOOT`); every address in it is absolute from 0x17800000 | CFG:75; ST:156-173; MK:7 |
| The whole binary is in RAM, offset 0 at 0x17800000 | entry is at +0xB40, after the flash header and plugin | LDS:41-42; unit |
| RAM works at and below 0x17800000 | the stack is set just below `TEXT_BASE` less the malloc area and global data (ST:142-149); the BSS above the image is cleared by U-Boot itself (ST:176-184) | ST |
| No register value | the first instructions overwrite r0 with the CPSR | ST:103-110 |
| No CPU mode or interrupt state | it sets SVC mode with IRQ and FIQ masked itself | ST:107-110 |
| No cache or MMU state | it invalidates the TLBs and the instruction cache, clears the MMU, data cache and vector-base bits and sets the alignment and branch-prediction bits in the control register; `lowlevel_init` invalidates the data cache and sets up the L2 controller | ST:199-215; LL:38-66, 155-157 |
| PLL1, PLL2 and PLL3 are running | "PLL1, PLL2, and PLL3 are enabled by ROM"; the PLL3 start-up code is compiled only with `CONFIG_PLL3` | LL:104-130 |
| No clock gate state | it writes all of `CCGR0` to `CCGR6` (0x00C0003F, 0x0030FC00, 0x0FFFC000, 0x3FF00000, 0x00FFF300, 0x0F0000C3, 0x000003FC) | LL:132-147 |
| The AIPS bridges are reachable | it writes their protection registers | LL:71-97 |
| `SRC_SBMR1` says NAND | section 2.2. With 0 there it reports "NOR"; `get_boot_device()` is also used at BRD:2211 | BRD:135-176 |
| `SRC_SRSR` | for the printed reset cause only | BRD:2488 |
| MMDC0 offset 0x440 | the plugin's calibration report, printed under `CONFIG_CALIB_DEBUG` | BRD:2093-2178 |
| GPMI, BCH, APBH | none: its driver resets and sets them up itself | [uboot-client.md](nand/uboot-client.md) |

### 7.3 What QEMU's reset leaves, and how U-Boot is started today

| Item | State | Source |
|---|---|---|
| Today's start | `probe-stock.py` gives QEMU two loader devices: the captured `u-boot.bin` raw at 0x17800000, and the program counter of CPU 0 set to 0x17800B40. That is the end state of section 6.3, with no ROM and no plugin | `tools/boot/probe-stock.py:32-33, 145-146` |
| The machine's own boot | `arm_load_kernel` with `loader_start` 0x10000000, `board_id` -1, `secure_boot` true, as sabrelite does | `tools/qemu/xdj-xz/board.c:70-73, 183-190`; QEMU `hw/arm/sabrelite.c:23-28, 97-104` |
| CPU 0 at reset, image not Linux | `cpu_reset`, then the program counter is set to the entry; no register is loaded | QEMU `hw/arm/boot.c:655-693` |
| CPUs 1 to 3 | start powered off | QEMU `hw/arm/fsl-imx6.c:137-141` |
| `SRC` registers | all zero but `SCR` 0x521, `SRSR` 0x1, `SIMR` 0x1F. So `SBMR1` = 0 (U-Boot prints "NOR"), `SBMR2` = 0 (`BMOD` reads `00`), `GPR10` = 0 | QEMU `hw/misc/imx6_src.c:75-87` |
| A device reset of `SRC` | clears every register, `GPR10` included: QEMU has no warm reset that keeps the persistent bits | QEMU `hw/misc/imx6_src.c:81` |
| ROM, 0x00000000, 0x18000 bytes | an empty read-only region: reads return 0, so the version word at 0x48 and both API tables are 0 | QEMU `hw/arm/fsl-imx6.c:452-458`; `include/hw/arm/fsl-imx6.h:344-345` |
| OCRAM, 0x00900000, 256 KiB | RAM, present, aliased up to 0x00A00000 | QEMU `hw/arm/fsl-imx6.c:468-480` |
| MMDC and IOMUXC registers | no device. The machine sets `ignore_memory_transaction_failures`, so writes are dropped and reads return 0 | QEMU `hw/arm/fsl-imx6.c` (no MMDC or IOMUXC device); `tools/qemu/xdj-xz/board.c:200` |
| Clocks, PLL lock | QEMU's CCM model; not compared with RM Table 8-5 here | open |

One consequence, from reading the sources and not from a run: if the plugin were executed
on the machine as it is, its first calibration poll waits for bit 14 of MMDC0 offset 0x1C,
reads 0, times out, and resets the SoC through WDOG1 (CAL:205-233, 159-162): a reset loop.
And step 5 of section 6.3 would call address 0.

## 8. What a model needs

"Stock path" says whether starting the unit's U-Boot from the unit's NAND contents
exercises the behaviour.

| ROM behaviour | Stock path | Simplest faithful model |
|---|---|---|
| Boot mode and configuration | yes: U-Boot reads `SBMR1` | machine properties for `BOOT_MODE` and `BOOT_CFG1..4`; `SBMR1` and `SBMR2` return them. Defaults for the XZ: `BMOD` = `10`, `BOOT_CFG1[7]` = 1, 3 row cycles, 64 pages a block (section 2.3); the remaining bits stay marked unknown until read off a unit |
| NAND reads | yes | the machine's own chip core (`nand.c`) and BCH code (`bch.c`), called host-side from a reset hook, or the GPMI path driven as a guest would. The ROM's register writes cannot be compared with anything, so a host-side read loses nothing known |
| FCB search | yes | read raw pages 0, stride, 2 x stride ... up to the search count; stride = pages in block (inferred, step 7b); take the 2112 raw bytes; data = bytes 12 to 523, parity = bytes 524 to 1035 |
| FCB Hamming check | yes | for each of the 512 bytes compute the 5-bit parity (section 4.1); correct a single-bit error, reject the page on a worse one. The correction rule is not in the sources: state it as the model's own |
| FCB acceptance | yes | fingerprint bytes "FCB " at offset 4 (the unit's and the tool's value, not the RM's literal). The checksum: verify and count a mismatch separately, since the RM does not say the ROM checks it |
| BCH layout from the FCB | yes | metadata, block 0 size and type, block N size, type and count, exactly as the FCB gives them; refuse and count any layout the BCH model does not have (`BCHType` 1, sizes other than 512) |
| Marker swap | yes | after each BCH page read, exchange data byte `BadBlockMarkerByte` with metadata byte 0 unless `DISBBM`; the model's existing page decode already does this for the unit's values |
| DBBT | yes, as an empty table | read at `DBBTSearchAreaStartAddress` with BCH, stride as above, 4 tries; fingerprint "DBBT"; if `DBBT_NUM_OF_PAGES` is 0, no entries; else entries from 4 pages on. Skip listed blocks at block boundaries while reading firmware |
| No DBBT, or area 0 | no | area 0: no bad blocks (manual). Not found: not stated; refuse and count |
| Initial load region | yes | 2 pages from the firmware start; IVT at 0x400: tag, length, version checked |
| Image load | yes | `length` bytes from the firmware start to `start`: first 0x4000 to 0x00907000 |
| DCD | no: the pointer is 0 in both IVTs | interpret tags 0xCC, 0xCF, 0xC0 with the address ranges of Table 8-37, or refuse and count a non-null pointer until an image needs it |
| Plugin call | yes | two honest choices. (a) Run it: needs a ROM page (version word at 0x48, API table at 0xC4 with the set-up function at +8, which must return into the model), a return address the model traps, the three pointer arguments in OCRAM, and an MMDC model that answers the calibration polls (section 6.3, 4a). (b) Do not run it: treat a plugin image whose first 16 KiB hash is the unit's (section 6.1) as known, take `DDR_DEST_ADDR`, `COPY_SIZE` and the IVT offset from the image's own words at 0x978, 0x97C and the constant 0x42C, and refuse any other plugin. (b) is the smaller and says plainly what it skips |
| The ROM's copy on the plugin's behalf | yes | load `COPY_SIZE` (0x38A98) bytes from the firmware start to 0x17800000: 114 pages, one more than `PagesInFirmware`. Whether the ROM limits a read to `PagesInFirmware` is not known; the unit's 114th page is programmed and reads as zeros |
| Second IVT and jump | yes | IVT at `start + ivt_offset`; plugin flag 0; set the program counter to its entry, 0x17800B40 |
| CPU state at the jump | U-Boot needs none | SVC, interrupts masked, MMU and caches off: QEMU's reset state. Registers not stated by the RM: leave them at reset values and say so |
| HAB | no: `csf` is 0 and the device is open | none; refuse a non-null `csf` or a closed configuration |
| Clocks and gates | U-Boot rewrites the gates; assumes the PLLs | whatever the CCM model reports as locked PLLs; nothing more is checkable |
| No valid FCB | failure case | enter the downloader state (below); count it |
| Uncorrectable firmware page, first copy | failure case | set `SRC_GPR10[30]`, reset the machine, boot the second copy. The bit has to survive the reset: keep it in the ROM model or teach the SRC a warm reset, since QEMU's SRC clears it |
| Uncorrectable page, second copy | failure case | the downloader state |
| Many corrected bits | failure case | set `SRC_GPR10[29]`; the threshold is not stated: make it a named constant of the model and say it is ours |
| Bad block listed in the DBBT | failure case | skip the block and go on with the next |
| Serial downloader | failure case | no USB model: stop the CPU in a named state the test can read ("ROM: serial downloader, reason"), with no watchdog (the unit's `WDOG_ENABLE` is 0). Not an exit: on the deck this state lasts until power-off |
| Low-power wake, secondary core entry | no | not modelled; refuse and count a non-zero `PERSISTENT_ENTRY` use |
| Toggle mode, ONFI synchronous mode, recovery device, more than one chip | no | refuse and count |

## 9. Open questions

| Question | What would settle it |
|---|---|
| The XZ's `BOOT_CFG` pin straps and the unit's `SRC_SBMR1`, `SRC_SBMR2`, `OCOTP_CFG4` | reading 0x020D8004, 0x020D801C and 0x021BC450 on the unit (read-only), or transcribing the boot configuration table on service manual sheet MAIN 7/15 |
| The boot search count on the XZ | the same read (`SBMR1[12:11]`) |
| The search stride: which value the "Stride Size Fuse" is | a ROM disassembly, or NXP's kobs-ng source or application note; the unit's layout only shows 64 works |
| Row address cycle encoding of `BOOT_CFG1[1:0]`: chapter 8 and chapter 5 disagree | a later revision of the RM, or the `SBMR1` read set against the chip's 3 row cycles |
| The NAND commands the ROM issues (reset, read, any ID or parameter page read), and the default read command words | a bus capture at power-on, or a ROM disassembly |
| Whether the ROM verifies the FCB checksum and version, and how it treats double-bit Hamming errors | the same; kobs-ng's source would show what the writer expects |
| The RM's fingerprint literals (0x4E434220, 0x44424254) against the unit's bytes ("FCB ", "DBBT" stored low byte first) and the version word (0x00000001 against bytes `00 00 00 01`) | the unit boots, so its bytes are accepted; whether other encodings are accepted is a ROM question |
| What the ROM does when no DBBT is found, and what `DISBB_Search` disables | a ROM disassembly or an NXP note |
| The `PERSIST_BLOCK_REWRITE` threshold | the same |
| Where the ROM puts the initial load region before it knows the destination | the same; not visible to the stock image |
| Whether a firmware read is limited by `PagesInFirmware` (the image's length needs 114 pages, the FCB says 113) | the same; or an experiment on a unit, which is a write and is not proposed |
| What wrote the boot partition (kobs-ng, which version, with what input), and why 114 pages | the vendor's kobs-ng source or the updater, both out of scope; the deck's root file system may carry the tool |
| The ROM API table's contents and `pu_irom_hwcnfg_setup`'s exact behaviour (does it copy from the page after the initial region or from the firmware start; what it returns) | a ROM disassembly; the vendor's source gives only the prototype and one comment (FH:914-923) |
| The ROM version word at 0x48 on the unit, and that "Revision 63715" means silicon 1.5 | reading address 0x48 on the unit (read-only, from a kernel with `/dev/mem`, if the ROM is mapped) |
| Register values, CPU mode and stack at the jump; whether the instruction cache is left on; whether GPMI, BCH and the DMA are left configured | a debugger on a unit halted at 0x17800B40 (JTAG, `CN1401`), or a ROM disassembly. The stock U-Boot does not depend on any of them |
| Whether the clock gates of RM Table 8-6 really include the APBH DMA during a NAND boot | the same |
| What the MMDC must answer for the calibration to pass, if the plugin is to be run in the emulator | RM chapter 44 (MMDC) set against CAL; not read for this digest |
| QEMU's CCM state against RM Table 8-5 | reading `hw/misc/imx6_ccm.c`; U-Boot's clock code is the client that matters |

## 8. What the stock software needs of the machine

| Finding | Bearing |
|---|---|
| The boot control block is Hamming coded: 12 zero bytes, 512 bytes in clear, one parity byte for each, four identical copies at the first page of blocks 0 to 3. Checked here against the unit's raw page: all 512 parities, the checksum, the four copies | the ROM model reads these pages with its own code, not through the BCH layout |
| U-Boot's image is a plugin image: two image vector tables, no device configuration table. The ROM loads 16 KiB to on-chip RAM and calls the plugin, which sets up the DDR, calibrates it, and calls back into the ROM to copy the whole image to `0x17800000`. Checked here: both tables' fields in the unit's image | the DDR setup is U-Boot's code, run before U-Boot; it needs a memory controller that answers and a ROM function to call |
| The control block counts 113 firmware pages; the image's own length makes 114, and the unit has a 114th page | the model loads by the image's length |
| The stock U-Boot needs one thing of the ROM's world: the boot-mode register. It sets everything else itself | `SRC_SBMR1` and `SBMR2` are part of the ROM model |
| With a valid calibration fuse the stock U-Boot starts a temperature measurement and waits for it with no limit | the fuse model and the sensor's behaviour land together, or the stock U-Boot hangs |
| `GPC_CNTR`'s two request bits are polled with no limit by the stock U-Boot and kernel | they clear themselves in the model |
| The stock kernel's stall in the graphics driver's start is most likely the 3D core's reset loop: an endless wait on two registers of a core the machine does not have, at `0x00130000`. From reading the source and the probe's log; no trace was taken | `emulator.stock-gpu-init` starts by confirming it; the fuses and the GPC are not the cause |
| The stock kernel reads the speed grade from the fuses: the machine prints `arm_max_freq=800MHz` where the unit prints `1GHz` | a visible check for the fuse model |

Both digests are one reader's single pass over the sources, with the reference manual read
from a text extraction. The rows marked "checked here" were verified against the unit's
bytes; the rest stand on the digests' citations until a stage's test holds them.

## 9. The unit's ROM image

A first look at the image itself,, by scanning it; none of it has run.

| Question | Answer |
|---|---|
| Which ROM | its version word at `0x48` is `0x15`, which goes with the silicon revision 1.5 the unit reports; a 2007 to 2013 copyright string |
| Where its code is | pages 0 to 16 (the first 68 KiB) hold code and tables, page 17 mostly tables, pages 18 to 22 are all `0xff`: unused |
| The function table the plugin uses | at `0xC0`: five entries, the third the one the boot ROM digest names for the plugin's call |
| Does anything in the readable 23 pages lead into the page that could not be read | no call or branch found: every Thumb and ARM call in the image was resolved and none lands in `0x17000` to `0x17fff`. Two aligned words in the image have a value in that range: one is an entry of a table of device codes (its neighbours are `0x16201`, `0x15201`, `0x1e202`), the other is the value `0x17000` in a table beside two fuse-register addresses, which reads as the start of a region the ROM protects, not as code it runs |
