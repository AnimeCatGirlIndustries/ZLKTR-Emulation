# i.MX6 raw NAND (GPMI + BCH + APBH DMA): stock Linux 3.0.101 vs mainline 7.3.4

Everything below is read from the two source trees. Nothing was run.

Path shorthands (stock tree = `pioneerdj_xdj_xz/BUILD/linux-3.0.101/` in the XDJ-XZ GPL release (`../xz-vault/vendor/pioneer-dj/xdj-xz/gpl-sources/pioneerdj_xdj_xz.tar.bz2`), mainline tree = `xz-linux/`):

| Tag | File |
|---|---|
| `S-lib` | stock `drivers/mtd/nand/gpmi-nand/gpmi-lib.c` |
| `S-drv` | stock `drivers/mtd/nand/gpmi-nand/gpmi-nand.c` |
| `S-regs` / `S-bch` | stock `drivers/mtd/nand/gpmi-nand/gpmi-regs.h` / `bch-regs.h` |
| `S-dma` | stock `drivers/dma/mxs-dma.c` |
| `S-nb` / `S-bbt` | stock `drivers/mtd/nand/nand_base.c` / `nand_bbt.c` |
| `S-clk` | stock `arch/arm/mach-mx6/clock.c` |
| `S-sys` | stock `arch/arm/mach-mx6/system.c` |
| `S-board` | stock `arch/arm/mach-mx6/board-mx6q_sabresd.c` |
| `M-drv` | mainline `drivers/mtd/nand/raw/gpmi-nand/gpmi-nand.c` |
| `M-regs` / `M-bch` | mainline `drivers/mtd/nand/raw/gpmi-nand/gpmi-regs.h` / `bch-regs.h` |
| `M-dma` | mainline `drivers/dma/mxs-dma.c` |
| `M-nb` / `M-bbt` | mainline `drivers/mtd/nand/raw/nand_base.c` / `nand_bbt.c` |
| `M-dts` | mainline `arch/arm/boot/dts/nxp/imx/imx6qdl.dtsi` |

## 0. Which stock driver is built, and the config that matters

| Item | Value | Where |
|---|---|---|
| Driver directory built | `drivers/mtd/nand/gpmi-nand/` (objects `gpmi-nand.o` + `gpmi-lib.o`) | `drivers/mtd/nand/Makefile:52`, `gpmi-nand/Makefile` |
| Older `gpmi-nfc/` directory | not referenced by `drivers/mtd/nand/Makefile` (only `gpmi-nand/` has a line there) | `drivers/mtd/nand/Makefile:52` |
| `CONFIG_MTD_NAND_GPMI_NAND` | `y` | `.config:732`, `arch/arm/configs/imx6_defconfig:732` |
| `CONFIG_MTD_GPMI_BITFLIPS_PATCH` | `y` (erased-page bitflip handling in ECC read) | `.config:733` |
| `CONFIG_MXS_DMA` | `y` | `.config:1760` |
| `CONFIG_PDJ`, `CONFIG_PDJ_GPMI_NAND` | `y`, `y` | `.config:2279`, `.config:2281` |
| `CONFIG_MTD_NAND_VERIFY_WRITE` | not set (no read-back after program) | `.config:724` |
| `CONFIG_MACH_MX6Q_SABRESD` | `y` (the Pioneer board code lives in this board file) | `.config:321` |
| Platform device name | `imx6q-gpmi-nand` id 0, driver data `IS_MX6Q` | `arch/arm/plat-mxc/devices/platform-imx-gpmi-nfc.c:105`, `S-drv:1762` |
| Platform data | `min_prop_delay 5`, `max_prop_delay 9`, `max_chip_count 1`; `enable_bbt` and `enable_ddr` not set (zero) | `S-board:914-927` |
| Symbols named in the brief | all present in this directory: `gpmi_nand_probe` `S-drv:1697`, `bch_set_geometry` `S-lib:653`, `gpmi_scan_bbt` `S-drv:1614`, `gpmi_bbt_descr` `S-drv:31`, `gpmi_reset_block` `S-lib:544`, `gpmi_begin`/`gpmi_end` `S-lib:1183`/`1266`, `mxs_dma_int_handler` `S-dma:231`, `mxs_dma_tasklet` `S-dma:223` | |

Mainline device tree (`M-dts:166-196`): APBH is `"fsl,imx6q-dma-apbh", "fsl,imx28-dma-apbh"` at `0x00110000`, `dma-channels = <4>`, four interrupt entries all SPI 13; GPMI is `"fsl,imx6q-gpmi-nand"` at `0x00112000` + BCH at `0x00114000`, interrupt SPI 15 named `bch`, `dmas = <&dma_apbh 0>`, `status = "disabled"`. The node carries no `fsl,use-minimum-ecc`, `nand-on-flash-bbt` or `fsl,no-blockmark-swap`; a board file would have to add them.

Addresses and interrupts agree between the trees: APBH `0x00110000`, GPMI `+0x2000`, BCH `+0x4000` (stock `arch/arm/plat-mxc/include/mach/mx6.h:102,145,146`); DMA interrupt 45 and BCH interrupt 47 (stock `mx6.h:366,368`) equal SPI 13 and SPI 15.

## 1. Probe / init sequence

### 1.1 Stock 3.0.101

Order of calls: `mxs_dma_module_init` is a `subsys_initcall` (`S-dma:731`), `gpmi_nand_init` a `module_init` (`S-drv:1793`), so the DMA engine initialises first.

| # | Step | Register operations | Where |
|---|---|---|---|
| D1 | APBH clock on | `clk_prepare_enable("mxs-dma-apbh")`: CCGR0 CG2 | `S-dma:583`, `S-clk:4521-4528` |
| D2 | APBH block reset, `mxs_reset_block(base)` | Read-modify-write of **APBH CTRL0 itself (offset 0x000, not the SET/CLR aliases)**: clear bit 31, poll bit 31 == 0; clear bit 30; set bit 31, poll bit 30 == 1; clear bit 31, poll bit 31 == 0; clear bit 30; poll bit 30 == 0. Each poll up to 1,000,000 reads; whole sequence retried up to 10 times | `S-dma:587`, `S-sys:489-562`, `S-sys:564-576` |
| D3 | Version read | Read APBH `0x800` (`HW_APBH_VERSION`; `cpu_is_mx23()` is false on this machine), keep bits 31:24 as `version` | `S-dma:52`, `S-dma:592-595`, `arch/arm/plat-mxc/include/mach/mxs.h:32-34` |
| D4 | Burst enables | CTRL0_SET (0x004) = bit 28; CTRL0_SET = bit 29 | `S-dma:598-603` |
| D5 | Channel IRQ enables | CTRL1_SET (0x014) = `0xffff0000` | `S-dma:606-607` |
| D6 | APBH clock off | `clk_disable_unprepare` | `S-dma:610` |
| G1 | Pin mux | `gpmi_nand_platform_init`: CLE, ALE, CE0N, READY0, RESETN (WP_B pad), D0-D7, RDN (SD4_CMD pad), WRN (SD4_CLK pad) | `S-drv:1714`, `S-board:898-912`, `board-mx6q_sabresd.h:574-590` |
| G2 | Map registers, request BCH IRQ 47 | none | `S-drv:518-528` |
| G3 | Request DMA channel 0 only (`max_chip_count` 1), IRQ 45 | `mxs_dma_alloc_chan_resources`: APBH clock on; channel reset write (see 2.1); APBH clock off | `S-drv:475-501`, `S-dma:286-327` |
| G4 | Get GPMI clock | `clk_get(dev, NULL)` = `gpmi_nand_clk[0]` | `S-drv:534`, `S-clk:5495` |
| G5 | `gpmi_init`: clock on | CCGR4 CG14 and, through the `secondary` chain, CG15, CG13, CG12 (see section 9) | `S-lib:597` |
| G6 | GPMI soft reset `gpmi_reset_block(gpmi, false)` | CTRL0_CLR = bit 31, 1 us, poll CTRL0 bit 31 == 0 (0x400 reads); CTRL0_CLR = bit 30; CTRL0_SET = bit 31, 1 us, poll CTRL0 bit 30 == 1; CTRL0_CLR = bit 31, poll bit 31 == 0; CTRL0_CLR = bit 30, poll bit 30 == 0 | `S-lib:600`, `S-lib:505-584` |
| G7 | CTRL1 setup | CTRL1_CLR = `GPMI_MODE` (bit 0); CTRL1_SET = `ATA_IRQRDY_POLARITY` (bit 2); CTRL1_SET = `DEV_RESET` (bit 3); CTRL1_SET = `BCH_MODE` (bit 18) | `S-lib:605-615` |
| G8 | Clock off | | `S-lib:617` |
| G9 | `nand_scan` (identification, section 8); every chip select runs `gpmi_begin` (1.1.1) | | `S-drv:1680` |
| G10 | `gpmi_scan_bbt` -> `gpmi_pre_bbt_scan`: `swap_block_mark = true`, `bch_set_geometry` (section 5), `extra_init`, then `nand_default_bbt` (section 7) | BCH reset + layout + IRQ enable | `S-drv:1590-1627` |

No BCH reset happens in `gpmi_init`; BCH is reset once, in `bch_set_geometry`, with `just_enable = GPMI_IS_MX23()` = false, i.e. the full reset (`S-lib:685`). There is no i.MX6-specific skip.

Not written by stock `gpmi_init`: `DECOUPLE_CS`, `GANGED_RDYBUSY`, `TIMEOUT_IRQ_EN`, `TIMING2`.

#### 1.1.1 Stock `gpmi_begin` / `gpmi_end`, run on every select and deselect

`gpmi_select_chip` calls `gpmi_begin` on the -1 -> >=0 transition and `gpmi_end` on the reverse (`S-drv:797-808`).

| # | Operation | Where |
|---|---|---|
| 1 | Enable GPMI clock; enable the APBH clock if its use count is zero | `S-lib:1194-1205` |
| 2 | If `ASYNC_EDO_ENABLED` and already configured: return (clocks stay on, no register writes) | `S-lib:1207-1209` |
| 3 | TIMING0 (0x70) = `ADDRESS_SETUP<<16 | DATA_HOLD<<8 | DATA_SETUP` | `S-lib:1217-1221` |
| 4 | TIMING1 (0x80) = `busy_timeout << 16` | `S-lib:1224-1225` |
| 5 | CTRL1_CLR = `WRN_DLY_SEL` (bits 23:22); CTRL1_SET = `WRN_DLY_SEL(v)` | `S-lib:1228-1230` |
| 6 | CTRL1_CLR = `DLL_ENABLE` (bit 17); CTRL1_CLR = `RDN_DELAY` (15:12); CTRL1_CLR = `HALF_PERIOD` (bit 16) | `S-lib:1233-1237` |
| 7 | If the sample delay factor is non-zero: optional CTRL1_SET `HALF_PERIOD`; CTRL1_SET `RDN_DELAY(v)`; CTRL1_SET `DLL_ENABLE`; `udelay` of 64 GPMI clock periods | `S-lib:1240-1260` |
| end | `gpmi_end`: GPMI clock off; APBH clock off if its use count is non-zero | `S-lib:1266-1272` |

Timing values:

| Case | TIMING0 | TIMING1 | CTRL1 fields | Derivation |
|---|---|---|---|---|
| Default ("safe" timing 80/60/25 ns, sample delay 6 ns, no tREA) at the 20 MHz default enfc rate (period computed as 50 ns) | `0x00010203` (addr 1, hold 2, setup 3) | `0x05000000` (0x500) | `WRN_DLY_SEL` 0, DLL off, `RDN_DELAY` 0 | `S-drv:570-578`; `S-clk:5728-5730`; `S-lib:778-797`, `857-941`, `1170-1176`. Period 50 ns exceeds the 32 ns DLL limit so the maximum sample delay is 0 and one setup cycle is added |
| EDO mode 5 (only if the chip is seen as ONFI, 1.1.2) | addr 1, hold 1, setup 1 | `0x90000000` (0x9000) | `WRN_DLY_SEL` 3, `RDN_DELAY` 8, `HALF_PERIOD` 0, DLL on | `S-lib:356-393` |
| EDO mode 4 (same condition) | addr 0, hold 1, setup 1 | `0x90000000` | `WRN_DLY_SEL` 3, `RDN_DELAY` 0xa (the `CONFIG_PDJ` value), `HALF_PERIOD` 1, DLL on | `S-lib:381-391` |

#### 1.1.2 Stock `extra_init`

| Condition | Effect | Where |
|---|---|---|
| `pdata->enable_ddr` (zero here) | DDR paths, not taken | `S-lib:464-469`, `S-board:914-927` |
| `nand.onfi_version != 0` (chip answered "ONFI" to READ ID 20h and a parameter page passed CRC) | Reads `async_timing_mode` from the parameter page. Under `CONFIG_PDJ`: bit 5 and bit 4 both set -> mode 4; bit 5 only -> mode 5; bit 4 only -> mode 4; neither -> nothing | `S-lib:472-494` |
| `enable_edo_mode(mode)` under `CONFIG_PDJ` | The whole SET FEATURES / GET FEATURES exchange is inside `if (0)`: **no chip command is sent**. Only the clock changes: enfc parent set, rate 100 MHz (mode 5) or 68.57 MHz (mode 4); flags `ASYNC_EDO_ENABLED` set so the next `gpmi_begin` writes the EDO values once | `S-lib:395-460` |

### 1.2 Mainline 7.3.4

| # | Step | Register operations | Where |
|---|---|---|---|
| D1 | APBH clock on | `clk_prepare_enable` | `M-dma:676` |
| D2 | `stmp_reset_block(base)` | CTRL0_CLR = bit 31, 1 us, poll CTRL0 bit 31 == 0 (0x400 reads); CTRL0_CLR = bit 30; CTRL0_SET = bit 31, 1 us, poll bit 30 == 1; CTRL0_CLR = bit 31, poll == 0; CTRL0_CLR = bit 30, poll == 0. SET/CLR aliases only | `M-dma:680`, `lib/stmp_device.c:26-76` |
| D3 | Burst enables | CTRL0_SET = bit 28; CTRL0_SET = bit 29 | `M-dma:685-690` |
| D4 | Channel IRQ enables | CTRL1_SET = `0xffff0000` | `M-dma:693-694` |
| D5 | APBH clock off | | `M-dma:697` |
| G1 | Map `gpmi-nand` and `bch`, request BCH IRQ, request DMA channel `rx-tx` (channel 0), get five clocks | Channel allocation: APBH clock on **and left on**; read CH0 DEBUG1; channel reset write (2.2) | `M-drv:1317-1346`, `M-dma:395-426` |
| G2 | Runtime PM enabled, autosuspend 500 ms | Clocks follow runtime PM from here | `M-drv:2803-2805`, `M-drv:2895-2915` |
| G3 | `gpmi_init`: GPMI soft reset, full | Same five-step SET/CLR sequence as stock G6 | `M-drv:162`, `M-drv:42-121` |
| G4 | **BCH soft reset here too**, `just_enable = GPMI_IS_MXS()` = false on i.MX6, so full | Same sequence on BCH CTRL (0x000) | `M-drv:170` |
| G5 | CTRL1 setup | CTRL1_CLR = `GPMI_MODE`; CTRL1_SET = `ATA_IRQRDY_POLARITY`; CTRL1_SET = `DEV_RESET`; CTRL1_SET = `BCH_MODE`; **CTRL1_SET = `DECOUPLE_CS` (bit 24) | `GANGED_RDYBUSY` (bit 19)** | `M-drv:175-193` |
| G6 | `nand_scan(chip, 2)`: two chip selects are probed on i.MX6 | section 8 | `M-drv:2751` |
| G7 | `attach_chip` -> `gpmi_init_last` -> `bch_set_geometry` | BCH soft reset again (full); `LAYOUTSELECT` (0x70) = 0. Layout registers are **not** written here | `M-drv:2342-2364`, `M-drv:762-793` |
| G8 | `nand_boot_init` (no-op off i.MX23), `nand_create_bbt` | section 7 | `M-drv:2755-2758` |

Timing in mainline is applied lazily: `gpmi_setup_interface` computes values and sets `must_apply_timings`; the next `exec_op` runs `gpmi_nfc_apply_timings` (`M-drv:1002-1030`, `M-drv:2564-2569`).

| # | `gpmi_nfc_apply_timings` | Where |
|---|---|---|
| 1 | On i.MX6Q: disable `gpmi_io`, `clk_set_rate`, enable again | `M-drv:966-979` |
| 2 | TIMING0 = computed; TIMING1 = computed | `M-drv:981-982` |
| 3 | CTRL1_CLR = `WRN_DLY_SEL | DLL_ENABLE | RDN_DELAY | HALF_PERIOD` in **one** write (mask `M-regs:138-141`); CTRL1_SET = `ctrl1n` in one write | `M-drv:988-989` |
| 4 | `udelay` of 64 clock periods | `M-drv:992-997` |

How the values are computed (`M-drv:869-952`):

| Field | Rule |
|---|---|
| Clock | `tRC_min >= 30000 ps`: 22 MHz, `WRN_DLY_SEL` 0. `>= 25000`: 80 MHz, `WRN_DLY_SEL` 3. Else 100 MHz, `WRN_DLY_SEL` 3. Then `clk_round_rate` |
| TIMING0 | `ADDRESS_SETUP = ceil(tALS_min / period)`, `DATA_SETUP = ceil(tDS_min / period)`, `DATA_HOLD = ceil(tDH_min / period)` |
| TIMING1 | `BUSY_TIMEOUT = ceil(ceil(max(tBERS_max, tPROG_max) / period) / 4096)` in bits 31:16 |
| DLL | `HALF_PERIOD` if period > 12000 ps (`max_chain_delay`, `M-drv:1186`); `RDN_DELAY = (tREA_max + 4000 - DATA_SETUP*period) * 8 / reference period` if positive; `DLL_ENABLE` only when that factor is non-zero |
| First use | Reset interface = ONFI SDR mode 0 (`tRC_min` 100000, `tALS_min` 50000, `tDS_min` 40000, `tDH_min` 20000, `tREA_max` 40000; `nand_timings.c:29-60`, `551-554`), applied before the first RESET, and again for the second chip-select probe |
| After identification | `nand_choose_interface_config` + `nand_setup_interface` per die (`M-nb:6453-6462`); EDO modes are allowed on i.MX6Q (`support_edo_timing`, `M-drv:1187`) |

### 1.3 Register reads the code depends on

| Read | Stock | Mainline | Expected value |
|---|---|---|---|
| APBH `0x800` VERSION, bits 31:24 | yes, `S-dma:592-595` | **never read** | Stock needs major >= 3 (`APBH_VERSION_LATEST`, `S-dma:41-42`); a smaller value moves every channel register to the i.MX23 offsets (`S-dma:55-58`, `138-143`) |
| APBH CTRL0 bits 31/30 | yes, plain reads and plain writes, `S-sys:502-553` | yes, reads; writes via SET/CLR, `lib/stmp_device.c` | Bits must follow the writes: CLKGATE reads 1 after SFTRST is set, both read 0 after being cleared |
| APBH CTRL1 | whole low 16 bits, `S-dma:237-239` | bit `chan` only, `M-dma:333-334` | Completion bit of the channel |
| APBH CTRL2 | whole word, `S-dma:242-243` | bits `chan` and `16+chan`, `M-dma:341-342` | 0 when no error |
| APBH CHn DEBUG1 (`0x150 + n*0x70`), bits 3:0 | never | yes, before each channel reset, `M-dma:203-218` | Anything other than 8 (READ_FLUSH); 8 makes it spin 50 ms then reset anyway |
| APBH CHn BAR | never | only for cyclic transfers, `M-dma:653-663` | not on the NAND path |
| GPMI CTRL0 bits 31/30 | yes, `S-lib:519`, `563` | yes, `M-drv:56`, `100` | as for APBH |
| BCH CTRL bits 31/30 | yes (once) | yes (twice) | as for APBH |
| GPMI STAT (0xb0) bit `24 + chip` | **yes**, ready/busy, `S-lib:1291-1294` | never | 1 = ready |
| GPMI DEBUG (0xc0) | i.MX23 only | i.MX23 definitions only | not used on i.MX6 |
| GPMI 0x00-0xd0, BCH registers | only in the timeout dump, `S-lib:624-650` | only in the timeout dump (BCH up to 0x170), `M-drv:201-219` | diagnostic |
| BCH STATUS0 | never | never | ECC status comes from the auxiliary buffer in memory |
| GPMI CTRL1 read-back | never (SET/CLR only) | never | |

## 2. DMA side (mxs-dma)

### 2.1 Register use

i.MX6 channel register offsets used by both: `CHn_NXTCMDAR = 0x110 + n*0x70`, `CHn_SEMA = 0x140 + n*0x70`, `CHANNEL_CTRL = 0x030` (`S-dma:50-58`, `M-dma:47-56`).

| Behaviour | Stock | Mainline |
|---|---|---|
| How the SoC is classified | By the VERSION read: `apbh_is_old()` = version < 3 (`S-dma:42`). Device id is the platform name `mxs-dma-apbh` (`S-dma:708-711`) | By compatible: i.MX6 matches `fsl,imx28-dma-apbh` -> `IMX28_DMA`, `MXS_DMA_APBH`; "old" means `IMX23_DMA` only (`M-dma:38-39`, `153-175`, `M-dts:167`) |
| Channel reset | New layout: CHANNEL_CTRL_SET (0x034) = `1 << (16 + chan)`. Old layout: CTRL0_SET = `1 << (16 + chan)` (`S-dma:133-144`) | Read DEBUG1 first, then CHANNEL_CTRL_SET (0x034) = `1 << (16 + chan)` (`M-dma:199-227`). The CTRL0 form is i.MX23 only |
| When channel reset is issued | Channel allocation, terminate, error in IRQ (`S-dma:318`, `544`, `266`) | same three places (`M-dma:418`, `640`, `371`) |
| Start | NXTCMDAR = physical address of CCW 0, then SEMA = 1, at **submit** (`S-dma:146-157`, `214-221`); `issue_pending` is empty (`S-dma:572-577`) | NXTCMDAR, then SEMA = 1, at **`issue_pending`** (`M-dma:232-253`, `814`); submit only assigns a cookie (`M-dma:298-301`) |
| Completion | IRQ 45 handler; reads CTRL1, writes CTRL1_CLR with all set low-16 bits; reads CTRL2, writes CTRL2_CLR with the whole value read (`S-dma:231-243`) | Handler maps the IRQ to the first channel whose `chan_irq` matches (channel 0); reads CTRL1; CTRL1_CLR = `1 << chan`; reads CTRL2; CTRL2_CLR = `1 << chan` only (`M-dma:310-353`) |
| Error rule | Error if bus-error bit (`CTRL2[16+ch]` and `CTRL2[ch]`), or termination (`CTRL2[ch]` without `[16+ch]`) with no completion bit; then status `DMA_ERROR` and channel reset (`S-dma:251-266`) | `err = CTRL2[16+ch] + CTRL2[ch]`, minus `err & completed`; non-zero -> `DMA_ERROR` and channel reset (`M-dma:349-371`) |
| Who completes | Tasklet calls the descriptor callback (`S-dma:223-229`, `280`); GPMI callback completes `dma_done` (`S-drv:257-288`) | Tasklet (`M-dma:303-308`, `390`); GPMI callback completes `dma_done` (`M-drv:1046-1052`) |
| Callback on error | Tasklet is scheduled regardless of status; the GPMI callback completes anyway | same |
| Polling | none; `wait_for_completion_timeout` 1000 ms (`S-drv:303`) | none; 1000 ms (`M-drv:2658`) |
| Pause / resume | CHANNEL_CTRL_SET / _CLR = `1 << chan` (`S-dma:164-194`); not called by GPMI | same (`M-dma:262-296`); not called by GPMI |
| Terminate | channel reset + status (`S-dma:543-546`) | same (`M-dma:638-644`) |
| Clock | Off except inside init and channel allocation (`S-dma:314-326`, `610`); GPMI turns it on around I/O (1.1.1) | On from channel allocation until release (`M-dma:414`, `449`) |
| CCW pool | one page, 53 CCWs of 76 bytes (`S-dma:103`) | four pages, 215 CCWs (`M-dma:105-106`) |
| Max PIO words | 16 (`S-dma:99`); GPMI uses at most 6 | 16 (`M-dma:101`); at most 6 |
| Max bytes per descriptor | 0xff00 (`S-dma:97`) | 0xff00 (`M-dma:99`) |

### 2.2 Descriptor (CCW) layout, identical in both (`S-dma:93-101`, `M-dma:95-103`)

| Offset | Field | Content |
|---|---|---|
| 0 | `next` (u32) | physical address of the next CCW = `ccw_phys + 76 * index` |
| 4 | `bits` (u16) | flags below |
| 6 | `xfer_bytes` (u16) | byte count of a data descriptor |
| 8 | `bufaddr` (u32) | DMA address of the buffer |
| 12 | `pio_words[16]` | values loaded into the peripheral's registers from offset 0x00 upward, 0x10 apart: GPMI CTRL0, COMPARE, ECCCTRL, ECCCOUNT, PAYLOAD, AUXILIARY |

| Bit(s) | Name | Stock sets | Mainline sets |
|---|---|---|---|
| 1:0 | COMMAND: 0 no-xfer, 1 write (device to memory), 2 read (memory to device) | yes (`S-dma:433`, `452-454`) | yes |
| 2 (0x004) | CHAIN | on every descriptor that gets a successor (`S-dma:411`, `449`) | same (`M-dma:508`, `548`) |
| 3 (0x008) | IRQ | last descriptor only (`S-dma:412`, `426`, `458`) | same |
| 5 (0x020) | NAND_WAIT4READY | **never** (comment says not implemented, `S-dma:67`) | **yes**, on wait-ready descriptors (`M-dma:80`, `531-532`) |
| 6 (0x040) | DEC_SEM | last descriptor only | same |
| 7 (0x080) | WAIT4END | when the caller passes `DMA_CTRL_ACK` (`S-dma:428-429`, `460-461`) | when the caller passes `MXS_DMA_CTRL_WAIT4END` (`M-dma:525-526`, `559-560`) |
| 8 (0x100) | HALT_ON_TERMINATE | always | always |
| 9 (0x200) | TERMINATE_FLUSH | always | always |
| 15:12 | PIO_NUM | number of PIO words | same |
| 4 | NAND_LOCK | never | never |

How chains are built differs: stock appends when the caller passes `DMA_PREP_INTERRUPT` (`S-dma:387-416`); mainline appends whenever the channel status is `DMA_IN_PROGRESS` (`M-dma:487-513`). The resulting bits are the same kind.

## 3. DMA chains per NAND operation

CTRL0 fields: `COMMAND_MODE` bits 25:24 (0 write, 1 read, 3 wait-for-ready), `WORD_LENGTH` bit 23 (1 = 8 bit, always set here), `CS` bits 22:20, `ADDRESS` bits 18:17 (0 data, 1 CLE, 2 ALE), `ADDRESS_INCREMENT` bit 16, `XFER_COUNT` bits 15:0. `LOCK_CS` is compiled to 0 in both (`S-regs:50`, `M-regs:37`).

### 3.1 Stock chains (CS always 0)

| Operation | # | Cmd | CCW bits | PIO words | Buffer |
|---|---|---|---|---|---|
| Command + address bytes, `gpmi_send_command` (`S-lib:1307-1349`) | 1 | no-xfer | `0x3304` (CHAIN, HALT, FLUSH, 3 PIO) | CTRL0 = `0x00830000 | n` (write, CLE, ADDRESS_INCREMENT, n = command bytes + address bytes); COMPARE 0; ECCCTRL 0 | - |
| | 2 | read | `0x03CA` (IRQ, DEC_SEM, WAIT4END, HALT, FLUSH) | - | `cmd_buffer`, n bytes |
| Data in without ECC, `gpmi_read_data` (`S-lib:1393-1429`); used by `read_buf` and by every `read_byte` (a 1-byte read each, `S-drv:834-842`) | 1 | no-xfer | `0x2304` | CTRL0 = `0x01800000 | len`; COMPARE 0 | - |
| | 2 | write | `0x03C9` | - | caller buffer or `data_buffer_dma`, len |
| Data out without ECC, `gpmi_send_data` (`S-lib:1351-1391`) | 1 | no-xfer | `0x2304` | CTRL0 = `0x00800000 | len`; COMPARE 0 | - |
| | 2 | read | `0x03CA` | - | buffer, len |
| ECC page read, `gpmi_read_page` (`S-lib:1488-1590`) | 1 | no-xfer | `0x2304` | CTRL0 = `0x03800000` (wait-for-ready, count 0); COMPARE 0. **No WAIT4READY flag in the CCW** | - |
| | 2 | no-xfer | `0x6384` (CHAIN, WAIT4END, HALT, FLUSH, 6 PIO) | CTRL0 = `0x01800840` (read, count 2112); COMPARE 0; ECCCTRL = `0x000011FF` (ENABLE_ECC, decode, BUFFER_MASK 0x1FF); ECCCOUNT = 2112; PAYLOAD = payload address; AUXILIARY = auxiliary address | - |
| | 3 | no-xfer | `0x33C8` (IRQ, DEC_SEM, WAIT4END, HALT, FLUSH, 3 PIO) | CTRL0 = `0x03800840` (wait-for-ready, count 2112); COMPARE 0; ECCCTRL = 0 (BCH off) | - |
| ECC page write, `gpmi_send_page` (`S-lib:1431-1486`) | 1 | no-xfer | `0x63C8` | CTRL0 = `0x00800000` (write, **count 0**); COMPARE 0; ECCCTRL = `0x000031FF` (ENABLE_ECC, encode, mask 0x1FF); ECCCOUNT = 2112; PAYLOAD; AUXILIARY | - |

How the NAND core strings these together (large-page command function, `S-nb:646-755`):

| MTD operation | Chains issued | Where |
|---|---|---|
| RESET | cmd chain [FF]; then ready polling (section 4) | `S-nb:605-633`, `712-754` |
| READ ID | cmd chain [90, addr]; ready polling; one 1-byte data-in chain per byte | `S-nb:3078-3122` |
| Page read with ECC | cmd [00, col lo, col hi, row0, row1, row2] (6 bytes, one chain); cmd [30] (second chain); ready polling; ECC read chain | `S-nb:1618`, `658-683`, `732-754`, `S-drv:892-921` |
| Uncorrectable chunk (bitflips patch) | cmd [05, col lo, col hi]; cmd [E0]; data-in of the chunk's parity bytes (13 bytes at column 522 for chunk 0) | `S-drv:950-969`, `S-nb:724-730` |
| OOB read, `gpmi_ecc_read_oob` | cmd [00, 0x00, 0x08, row x3]; cmd [30]; ready polling; data-in 64 bytes | `S-drv:1218-1247` |
| OOB write | refused with `-EPERM`, no chain | `S-drv:1249-1260` |
| Raw page read (default core function) | after the read command: data-in 2048, then data-in 64 (two chains, no de-interleave, no swap) | `S-nb:1189-1195`, `3449-3452` |
| Raw page write | data-out 2048, data-out 64 | `S-nb:2039-2044` |
| Page program with ECC | cmd [80, col x2, row x3]; ECC write chain; cmd [10]; then wait (section 4): cmd [70], ready polling, 1-byte data-in | `S-nb:2198-2230`, `849-889` |
| Erase | cmd [60, row x3]; cmd [D0]; cmd [70]; ready polling; 1-byte data-in | `S-nb:2622-2628`, `849-889` |
| Write-protect check | cmd [70]; 1-byte data-in | `S-nb:451-462` |
| Mark block bad | cmd [80, 0x00, 0x08, row x3]; data-out 1 byte (0x00); cmd [10]; status wait | `S-drv:1262-1305` |

Three row address bytes: chip size 256 MiB > 128 MiB (`S-nb:677-680`).

### 3.2 Mainline chains

Building blocks (`M-drv:2378-2530`); "last" = final descriptor of the operation, otherwise chained.

| Block | # | Cmd | CCW bits chained / last | PIO words | Buffer |
|---|---|---|---|---|---|
| Command (+ addresses), `gpmi_chain_command` | 1 | no-xfer | `0x3304` | CTRL0 = `0x00830000 | CS<<20 | (naddr+1)`; COMPARE 0; ECCCTRL 0 | - |
| | 2 | read | `0x0386` / `0x03CA` (WAIT4END) | - | `transfer->cmdbuf`, naddr+1 bytes |
| Wait ready, `gpmi_chain_wait_ready` | 1 | no-xfer | `0x23A4` / `0x23E8` (**WAIT4READY** + WAIT4END, 2 PIO) | CTRL0 = `0x03800000 | CS<<20`; COMPARE 0 | - |
| Data in, no ECC, `gpmi_chain_data_read` | 1 | no-xfer | `0x6304` (6 PIO, no WAIT4END) | CTRL0 = `0x01800000 | CS<<20 | len`; **COMPARE, ECCCTRL, ECCCOUNT, PAYLOAD, AUXILIARY all written as 0** | - |
| | 2 | write | `0x0385` / `0x03C9` | - | buffer, len |
| Data in, BCH | 1 | no-xfer | `0x6304` / `0x6348` (**no WAIT4END**) | CTRL0 = `0x01800000 | raw_len`; COMPARE 0; ECCCTRL = `0x000011FF`; ECCCOUNT = raw_len; PAYLOAD = data buffer; AUXILIARY = `auxiliary_phys` | - |
| Data out, no ECC, `gpmi_chain_data_write` | 1 | no-xfer | `0x6304` | CTRL0 = `0x00800000 | CS<<20 | len`; other five words 0 | - |
| | 2 | read | `0x0386` / `0x03CA` | - | buffer, len |
| Data out, BCH | 1 | no-xfer | `0x6384` / `0x63C8` (WAIT4END) | CTRL0 = `0x00800000 | raw_len` (**count = raw_len, not 0**); COMPARE 0; ECCCTRL = `0x000031FF`; ECCCOUNT = raw_len; PAYLOAD; AUXILIARY | - |

One `exec_op` builds **one chain** for the whole core operation (`M-drv:2573-2624`), then starts it once (`M-drv:2655-2656`). A command immediately followed by an address instruction is merged into one command block (`M-drv:2589-2599`).

| Core operation | Chain | Where |
|---|---|---|
| RESET | cmd [FF]; wait-ready | `M-nb:2144-2157` |
| READ ID | cmd [90, addr]; data-in len (2, then 8; 4 for ONFI; 5 for JEDEC) in **one** read | `M-nb:1814-1849`, `5153`, `5169` |
| STATUS | cmd [70]; data-in 1 | `M-nb:1880-1903` |
| Parameter page | cmd [EC, 00]; wait-ready; data-in 256 | `M-nb:1390-1416` |
| GET FEATURES | cmd [EE, addr]; wait-ready; data-in 4 | `M-nb:2069-2096` |
| SET FEATURES | cmd [EF, addr]; data-out 4; wait-ready | `M-nb:2019-2040` |
| Page read (ECC, raw, OOB) | cmd [00, col x2, row x3]; cmd [30]; wait-ready; data-in block | `M-nb:1182-1216` |
| Change read column | cmd [05, col x2]; cmd [E0]; data-in | `M-nb:1439-1470` |
| Sequential cache read, only if enabled (section 8) | first: cmd [00 + 5 addr]; cmd [30]; wait-ready; cmd [31]; wait-ready; data-in. Following pages: cmd [31] or [3F]; wait-ready; data-in | `M-nb:1251-1320` |
| Page program | cmd [80, col x2, row x3]; data-out block; cmd [10]; wait-ready. Then a separate STATUS operation | `M-nb:1530-1594`, `1710-1717` |
| Erase | cmd [60, row x3]; cmd [D0]; wait-ready. Then STATUS | `M-nb:1957-1988` |
| Exit status | cmd [00] alone | `M-nb:1929-1937` |

Data sizes passed by the GPMI driver:

| Caller | Column | Length | BCH | Where |
|---|---|---|---|---|
| `gpmi_ecc_read_page` | 0 | 2110 (`geo->page_size`); mapped buffer length 2048 | yes | `M-drv:1583`, `1063-1073` |
| `gpmi_ecc_read_subpage` | `meta + 525 * first` (0 for chunk 0) | `meta + 525 * n` | yes, with a per-call layout (section 5) | `M-drv:1613-1707` |
| `gpmi_ecc_write_page` | 0 | 2110 | yes | `M-drv:1734` |
| `gpmi_ecc_read_oob` | 2048 | 64 | no | `M-drv:1807` |
| `gpmi_ecc_write_oob` | 2048 + 62 | 2 | no | `M-drv:1827-1842` |
| `gpmi_ecc_read_page_raw` / `_write_page_raw` | 0 | 2112 in one transfer | no | `M-drv:1872`, `2008` |
| Uncorrectable chunk | parity column | parity bytes | no | `M-drv:1485` |
| `gpmi_block_markbad` | 2048 | 1 byte 0x00 | no | `M-drv:2022-2047` |

Register writes that surround every mainline chain (`M-drv:2634-2678`):

| When | Write |
|---|---|
| Before start, BCH operations only | BCH `FLASH0LAYOUT0` (0x80) and `FLASH0LAYOUT1` (0x90) |
| Before start, BCH **reads** only | BCH CTRL_SET = `COMPLETE_IRQ_EN` (bit 8) |
| After completion, **every** operation | BCH CTRL_CLR = `COMPLETE_IRQ_EN`; BCH CTRL_CLR = `COMPLETE_IRQ` (bit 0) |

## 4. Ready / busy

| Aspect | Stock | Mainline |
|---|---|---|
| Mechanism | `chip->dev_ready` = read GPMI STAT bit `24 + chip` (`S-drv:789-795`, `S-lib:1282-1298`) | Wait-ready descriptor inside the chain: GPMI command mode 3 plus the CCW WAIT4READY flag (`M-drv:2420-2436`). `chip->legacy.dev_ready` is not set; STAT is never read |
| After a read-type command | `ndelay(100)` then poll `dev_ready` until ready or 2 jiffies; a timeout is silent (`S-nb:512-529`, `752-754`) | part of the chain |
| After program / erase | Command 70h, poll `dev_ready` for 20 ms (program) or 400 ms (erase), then one status byte (`S-nb:849-889`) | Wait-ready in the chain, then a STATUS operation |
| Inside the ECC read chain | Two wait-for-ready GPMI commands without the CCW flag (`S-lib:1513-1530`, `1566-1585`) | one wait-ready block before the data-in |
| Timeout source | TIMING1 device busy timeout: 0x500 default, 0x9000 in EDO (`S-lib:1175`, `367`) | TIMING1 from `max(tBERS_max, tPROG_max)` (`M-drv:916-922`). The per-instruction timeouts of the core are not used by this driver |
| Software timeout | 1000 ms per chain, then register dump and `-ETIMEDOUT` (`S-drv:303-308`) | 1000 ms per chain (`M-drv:2658-2664`) |
| GPIO | none | none |
| CTRL1 bits | `GANGED_RDYBUSY` not set | `GANGED_RDYBUSY` and `DECOUPLE_CS` set: all chip selects use DMA channel 0 and RDY_BUSY0 (`M-drv:187-193`) |

## 5. BCH

### 5.1 Layout registers for this chip

Field encodings on i.MX6: ECC field at bit 11, 5 bits, value = strength / 2; data size field = bytes / 4, 10 bits; GF14 flag bit 10 (`S-bch:54-74`, `M-bch:39-70`).

| Register | Stock | Mainline (full page) |
|---|---|---|
| `FLASH0LAYOUT0` (0x80) | `0x030A2080`: NBLOCKS 3, META_SIZE 10, ECC0 4 (strength 8), GF13, DATA0_SIZE 128 (512 bytes) (`S-lib:694-700`) | `0x030A2080`, same fields (`M-drv:1557-1562`) |
| `FLASH0LAYOUT1` (0x90) | `0x08402080`: **PAGE_SIZE 2112** (`writesize + oobsize`, `S-drv:145`), ECCN 4, DATAN_SIZE 128 (`S-lib:702-707`) | `0x083E2080`: **PAGE_SIZE 2110** (`2048 + 10 + 13*8*4/8`, `M-drv:623-624`) |
| `LAYOUTSELECT` (0x70) | 0 (`S-lib:710`) | 0 (`M-drv:786`) |
| When written | once, in `bch_set_geometry`, after the BCH reset | LAYOUT0/1 before **every** BCH operation (`M-drv:2634-2639`); they are not rewritten after the BCH reset in `bch_set_geometry` |
| `COMPLETE_IRQ_EN` | set once and left set (`S-lib:713-714`) | set per BCH read, cleared after every operation |

Mainline subpage reads (enabled on i.MX6 when `gf_len * strength` is a multiple of 8; 104 is, `M-drv:2333-2337`; taken for a read that is not page-aligned and has no OOB, `M-nb:3509`) program a different layout per call (`M-drv:1659-1697`):

| Example | LAYOUT0 | LAYOUT1 | Read |
|---|---|---|---|
| Chunk 0 only | `0x000A2080` (NBLOCKS 0, META 10) | `0x02172080` (PAGE_SIZE 535) | column 0, 535 bytes |
| Chunks `first..last`, first > 0, n chunks | NBLOCKS n-1, META 0 | PAGE_SIZE `525 * n` | column `10 + 525 * first` |
| Range touching chunk 3 (holds the swapped byte, `1999 / 512`) | full-page layout | full-page layout | falls back to the full-page read (`M-drv:1634-1648`) |

### 5.2 Completion

| Aspect | Stock | Mainline |
|---|---|---|
| ECC read | waits the DMA interrupt, then the BCH interrupt, 1000 ms each (`S-drv:319-339`) | same pair (`M-drv:2658-2674`) |
| ECC write | **also waits the BCH interrupt** (`S-lib:1485`, `S-drv:319-339`) | waits the DMA interrupt only; BCH interrupt not enabled (`M-drv:2648-2653`) |
| BCH handler | BCH CTRL_CLR = `COMPLETE_IRQ` (bit 0), complete (`S-drv:68-75`, `S-lib:1275-1279`) | same (`M-drv:1054-1061`) |
| DMA timeout in a BCH operation | return value of the DMA wait is dropped, the BCH wait decides (`S-drv:329`) | DMA timeout returns immediately |

### 5.3 Auxiliary buffer and status bytes

| Aspect | Stock | Mainline |
|---|---|---|
| Layout | metadata padded to 12 bytes, then one status byte per chunk; size 16, status offset 12 (`S-drv:158-162`) | same (`M-drv:633-637`) |
| Buffer | payload and auxiliary share one coherent allocation (auxiliary directly after 2048 payload bytes) unless the caller's buffer maps (`S-drv:731-747`, `908-918`) | auxiliary is its own coherent buffer of 16 bytes; payload is the caller's buffer or `data_buffer_dma` (`M-drv:1389-1390`, `1076-1103`) |
| Status location | `auxiliary + 12`, chunks 0..3 (`S-drv:937`) | `auxiliary + ALIGN(meta, 4)`: +12 for full page and chunk-0 subpage, **+0 when the subpage layout has META 0** (`M-drv:1464`, `1704`) |
| `0x00` | good | good |
| `0xFF` | erased, skipped | erased, skipped |
| `0xFE` | uncorrectable: re-read the chunk's parity bytes raw, `nand_check_erased_ecc_chunk` with threshold = strength; flips > 0 counted as corrected, else failed (`S-drv:950-1028`) | same logic (`M-drv:1470-1540`) |
| other | number of corrected bits, added to `corrected` | same; also feeds `max_bitflips` |
| Result | returns 0; statistics updated only if failed or corrected >= strength - 1 (`S-drv:1036-1039`) | returns `max_bitflips` |

### 5.4 Block-mark swap (same routine in both: `S-drv:849-890`, `M-drv:1410-1451`)

| Item | Value |
|---|---|
| Offset | `2048*8 - (8*13*3 + 10*8)` = 15992 bits -> byte 1999, bit 0 (`S-drv:213-218`, `M-drv:688-693`) |
| Swap | `from_data = (p[0] >> bit) | (p[1] << (8 - bit))` with `p = payload + 1999`; `aux[0]` takes `from_data`; `p[0]`/`p[1]` take the old `aux[0]` at the same bit position. With bit 0 this is a plain exchange of payload byte 1999 and metadata byte 0 |
| On read | after the BCH read, before the OOB is built (`S-drv:932`; `M-drv:1592`) |
| On write | on copies of the data and of `oob_poi[0..15]`, before the BCH write (`S-drv:1078-1095`; `M-drv:1721-1732`) |
| Enabled | stock: always off i.MX23 (`S-drv:1595-1598`). Mainline: on, unless a flash BBT is requested **and** `fsl,no-blockmark-swap` is present (`M-drv:2735`, `2347-2353`) |
| Raw path | stock raw read/write do not swap or de-interleave. Mainline raw read/write exchange physical bytes 0 and 2048 and move bit fields in software (`M-drv:1884-1885`, `2005-2006`) |

### 5.5 What MTD sees

| Aspect | Stock | Mainline |
|---|---|---|
| OOB from an ECC page read | 64 bytes of 0xFF with byte 0 = `aux[0]` after the swap (`S-drv:1041-1054`) | same (`M-drv:1594-1607`) |
| OOB read | the 64 physical bytes at column 2048 (`S-drv:1218-1247`) | same (`M-drv:1797-1825`) |
| Layout | `eccbytes 0`, no free region, `oobavail 0` (`S-drv:39-43`) | ECC region offset 0 length 62; free region offset 62 length 2 (`M-drv:1118-1151`) |
| OOB write | `-EPERM` | allowed on SLC: programs the 2 free bytes at column 2110 without ECC (`M-drv:1827-1842`) |
| Metadata on write | `oob_poi[0..9]` | same |
| Subpage write | disabled (`NAND_NO_SUBPAGE_WRITE`, `S-drv:1666`) | disabled (`M-drv:2732`) |

## 6. Geometry selection

| Aspect | Stock | Mainline |
|---|---|---|
| Rule | One path only, `common_nfc_set_geometry`: metadata 10; GF 13; chunk 512, doubled while smaller than the OOB size; count = `writesize / chunk`; strength = `round_down(((oobsize - 10) * 8) / (gf * count), 2)` (`S-drv:95-143`) | `common_nfc_set_geometry`: legacy path when (`fsl,use-minimum-ecc` absent and OOB < 1024) or the chip reports no ECC requirement; else large-OOB path; else minimum-ECC path (`M-drv:697-734`) |
| Switches | `pdata->enable_ddr` with an ONFI chip would select GF14 / 1024 (`S-drv:125-131`); zero here | `fsl,use-minimum-ecc` (absent in `M-dts`) |
| Legacy formula | above | same, plus `gf_len = 14` if the chunk had to grow (`M-drv:583-613`); checked against `bch_max_ecc_strength` 40 and `nand_ecc_is_strong_enough` (`M-drv:247-271`) |
| Result for 2048 + 64 | strength `((64-10)*8)/(13*4)` = 8, GF13, 4 x 512, metadata 10, **page_size 2112**, payload 2048, auxiliary 16, mark at byte 1999 bit 0 | strength 8, GF13, 4 x 512, metadata 10, **page_size 2110**, payload 2048, auxiliary 16, mark at byte 1999 bit 0 |
| Minimum-ECC path, if a board enabled it | not present | strength = chip requirement rounded up to even, chunk = requirement step (512 or 1024 only) (`M-drv:312-422`) |

Both match the unit's layout in every field that reaches the flash; the only difference is the page-size number (2112 vs 2110) given to BCH and to GPMI.

## 7. Bad-block table

| Aspect | Stock | Mainline |
|---|---|---|
| Table | RAM only: `pdata->enable_bbt` unset, so `NAND_BBT_USE_FLASH` is not set and `bbt_td` is NULL (`S-drv:1670-1671`, `S-board:914-927`, `S-bbt:1397-1411`, `1175-1181`) | RAM only unless the device tree has `nand-on-flash-bbt` (`M-nb:5511`); then `NAND_BBT_NO_OOB` is added (`M-drv:2347-2348`) and the default no-OOB descriptors are used (`M-bbt:1402-1412`) |
| Descriptor | `gpmi_bbt_descr`: offset 0, length 1, pattern 0xFF, options 0 (`S-drv:30-36`) | identical (`M-drv:1106-1112`) |
| Scan | every block, **page 0 only** (options 0 -> `len = 1`), via the OOB read: 2048 OOB reads (`S-bbt:515-520`, `463-491`, `553-576`) | every block, **pages 0 and 1** (Macronix SLC sets `NAND_BBM_FIRSTPAGE | NAND_BBM_SECONDPAGE`, `nand_macronix.c:486-487`; `M-nb:226-244`; `M-bbt:414-448`): 4096 OOB reads |
| Test | OOB byte 0 != 0xFF -> bad (`S-bbt:160-178`) | same |
| Called from | `chip->scan_bbt` inside `nand_scan_tail` (`S-nb:3637`) | `NAND_SKIP_BBTSCAN` set in attach, then `nand_create_bbt` called explicitly after `nand_boot_init` (`M-drv:2361`, `2758`) |
| Writes at boot | **none**. The transcription-stamp erase/write code is i.MX23 only (`S-drv:1543-1551`) | **none** in the default configuration; i.MX23 only (`M-drv:2270-2278`). With `nand-on-flash-bbt` a missing table would be created and written |
| Mark bad at run time | writes 0x00 to column 2048 of the block's first page, without ECC (`S-drv:1282-1297`) | same byte and column (`M-drv:2033-2042`) |

## 8. Chip identification

| Step | Stock | Mainline |
|---|---|---|
| Chip selects probed | 1 (`max_chip_count`, `S-drv:1680`) | **2** on i.MX6 (`M-drv:2751`) |
| Reset | FFh on chip 0 (`S-nb:3075`) | FFh on chip 0 with mode-0 timings applied first (`M-nb:5143`, `2718-2741`) |
| READ ID | 90h/00h, 2 single-byte reads; again 90h/00h, 2 single-byte reads; compare (`S-nb:3078-3100`) | 90h/00h, one 2-byte read; 90h/00h, one 8-byte read; compare (`M-nb:5153-5177`) |
| Table | `nand_flash_ids` matched on the device byte: 0xDA, "NAND 256MiB 3,3V 8-bit", page size 0 (`nand_ids.c:96`) | no full-ID entry for C2 DA 90 95 06; device byte 0xDA entry, extended-ID type (`nand_ids.c:128`) |
| ONFI probe | because the table entry has page size 0: 90h/20h, up to four single-byte reads compared with "ONFI" (`S-nb:3110-3115`, `2995-2998`) | same condition: 90h/20h, one 4-byte read (`M-nb:5212-5218`, `nand_onfi.c:183-185`) |
| Parameter page, if "ONFI" | ECh/00h, ready polling, then up to three 256-byte reads until a CRC matches (`S-nb:3001-3012`) | ECh/00h + wait-ready + 256 bytes; further copies by plain 256-byte data-in operations (data-only reads are reported supported because `exec_op` accepts every check, `M-drv:2547-2548`, `M-nb:5057-5062`, `nand_onfi.c:192-205`) |
| JEDEC probe | none | 90h/40h, 5 bytes, only if the ONFI probe fails (`nand_jedec.c:40-41`) |
| Fallback | 90h/00h, 8 single-byte reads, then extended-ID decode of byte 3 (0x95): page 2048, OOB 64, block 128 KiB, 8-bit bus (`S-nb:3117-3190`) | extended-ID decode of the 8 bytes already read, same results (`M-nb:5235-5236`, `4881-4911`) |
| Outcome for C2 DA 90 95 06 | Geometry by ONFI if the chip answers the ONFI probe, else by extended ID; never by a full-ID table entry | same |
| Effect of an ONFI answer | `onfi_version` non-zero -> the EDO clock/timing switch of 1.1.2; chip options set to no-ready-wait | parameter page drives: ECC requirement (`ecc_bits`), SET/GET FEATURES support, read-cache support, timing modes (`nand_onfi.c:294-349`) |
| Second chip select | not probed | FFh then 90h/00h (2 bytes) with `CS = 1` in CTRL0; counted as a second chip if the two bytes equal C2 DA (`M-nb:5606-5631`) |
| Vendor hooks | none | `macronix_nand_init` (`nand_macronix.c:484-496`): for model "MX30LF2G18AC" the timing-mode feature is unflagged, so no SET FEATURES 01h (`:158-190`); if the parameter page advertises SET/GET FEATURES, **GET FEATURES A0h is issued** (`:230-257`); OTP hooks are registered (`:455-475`) |
| Timing selection commands | none sent (1.1.2) | none for this model when it identifies as "MX30LF2G18AC"; controller timings still change |
| Sequential cache read | never | enabled if the parameter page advertises read cache and there are no read retries (`M-nb:5075-5088`); then reads of two or more pages use 31h/3Fh (`M-nb:3356-3388`) |

## 9. Other hardware touched

| Item | Stock | Mainline |
|---|---|---|
| GPMI clocks | one handle `imx6q-gpmi-nand.0` chaining through `secondary`: gpmi_io (CCGR4 CG14, parent enfc), gpmi_apb (CG15), bch (CG13), bch_apb (CG12), pl301_mx6qperl_bch (no gate) (`S-clk:4811-4853`, `5495-5499`) | five handles: `gpmi_io` (0x78 bit 28), `gpmi_apb` (bit 30), `gpmi_bch` (bit 26), `gpmi_bch_apb` (bit 24), `per1_bch` (bit 12) (`M-drv:1179-1181`, `clk-imx6q.c:874-882`) |
| NAND clock root | `enfc_clk`: gate CCGR2 CG7, mux/dividers in CCM CS2CDR; parent set to pll2_pfd_400M and rate about 20 MHz at clock init; 68.57 or 100 MHz after the EDO switch (`S-clk:4122-4203`, `5728-5730`, `S-lib:446-453`) | `enfc_sel` / `enfc_pred` / `enfc_podf` in CCM 0x2c, gate 0x70 bit 14; rate set by `gpmi_nfc_apply_timings` to the rounded 22 / 80 / 100 MHz (`clk-imx6q.c:691-707`, `777-778`, `841`) |
| APBH clock | `mxs-dma-apbh`: CCGR0 CG2, parent usdhc3, secondary mx6per1; **disable leaves the gate at 1 ("on in run, off in wait"), not 0** (`S-clk:4521-4528`, `239-246`, `5489`) | `apbh_dma`: gate 0x68 bit 4, parent usdhc3 (`clk-imx6q.c:804`) |
| APBH clock gating at run time | off between NAND accesses: enabled in `gpmi_begin` if unused, disabled in `gpmi_end`; also off right after channel allocation (`S-lib:1199-1205`, `1270-1271`, `S-dma:326`) | on for as long as the channel is held |
| Other users of the APBH gate | the PFD rate/gate helpers switch the APBH gate on around their ANATOP writes (`S-clk:415-481`) | none seen in the files read |
| GPMI clock gating at run time | on while a chip is selected (`S-drv:797-808`) | runtime PM, 500 ms autosuspend, resumed in every `exec_op` (`M-drv:2554`, `2698`) |
| Pins | iomux table in the board file (1.1 G1) | pinctrl from the board device tree; `M-dts` has none for GPMI |
| Interrupts | 45 (APBH, registered for channel 0 only) and 47 (BCH); the GPMI interrupt 48 is declared as a resource but never requested | SPI 13 (per channel, shared) and SPI 15; no GPMI interrupt in the node |

## Differences a model must cover

| Behaviour | Stock 3.0 | Mainline 7.3 | Consequence for the model |
|---|---|---|---|
| APBH VERSION register (0x800) | read; major must be >= 3 | not read | Return a major version of at least 3, or stock uses i.MX23 offsets for NXTCMDAR, SEMA and channel reset |
| APBH CTRL0 soft reset access style | plain read-modify-write of offset 0x000, up to 10^6 polls | SET/CLR aliases, 0x400 polls | CTRL0 must accept direct writes as well as SET/CLR/TOG, and read back SFTRST/CLKGATE; setting SFTRST must make CLKGATE read 1 at once |
| GPMI and BCH soft reset | GPMI once; BCH once (in `bch_set_geometry`) | GPMI once; BCH twice (init and attach) | Same SFTRST/CLKGATE behaviour on GPMI CTRL0 and BCH CTRL; a reset must not break later use |
| BCH layout after reset | written once after the reset, must persist | written before every BCH operation, never right after the reset | Latch LAYOUT0/1 on every write and use the current value per operation; do not assume one fixed layout |
| BCH page size | 2112 (ECCCOUNT, LAYOUT1, CTRL0 count on read) | 2110 | Derive the amount consumed/produced from the layout fields, not from a constant; trailing bytes beyond the last parity are not ECC data |
| BCH subpage layouts | never | NBLOCKS 0..2 with META 10 or 0, page size 535 / `525 n`, starting at a non-zero column | Decode must work from the chip's current column with an arbitrary block count and a zero metadata size; status bytes then start at auxiliary offset 0 |
| ECC write: CTRL0 XFER_COUNT | 0 | 2110 | Take the encode length from ECCCOUNT / layout, accept either count |
| ECC write completion | waits for the BCH interrupt | does not, and has the interrupt disabled | Raise `COMPLETE_IRQ` status after encode as well as decode; drive the line only when `COMPLETE_IRQ_EN` is set |
| `COMPLETE_IRQ_EN` | set once, permanent | set before BCH reads, cleared (with the status bit) after every operation, including non-BCH ones | CTRL_SET / CTRL_CLR on BCH must work at any time; clearing an already clear status bit is routine |
| ECC read chain shape | wait-for-ready, BCH read with WAIT4END, wait-for-ready + ECCCTRL = 0 | one BCH read descriptor without WAIT4END, last in the chain | DMA completion and BCH completion are independent events; BCH must complete whether or not a later descriptor clears ECCCTRL |
| Clearing ECCCTRL | explicit, last descriptor of the read chain | implicitly, by the next command descriptor (3 PIO words, ECCCTRL 0) or a 6-word non-BCH data descriptor | ECC enable is whatever the last PIO load left; honour it per descriptor |
| Non-BCH data descriptors | 2 PIO words (CTRL0, COMPARE) | 6 PIO words, COMPARE..AUXILIARY all zero | Accept 2, 3 or 6 PIO words; zero PAYLOAD/AUXILIARY with ECC disabled is normal |
| CCW NAND_WAIT4READY (bit 5) | never set | set on wait-ready descriptors | Implement the flag, and also complete a GPMI wait-for-ready command when the flag is absent |
| Ready / busy | GPMI STAT bit 24 read by the CPU | never read; DMA wait only | STAT bit `24 + cs` must reflect ready (1). If it reads 0, stock does not fail but waits 2 jiffies per read command and the full 20 / 400 ms per program / erase |
| Chain granularity | one chain per command group, per data transfer, per ID byte | one chain per core operation (up to 7 instructions) | Chip-side state (command, address, read pointer, ID/status output) must survive across separate chains and separate 1-byte reads, and also work when everything arrives in one chain |
| ID and status reads | N chains of 1 byte | one N-byte read | Continue the output sequence byte by byte in both cases |
| Channel start | NXTCMDAR then SEMA = 1 at submit | same writes at issue-pending | Start on the SEMA write, using the NXTCMDAR last written |
| Channel reset | CHANNEL_CTRL_SET bit `16 + ch`, no prior read | reads CHn DEBUG1 first; low nibble must not be 8 | DEBUG1 (0x150 + n*0x70) must be readable and not report state 8; reset bit must be accepted |
| IRQ acknowledge | clears all set CTRL1 completion bits and the whole CTRL2 value | clears only bit `ch` of CTRL1 and bit `ch` of CTRL2 | Level interrupt = any enabled CTRL1 completion bit or CTRL2 error-irq bit still set; CLR writes are bit-wise |
| DMA channels / chip selects | channel 0, CS 0 only | channel 0 for all, `DECOUPLE_CS` + `GANGED_RDYBUSY`, CS 0 and CS 1 probed | CTRL0 CS field selects the chip independently of the DMA channel; CS 1 must not answer C2 DA to READ ID or mainline registers two chips |
| CTRL1 bits written | bits 0 (clr), 2, 3, 18, then the DLL/WRN fields one write each | the same plus bits 24 and 19; DLL/WRN fields cleared in one combined write | CTRL1 SET/CLR must accept arbitrary masks; no read-back is relied on by either |
| Timing registers | TIMING0/1 and the CTRL1 fields rewritten on **every** chip select until EDO is configured | written when timings change (first operation, second-CS probe, after identification) | Accept repeated writes; values are 0x00010203 / 0x05000000 (stock default) and computed ones (mainline); no behaviour depends on them except the busy timeout |
| TIMING2, DLL status registers | not touched (DDR paths off) | not touched | none |
| Clock gating | APBH gate dropped between accesses and around channel allocation; GPMI gates dropped on deselect | APBH held on; GPMI gates under runtime PM | Register state must survive CCM gating; if the model blocks access to a gated block, both the CCGR0 CG2 "1" state and the CCGR4 gates must be handled |
| APBH gate from clock code | PFD helpers toggle it | no | Writes to CCGR0 CG2 arrive at times unrelated to NAND |
| ONFI answer from the chip | switches clock and timings only; no SET FEATURES (compiled out) | selects ECC requirement, features, cache read, timing mode; may send GET FEATURES A0h; no SET FEATURES 01h for "MX30LF2G18AC" | If the chip model answers "ONFI", its parameter page must be valid (CRC) and consistent; whatever it advertises (SET/GET FEATURES, read cache 31h/3Fh) mainline will use |
| JEDEC probe | no | 90h/40h if ONFI probe fails | READ ID with address 40h must return something that is not "JEDEC" |
| Bad-block scan | page 0 of each block | pages 0 and 1 of each block | Raw OOB reads at column 2048 of page 1 as well; byte 0 must be 0xFF on good blocks in both pages |
| Writes at boot | none | none (default configuration) | A read-only image is enough for boot in both, as long as no flash BBT is requested |
| OOB write | refused | 2 raw bytes at column 2110 | Raw program at a column inside the OOB area |
| Raw page access | 2048 + 64 in two transfers, bytes as stored | 2112 in one transfer, software swap and de-interleave | Non-ECC transfers of any length from any column |
| Row address cycles | 3 (5 address bytes total), column 2 | same | none |
| Software timeout | 1000 ms per chain, plus 2-jiffy and 20 / 400 ms ready polls | 1000 ms per chain | Complete chains promptly; a chain that never raises its IRQ is fatal in both |

## Not determined

| Item | Why |
|---|---|
| Whether the real MX30LF2G18AC answers the ONFI probe, and its parameter-page contents (`async_timing_mode`, `opt_cmd`, `ecc_bits`) | Chip behaviour, not in either tree. It decides the stock EDO switch (1.1.2) and several mainline branches (section 8) |
| Reset values of the GPMI, BCH and APBH registers | Neither driver states them; both rely only on SET/CLR writes and on the soft-reset bits |
| Exact mainline TIMING0/TIMING1 numbers | They depend on what `clk_round_rate` returns for 22 / 80 / 100 MHz in the running clock tree |
| The board device tree mainline would use for this unit (pinctrl, `nand-on-flash-bbt`, `fsl,use-minimum-ecc`, `fsl,no-blockmark-swap`, partitions) | Only the SoC `.dtsi` was in scope; its GPMI node is `disabled` and carries none of these |
| Which board-revision branch of `mx6_sabresd_board_init` the unit takes | Both branches that register GPMI use the same platform data (`S-board:3166-3167`, `3264-3265`), so the NAND path is the same either way |
| Stock partition table | `pdata->partitions` is unset; partitions would come from the kernel command line, which was not examined |
