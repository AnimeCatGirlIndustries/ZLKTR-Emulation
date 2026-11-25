# i.MX6 Quad fuses, temperature monitor and power domains: what the sources say

A digest made on 2026-11-14 for the fuse controller model (OCOTP_CTRL, with the temperature
monitor that needs one fuse word) and the power gating model (GPC with its PGC blocks, with
the anatop/PMU registers the domains use). It is an extract, not a spec: one reader, one
pass. Check a line against its source before building on it. The sources are not in the
repository.

How each statement is marked:

| Mark | Means |
|---|---|
| `RM s.s p. n` | the reference manual, section and printed page |
| `X-file:line` | a source file, keyed in section 1 |
| `unit: file` | read on the unit in hand, firmware 1.25, 2026-11-13; the file is in `../xz-vault/sittings/2026-11-xzii-bench/` |
| (inferred) | derived here from the sources named beside it; not stated by any of them |
| (sic) | reproduced as the source has it where it looks wrong |

Values that identify one unit (the unique ID words, the temperature calibration word, any
address or serial number) are not in this document. Where a model needs a value of that
kind, a made-up one of the same format is given and said to be made up.

## 1. Sources and what each settled

### 1.1 Documents and sources

| Key | Source | Settled |
|---|---|---|
| RM | i.MX 6Dual/6Quad Applications Processor Reference Manual, Rev. 2, 06/2014. Part 1: PDF page = printed page. Part 2: printed page = PDF page + 3828. Chapters 5 (Fusemap, pp. 335-350), 10.4.1.4.3 (pp. 530-531), 27 (GPC, pp. 1359-1410), 46 (OCOTP_CTRL, pp. 4021-4058), 50 (PMU, pp. 4431-4458), 60.7 (SRC_SCR, pp. 5069-5074), 62 (TEMPMON, pp. 5159-5164), 66.4.11 (DIGPROG, p. 5560) | every register map and reset value below; the read, write and reload procedures; the fuse fields; where the manual contradicts itself or the code |
| U- | stock U-Boot 2009.08, `pioneerdj_xdj_xz/BUILD/u-boot-2009.08` in the XDJ-XZ GPL release (`../xz-vault/vendor/pioneer-dj/xdj-xz/gpl-sources/pioneerdj_xdj_xz.tar.bz2`), configuration `mx6q_sabresd` with `CONFIG_PDJ=3` | what the boot loader reads and writes, and which fuse code the configuration compiles out |
| S-, G- | stock Linux 3.0.101, `.../BUILD/linux-3.0.101` (G- is the Vivante driver in `drivers/mxc/gpu-viv`) | the PU power sequence with its two unbounded polls, the fuse readers, the thermal driver, the Galcore start path |
| M- | mainline Linux 7.3.4, the kernel project, `xz-linux` | the same for the release kernel; which drivers fail without fuses |
| Q- | QEMU 10.2.1, `.cache/qemu/pristine/qemu-10.2.1` | what the SoC model answers today at each address |
| X- | this repository: `tools/qemu/xdj-xz/board.c`, `vivante.c`; xz-linux's `arch/arm/boot/dts/nxp/imx/`; `tools/emu/cases/bound.py` | what our machine adds and how unmapped addresses behave on it |
| unit | `../xz-vault/sittings/2026-11-xzii-bench/`: `stock-regs.txt`, `stock-survey-1.txt`, `stock-survey-2.txt`, `stock-dmesg.txt`, `boot-rehearsal/stock/` (`cpuinfo.txt`, `kallsyms.txt`) | eleven fuse words, the silicon revision, the stock kernel's messages on a real deck |
| probe | `.tmp/boot-rehearsal/probe-verified/` and `stock-probe-log/` (`kernel/kernel.log`, `kernel/monitor.log`, `result.json`) | the last kernel lines and the program counter of the stalled stock kernel on our machine |

The existing write-up of the unit's readings is
stock-software.md (xzii's `docs/boards/xdj-xz/stock-software.md`) (Secure boot: open; Compute,
memory, thermal; GPIO, fuses, Ethernet). It is extended here, not repeated.

### 1.2 File keys

| Key | File |
|---|---|
| U-gen | `cpu/arm_cortexa8/mx6/generic.c` |
| U-otp | `drivers/misc/imx_otp.c` |
| U-cmd | `common/cmd_imxotp.c` |
| U-rev | `board/freescale/common/fsl_sys_rev.c` |
| U-brd | `board/freescale/mx6q_sabresd/mx6q_sabresd.c` |
| U-cfg | `include/configs/mx6q_sabresd.h` |
| U-fec | `drivers/net/mxc_fec.c` |
| S-otp, S-otph | `drivers/char/fsl_otp.c`, `drivers/char/fsl_otp.h` |
| S-otpr | `drivers/char/regs-ocotp-v3.h` |
| S-names | `arch/arm/plat-mxc/devices/platform-imx-ocotp.c` |
| S-fuse | `arch/arm/plat-mxc/fuse.c` |
| S-cpuop | `arch/arm/mach-mx6/cpu_op-mx6.c` |
| S-fecm | `arch/arm/mach-mx6/mx6_fec.c` |
| S-viim | `arch/arm/plat-mxc/devices/platform-imx-viim.c`, `drivers/char/mxs_viim.c` |
| S-th | `drivers/mxc/thermal/thermal.c` |
| S-thdev | `arch/arm/plat-mxc/devices/platform-imx-anatop-thermal.c` |
| S-reg | `arch/arm/mach-mx6/mx6_anatop_regulator.c` |
| S-cpureg | `arch/arm/mach-mx6/cpu_regulator-mx6.c` |
| S-cpu, S-sys, S-pm, S-irq, S-mm, S-clk | `arch/arm/mach-mx6/cpu.c`, `system.c`, `pm.c`, `irq.c`, `mm.c`, `clock.c` |
| S-board | `arch/arm/mach-mx6/board-mx6q_sabresd.c` |
| S-gpudev | `arch/arm/plat-mxc/devices/platform-viv_gpu.c` |
| S-dvfs | `arch/arm/plat-mxc/dvfs_core.c` |
| G-drv, G-dev, G-os | `drivers/mxc/gpu-viv/hal/os/linux/kernel/gc_hal_kernel_driver.c`, `..._device.c`, `..._os.c` |
| G-k | `drivers/mxc/gpu-viv/hal/kernel/gc_hal_kernel.c` |
| G-hw | `drivers/mxc/gpu-viv/arch/XAQ2/hal/kernel/gc_hal_kernel_hardware.c` |
| G-vg | `drivers/mxc/gpu-viv/arch/GC350/hal/kernel/gc_hal_kernel_hardware_vg.c` |
| M-pd | `drivers/pmdomain/imx/gpc.c` |
| M-gpc | `arch/arm/mach-imx/gpc.c` |
| M-otp | `drivers/nvmem/imx-ocotp.c` |
| M-th | `drivers/thermal/imx_thermal.c` |
| M-reg | `drivers/regulator/anatop-regulator.c` |
| M-ana, M-mach | `arch/arm/mach-imx/anatop.c`, `mach-imx6q.c` |
| M-cf | `drivers/cpufreq/imx6q-cpufreq.c` |
| M-etna | `drivers/gpu/drm/etnaviv/etnaviv_gpu.c` |
| M-dtsi, M-q | `arch/arm/boot/dts/nxp/imx/imx6qdl.dtsi`, `imx6q.dtsi` |
| Q-soc, Q-soch | `hw/arm/fsl-imx6.c`, `include/hw/arm/fsl-imx6.h` |
| Q-ccm, Q-ccmh | `hw/misc/imx6_ccm.c`, `include/hw/misc/imx6_ccm.h` |
| Q-src, Q-srch | `hw/misc/imx6_src.c`, `include/hw/misc/imx6_src.h` |
| Q-mem | `system/memory.c` |
| X-board, X-gc | `tools/qemu/xdj-xz/board.c`, `tools/qemu/xdj-xz/vivante.c` |

### 1.3 Addresses

| Block | Base | Size in QEMU's header | Interrupt |
|---|---|---|---|
| OCOTP_CTRL | 0x021B_C000 | 0x4000 (Q-soch:125-126) | none used by any client |
| GPC, PGC, DVFSC | 0x020D_C000 | 0x4000 (Q-soch:223-224) | GIC SPI 89 (M-dtsi:909) |
| Anatop: PLLs, PMU, TEMPMON, USB analog | 0x020C_8000 | part of the CCM model, 0x5000 from 0x020C_4000 (Q-ccm:724-739) | TEMPMON alarm: GIC SPI 49 (M-dtsi:823), stock number 81 (`mach/mx6.h:417`) |
| SRC | 0x020D_8000 | 0x1000 (Q-src:271-272) | |
| GPU 3D (GC2000) | 0x0013_0000 | 0x4000 | SPI 9, stock 41 |
| GPU 2D (GC320) | 0x0013_4000 | 0x4000 | SPI 10, stock 42 |
| GPU VG (GC355) | 0x0220_4000 | 0x4000 | SPI 11, stock 43 |

GPU addresses and numbers: M-dtsi:229-250, M-q:201-210, stock `arch/arm/plat-mxc/include/mach/mx6.h:106-129, 362-364`.

## 2. OCOTP_CTRL

### 2.1 Register map (RM 46.5, pp. 4030-4032)

"SCT" means the map lists `_SET` (+0x4), `_CLR` (+0x8) and `_TOG` (+0xC) aliases.

| Offset | Name | Access (map) | Reset | SCT | Fields |
|---|---|---|---|---|---|
| 0x000 | OCOTP_CTRL | R/W | 0x0000_0000 | yes | [31:16] WR_UNLOCK: write 0x3E77 to allow one write; "automatically cleared after a successful write completion (clearing of BUSY)". [15:13] reserved. [12:11] reserved. [10] RELOAD_SHADOWS: set to reload; sets BUSY; cleared with BUSY by the controller. [9] ERROR: set only by the controller on an access to a locked region; "Reset this bit by writing a one to the SCT clear address space and not by a general write". [8] BUSY. [7] reserved. [6:0] ADDR: one of 128 words (0x00-0x7F); the controller keeps an internal copy while an access runs (RM 46.5.1 pp. 4032-4034) |
| 0x010 | OCOTP_TIMING | R/W | 0x0146_1299 | no | [31:28] reserved, reads 0. [27:22] WAIT = 5. [21:16] STROBE_READ = 6. [15:12] RELAX = 1. [11:0] STROBE_PROG = 0x299 (665). All in ipg_clk periods (RM 46.5.2 pp. 4034-4035) |
| 0x020 | OCOTP_DATA | R/W | 0 | no | [31:0] DATA: writing it starts a fuse write; shifts right with zero fill during programming; cannot be modified during the write (RM 46.3.1.3 p. 4025, 46.5.3 p. 4035) |
| 0x030 | OCOTP_READ_CTRL | R/W | 0 | no | [0] READ_FUSE: set to start a read of the word at CTRL[ADDR]. [31:1] reserved (RM 46.5.4 pp. 4035-4036) |
| 0x040 | OCOTP_READ_FUSE_DATA | R/W | 0 | no | [31:0] DATA: the word read; 0xBADABADA when ERROR is set (RM 46.3.1.2 p. 4024, 46.5.5 p. 4036) |
| 0x050 | OCOTP_SW_STICKY | R/W | 0 | no | [2] FIELD_RETURN_LOCK, [1] SRK_REVOKE_LOCK: once set, stay set until power-on reset. [0], [31:3] reserved (RM 46.5.6 p. 4037) |
| 0x060 | OCOTP_SCS | R/W | 0 | yes | [31] LOCK: locks the register until power-on reset. [30:1] SPARE, read/write. [0] HAB_JDE (RM 46.5.7 p. 4038) |
| 0x090 | OCOTP_VERSION | R | 0x0200_0000 | no | [31:24] MAJOR = 2, [23:16] MINOR = 0, [15:0] STEP = 0 (RM 46.5.8 p. 4039) |
| 0x400 + 0x10 * n | shadow of fuse word n | R (LOCK), R/W (others) | 0 in the map; loaded from the fuses after reset | no | section 3 |

| Point | Statement | Where |
|---|---|---|
| Reset and BUSY | "The shadow registers automatically load the appropriate OTP contents after reset is deasserted. During this load-time HW_OCOTP_CTRL_BUSY is set." The map still gives CTRL reset 0 | RM 46.3.5 p. 4029 against 46.5 p. 4030 |
| Bits 12 and 11 of CTRL | reserved in the manual; the stock header names them `CRC_FAIL` (0x1000) and `CRC_TEST` (0x800). No client in scope sets them | RM 46.5.1 p. 4034; S-otpr:44-45 |
| ADDR width | 7 bits in the manual; mainline masks 8 bits (0xFF) | RM 46.5.1; M-otp:44 |
| Shadow map gaps | the register list names words 0x00-0x0F, 0x18-0x23, 0x26, 0x27, 0x2D-0x2F only; the footprint figure marks 0x10-0x17, 0x24, 0x25, 0x28-0x2C and 0x30-0x7F reserved | RM 46.5 pp. 4031-4032, Fig. 46-2 p. 4027 |
| Read-locked shadow | reading returns 0xBADABADA and sets ERROR; later reads of unlocked shadows still work | RM 46.3.1.2 pp. 4023-4024 |
| When ERROR is set | a write to a shadow during a reload (the shadow is not updated); a write to a locked shadow; a read of a read-locked shadow; a program of a locked fuse word; a read of a read-locked fuse word | RM 46.3.1.3 p. 4025 |
| A request to a locked region | "no OTP access and no setting of HW_OCOTP_CTRL[BUSY]"; ERROR is set | RM 46.3.1.2 step 5, 46.3.1.3 step 5 |

### 2.2 Sequences as the manual gives them

| Operation | Steps | Where |
|---|---|---|
| Shadow read | read 0x400 + 0x10 * n. No other step | RM 46.3.1.2 p. 4023 |
| Fuse read | 1. set TIMING[STROBE_READ] and [RELAX] for the ipg_clk rate. 2. check CTRL[BUSY] and CTRL[ERROR] are clear. 3. write the address to CTRL[ADDR]. 4. set READ_CTRL[READ_FUSE]. 5. the controller clears BUSY when done. 6. read READ_FUSE_DATA | RM 46.3.1.2 p. 4024 |
| Fuse write | 1. set TIMING[STROBE_PROG] and [RELAX]. 2. check BUSY and ERROR are clear. 3. write the address to CTRL[ADDR] and 0x3E77 to CTRL[WR_UNLOCK], in one write if wished, for each write. 4. write the data to OCOTP_DATA: this sets BUSY and clears WR_UNLOCK; the controller reads the fuse word first and masks the data with it; a 1 bit programs, a 0 bit is ignored. 5. the controller clears BUSY | RM 46.3.1.3 pp. 4024-4025 |
| Write postamble | 2 us after BUSY clears before any further OTP operation | RM 46.3.1.4 p. 4026 |
| Write time | "numbers of 10 micro-seconds per word", in proportion to the 1 bits: half the bits of a word take 10 us x 16 | RM 46.3.1.3 p. 4025 |
| Reload | 1. set TIMING[STROBE_READ] and [RELAX]. 2. check BUSY and ERROR are clear. 3. set CTRL[RELOAD_SHADOWS]. 4. wait for BUSY and RELOAD_SHADOWS to clear | RM 46.3.1.1 p. 4023 |
| Timing rules | tRELAX = (RELAX + 1) / f_ipg > 16.2 ns. tPGM = ((STROBE_PROG + 1) - 2 (RELAX + 1)) / f_ipg = 10000 ns (9000 to 11000). tRD = ((STROBE_READ + 1) - 2 (RELAX + 1)) / f_ipg > 36 ns | RM 46.3.3 p. 4028 |

### 2.3 What each client does

Clock rate: the stock U-Boot reports ipg at 66,000,000 Hz on our machine (probe:
`uboot/console.log`). TIMING values below are for that rate (computed here).

| Step | U-Boot 2009.08 | Stock Linux 3.0.101 | Mainline 7.3.4 |
|---|---|---|---|
| Shadow reads with no controller access | 0x4E0 once per start, with CCGR2 CG6 forced on for the read and restored (U-gen:903-907) | 0x430 and 0x440 at device registration (S-fuse:23, 160); 0x440 for the top CPU rate (S-cpuop:342-365); 0x620 and 0x630 at board init (S-fecm:28-56; S-board:3149); 0x4E0 at thermal probe (S-thdev:26, S-th:996-1011). A misc device `mxs_viim` lets a program map the first 4 KiB of the block, with one page of the GPT, into its own memory (S-viim; S-board:3174) | none: every read goes through the driver |
| Fuse code compiled out | the MAC read (`CONFIG_GET_FEC_MAC_ADDR_FROM_IIM` is in the `#else` of `CONFIG_PDJ`, U-cfg:248-252; U-gen:1022-1038); the board id read of word 0x26 (U-rev:71, 89-138); `check_hab_enable`, the read of 0x460 (inside `CONFIG_SECURE_BOOT`, U-gen:1373, 1456-1466, which U-cfg does not define) | | |
| Driver entry | the `imxotp` command, `CONFIG_CMD_IMXOTP` (U-cfg:161, 267-272); no automatic caller in this configuration | sysfs files `/sys/fsl_otp/HW_OCOTP_*`, mode 0600, 128 of them (S-otp:155-163, 196; S-names:53-76); unit: `stock-survey-2.txt` lists them | nvmem device of 128 words, 512 bytes (M-otp:489-493, 618); cells in M-dtsi:1211-1225 |
| Clock | CCGR2 bits 13:12 set before, cleared after (U-gen:1195-1215) | `iim_clk` enabled at probe, left on (S-otp:183-186; S-names:73-75) | `IMX6QDL_CLK_IIM` on for each read or write (M-otp:182, 216; M-dtsi:1207) |
| Read: timing | TIMING = 0x002B_02BD: RELAX 0, STROBE_READ 43, STROBE_PROG 701, WAIT written 0 (U-otp:58-85) | the same formula, from the `iim_clk` rate; the same value if that clock is 66 MHz (S-otph:258-288) | none on the read path (M-otp:158-222) |
| Read: wait | up to 10001 reads of CTRL until (BUSY or ERROR) is 0 (U-otp:36-56) | the same, with `cpu_relax` (S-otp:50-64) | the same, with `cpu_relax` (M-otp:102-142) |
| Read: on timeout | prints "ERROR: otp_wait_busy timeout. 0x%X", writes ERROR to CTRL_CLR, then "ERROR: read preparation failed" (U-otp:47-52, 180-184) | `otp_show` returns 0 bytes: an empty file (S-otp:78-81) | -EPERM if ERROR is set, else -ETIMEDOUT; "timeout during read setup" (M-otp:121-139, 190-194) |
| Read: the word | CTRL = (CTRL and not ADDR and not WR_UNLOCK) or index; READ_CTRL = 1; wait as above; READ_FUSE_DATA (U-otp:113-135). A fuse read, not a shadow read | shadow 0x400 + 0x10 * index (S-otp:82; S-otph:253) | shadows 0x400 + 0x10 * i for each word of the request (M-otp:196-210) |
| Read: locked word | if the data is 0xBADABADA and CTRL[ERROR] is set: "ERROR: read fuse failed" (U-otp:196-203) | not checked | if a word is 0xBADABADA and ERROR is set: write ERROR to CTRL_CLR (M-otp:144-156, 206-207) |
| Read: range | index above 0x7F: "ERROR: invalid address." (U-otp:168-172; U-cfg:270) | index below 128 (S-otp:73-74) | words 0 to 127 (M-otp:171-172, 490) |
| Write: guard | `imxotp blow --force <index> <value>`; without `--force` it only prints (U-cmd:87-141) | any write to a sysfs file, parsed as `0x%x` (S-otp:108-128) | the nvmem write path (M-otp:313-477) |
| Write: timing and wait | TIMING as for read; wait (U-otp:97-100) | TIMING; wait; no regulator step (`regulator_name` unset, S-otph:307-332; S-names:72-76) | TIMING with WAIT kept from the register: relax 1, strobe_read 6, strobe_prog 663 at 66 MHz, so 0x0146_1297 from reset (M-otp:240-290); wait, "timeout during timing setup" |
| Write: unlock and data | CTRL = (CTRL and not ADDR) or index or 0x3E77 << 16; DATA = value; wait (U-otp:137-152) | CTRL = (CTRL and not ADDR) or index or 0x3E77 << 16, with the old WR_UNLOCK bits not cleared first; DATA = value; wait, its result ignored (S-otp:89-102) | CTRL = (CTRL and not ADDR) or word or 0x3E77_0000; DATA = value; wait; -EPERM "failed write to locked region" or -ETIMEDOUT "timeout during data write" (M-otp:378-455) |
| Write: postamble | `udelay(2000)` (U-otp:155) | `mdelay(2)` (S-otp:104) | `udelay(2)` (M-otp:464) |
| Write: reload | RELOAD_SHADOWS to CTRL_SET; `udelay(1)`; wait until BUSY, ERROR and RELOAD_SHADOWS are 0; then reads the word back as a fuse read (U-otp:102-111, 234-250) | RELOAD_SHADOWS to CTRL_SET; `udelay(1)`; the same wait (S-otph:333-348) | RELOAD_SHADOWS to CTRL_SET; the same wait (M-otp:467-470) |

What follows for a model (inferred): all three wait on CTRL with bounded loops, so a model
that never raises BUSY satisfies every read; ERROR must clear on a write of bit 9 to
CTRL_CLR (0x008) and must not clear on a plain write; CTRL_SET (0x004) must set
RELOAD_SHADOWS and the bit must read 0 again by the first poll.

## 3. The fuse words

One row per shadow register. "Fuse" is the bank and word, and the ADDR value for a fuse
read. Names are the manual's; where the stock name table differs it is given too
(S-names:53-70).

Readers: U = stock U-Boot, S = stock Linux, M = mainline. The stock sysfs driver and the
mainline nvmem device can read every word on request; only the fixed readers are listed.

| Offset | Fuse | Name | Meaning | Fixed readers | The unit's value |
|---|---|---|---|---|---|
| 0x400 | 0/0, 0x00 | LOCK | lock fields, section 3.1. Always read-only (RM 46.3.1.3 p. 4024) | none | 0x2022_0003 (unit: `stock-regs.txt`) |
| 0x410 | 0/1, 0x01 | CFG0 | UNIQUE_ID[31:0], also the SJC challenge (RM Table 5-10 p. 346) | none | present, not copied. 32 bits, unit: `stock-regs.txt` |
| 0x420 | 0/2, 0x02 | CFG1 | UNIQUE_ID[63:32] (RM p. 346; the table's own bit range reads "[42:32]" (sic)) | none | present, not copied. unit: `stock-regs.txt` |
| 0x430 | 0/3, 0x03 | CFG2 | [19:16] SI_REV; [21:20] NUM_CORES (00 four, 10 two); [24] SATA_RST_SRC (RM p. 346). Stock disable fuses: [30] OpenVG, [28] DSI/CSI2, [27] Ethernet, [26] MLB; a 1 means the block is not available (S-fuse:56-82) | S at device registration | 0x2002_001F: SI_REV 2, four cores, no disable fuse set; bits 29 and 4:0 are set and are in neither source (unit: `stock-regs.txt`) |
| 0x440 | 0/4, 0x04 | CFG3 | [17:16] SPEED_GRADING (RM p. 346). Stock disable fuses: [15] VPU, [10] DivX3, [9] RV, [8] Sorensen, [7] HDMI, [6] PCIe, [5] SATA, [4] DTCP, [3] GPU 2D, [2] GPU 3D (S-fuse:92-154) | S at device registration, and for the top CPU rate: the smaller of the fuse code and the command line's choice, printed as "arm_max_freq=" (S-cpuop:342-365); M: cell `speed_grade`, byte 0x10 (M-dtsi:1211-1213; M-q:52-53; M-cf:226-268) | 0x0062_0302: speed grade 2; RV and Sorensen disabled; 3D, 2D, VPU available; bits 22, 21 and 1 are set and are in neither source (unit: `stock-regs.txt`) |
| 0x450 | 0/5, 0x05 | CFG4 | BOOT_CFG1 [7:0], BOOT_CFG2 [15:8], BOOT_CFG3 [23:16], BOOT_CFG4 [31:24] (RM Tables 5-1, 5-9 pp. 335, 343-344) | none | not read on the unit |
| 0x460 | 0/6, 0x06 | CFG5 | [1] SEC_CONFIG[1]; [3] DIR_BT_DIS; [4] BT_FUSE_SEL; [15:8] DDR3_CONFIG; [20] SJC_DISABLE; [21] WDOG_ENABLE; [23:22] JTAG_SMODE; [26] KTE; [27] JTAG_HEO; [28] TZASC_ENABLE; [29] SDMMC_HYS_EN; [30] eMMC_RESET_EN (RM pp. 347-348) | U only with secure boot built in (not this build) | 0x0: open, boot configuration not taken from fuses, JTAG enabled, watchdog fuse off (unit: `stock-regs.txt`) |
| 0x470 | 0/7, 0x07 | CFG6 | [7:0], [15:8] NAND read command codes; [20] BT_LPB_POLARITY; [22:21] LPB_BOOT; [30:24] MMC_DLL_DLY (RM pp. 348-349) | none | not read |
| 0x480 | 1/0, 0x08 | MEM0 | [7:6] temperature grade: 00 commercial 0 to 95 C, 01 extended commercial -20 to 105, 10 industrial -40 to 105, 11 automotive -40 to 125 (RM p. 349) | M: cell `temp_grade`, byte 0x20 (M-dtsi:1219-1221; M-th:421-451) | not read |
| 0x490-0x4C0 | 1/1-1/4, 0x09-0x0C | MEM1-MEM4 | memory trim (RM 46.5.18-21) | none | not read |
| 0x4D0 | 1/5, 0x0D | ANA0 | [31] power-gate cores 2 and 3 (dual parts) (RM p. 349) | none | not read |
| 0x4E0 | 1/6, 0x0E | ANA1 | temperature calibration, section 4.2 | U at every start; S at thermal probe; M: cell `calib`, byte 0x38 (M-dtsi:1215-1217) | present, not copied: it is a per-part trim. Its HOT_TEMP field is 125. unit: `stock-regs.txt` and `stock-dmesg.txt:206` |
| 0x4F0 | 1/7, 0x0F | ANA2 | [15:0] USB_VID, [31:16] USB_PID (RM p. 349) | none | not read |
| 0x500-0x570 | 2/0-2/7, 0x10-0x17 | reserved in the manual; `OTPMK0`-`OTPMK7` in the stock table | not described | none | not read |
| 0x580-0x5F0 | 3/0-3/7, 0x18-0x1F | SRK0-SRK7 | SRK_HASH[255:0] (RM p. 349) | none | SRK0 is given as 0x0 in stock-software.md; `stock-regs.txt` does not hold it |
| 0x600 | 4/0, 0x20 | RESP0 | SJC_RESP[31:0]; read and write locked by SJC_RESP_LOCK (RM pp. 349, 4054) | none | not read |
| 0x610 | 4/1, 0x21 | HSJC_RESP1 | SJC_RESP[55:32] in [23:0] | none | not read |
| 0x620 | 4/2, 0x22 | MAC0 | MAC_ADDR[31:0] (RM p. 349) | M: cell `mac-address`, bytes 0x88-0x8D, on the Ethernet node (M-dtsi:1087-1088, 1223-1225); the driver reverses the six bytes (M-otp:224-235). S at board init: an invalid address is replaced by a random one, and the command line's `fec_mac=` wins over both (S-fecm:30-56; `drivers/net/fec.c:2078-2101`). U: none in this build | 0x0 (unit: `stock-regs.txt`) |
| 0x630 | 4/3, 0x23 | MAC1 | MAC_ADDR[47:32] in [15:0] | as MAC0 | 0x0 |
| 0x640, 0x650 | 4/4, 4/5, 0x24, 0x25 | reserved; `HDCP_KSV0`, `HDCP_KSV1` in the stock table | not described | none | not read |
| 0x660 | 4/6, 0x26 | GP1 | general purpose (RM p. 350). The reference U-Boot keeps a board id in [15:8]; that code is compiled out here | none | 0x0 |
| 0x670 | 4/7, 0x27 | GP2 | general purpose | none | 0x0 |
| 0x680-0x6C0 | 5/0-5/4, 0x28-0x2C | reserved; `DTCP_KEY0`-`DTCP_KEY4` in the stock table | not described | none | not read |
| 0x6D0 | 5/5, 0x2D | MISC_CONF | [5:0] PAD_SETTINGS (RM p. 350) | none | not read |
| 0x6E0 | 5/6, 0x2E | FIELD_RETURN | [0] FIELD_RETURN | none | not read |
| 0x6F0 | 5/7, 0x2F | SRK_REVOKE | not described beyond the name (RM 46.5.41 p. 4058) | none | not read |
| 0x700-0xB70 | 6/0-14/7, 0x30-0x77 | reserved; `HDCP_KEY0`-`HDCP_KEY71` in the stock table | not described | none | not read |
| 0xB80-0xBF0 | 15/0-15/7, 0x78-0x7F | reserved; `CRC0`-`CRC7` in the stock table | not described | none | not read |

### 3.1 LOCK (0x400) fields (RM 46.5.9 pp. 4039-4042, Table 5-2 pp. 335-336, Table 5-10 pp. 344-346)

Two-bit fields: bit 1 = shadow write blocked ("override protect"), bit 0 = fuse program
blocked ("write protect").

| Bits | Field | Locks | The unit |
|---|---|---|---|
| 1:0 | TESTER | 0x410-0x440 | 3: both |
| 3:2 | BOOT_CFG | 0x450-0x470 | 0: open |
| 5:4 | MEM_TRIM | 0x480-0x4C0 | 0 |
| 6 | SJC_RESP | 0x600, 0x610: read, write, override and program | 0 |
| 7 | reserved | | 0 |
| 9:8 | MAC_ADDR | 0x620, 0x630 | 0 |
| 11:10 | GP1 | 0x660 | 0 |
| 13:12 | GP2 | 0x670 | 0 |
| 14 | SRK | 0x580-0x5F0: write and override | 0 |
| 17:15 | reserved | | bit 17 set |
| 19:18 | ANALOG | 0x4D0-0x4F0 | 0 |
| 21:20 | reserved | | bit 21 set |
| 22 | MISC_CONF | 0x6D0 | 0 |
| 29:23 | reserved | | bit 29 set |
| 31:30 | UNALLOCATED | | 0 |

Three bits are set on the unit that the manual calls reserved. The manual's own note says
reserved fuses "can be read as either '0' or '1'" (RM 5.1 p. 335).

### 3.2 Fields where the sources disagree

| Field | One source | Another |
|---|---|---|
| SI_REV (0x430[19:16]) | "0000 - Revisions 1.0, 1.1, 1.2; 0010 - Revision 1.3" (RM Table 5-3 p. 336) | "0 - Revision 1.0, 1.1, 1.2; 1 - Revision 1.2.2; 2 - Revision 1.2.3" (RM Table 5-10 p. 346). The unit reads 2 here and 5 in DIGPROG (section 6.3) |
| SPEED_GRADING (0x440[17:16]) | 00 = 800 MHz, 01 = 852 MHz, 10 = 1.0 GHz, 11 reserved (RM p. 346) | 00 = 792 MHz, 01 = 852 MHz, 10 = 996 MHz, 11 = 1.2 GHz (M-cf:242-247). The unit reads 2 and runs at 996 MHz (unit: `stock-survey-2.txt`) |
| SEC_CONFIG[1] (0x460[1]) | function column: "Select polarity of GPIO pin used for LPB indication" (sic); settings column: open or closed (RM p. 347) | the stock U-Boot tests bit 1 for "HAB enabled" (U-gen:1461-1463) |
| Boot from fuses | BT_FUSE_SEL = 0 with BOOT_MODE = 10: the boot configuration comes from GPIO pins; with BOOT_MODE = 00 the ROM goes to the serial downloader (RM p. 347) | the unit has BT_FUSE_SEL = 0 and starts from NAND, so its boot mode pins select internal boot and its configuration is strapped on pins (inferred) |

## 4. TEMPMON and the calibration fuse

### 4.1 Registers (RM 62.3 pp. 5161-5164; MISC bits RM 50.7.5, 50.7.6)

| Offset in anatop | Name | Reset | SCT | Fields |
|---|---|---|---|---|
| 0x180 | TEMPMON_TEMPSENSE0 | 0x0000_0001 | yes | [31:20] ALARM_VALUE: the count that raises the alarm interrupt. [19:8] TEMP_CNT: last measured count, read-only. [7:3] reserved. [2] FINISHED: "the latest temp is valid"; "should be cleared by the sensor after the start of each measurement". [1] MEASURE_TEMP: starts measuring; with MEASURE_FREQ = 0 one conversion. [0] POWER_DOWN |
| 0x190 | TEMPMON_TEMPSENSE1 | 0x0000_0001 | yes | [15:0] MEASURE_FREQ: RTC (32.768 kHz) periods between automatic repeats; 0 = single. [31:16] reserved |
| 0x150 | PMU_MISC0 | 0x0400_0000 | yes | [3] REFTOP_SELFBIASOFF: all three clients set it. [7] REFTOP_VBGUP: status, bandgap stable |
| 0x160 | PMU_MISC1 | 0 | yes | [29] IRQ_TEMPSENSE, write 1 to clear |

The alarm compares counts: the count falls as the temperature rises (RM Fig. 62-2 p.
5160), so the alarm condition is TEMP_CNT at or below ALARM_VALUE (inferred from the
figure and from both drivers' alarm arithmetic; the manual's figure text says "Counter >
Alarm ?").

### 4.2 The calibration word, OCOTP_ANA1 (RM Table 62-1 p. 5161)

| Bits | Field | Meaning |
|---|---|---|
| 31:20 | ROOM_COUNT (N1) | TEMP_CNT after a measurement at 25.0 C |
| 19:8 | HOT_COUNT (N2) | TEMP_CNT after a measurement at HOT_TEMP |
| 7:0 | HOT_TEMP (T2) | the hot test point, 1 C per bit |

A made-up word of this format, used in the examples below: 0x5DC5_287D (N1 = 1500,
N2 = 1320, T2 = 125).

### 4.3 The formula each source uses

| Source | Formula | Where |
|---|---|---|
| Manual | T = T2 - (N - N2) (T2 - 25.0) / (N1 - N2) | RM 62.2 pp. 5160-5161 |
| U-Boot, and stock Linux without `use_calibration` on the command line | ratio = ((15976 N1 - 4297157) + 50000) / 100000 in integers ("slope = 0.4297157 - 0.0015976 x 25C fuse"); raw_n40c = N1 + 13 ratio / 20; T = (raw_n40c - N) 100 / ratio - 40. N2 and T2 are not used | U-gen:110-112, 915-938, 973; S-th:136, 892-910 |
| Stock Linux with `use_calibration` | ratio = (N1 - N2) 100 / (T2 - 25); the rest the same | S-th:864-871, 906 |
| Mainline | c1 = 10^10 / (15423 N1 - 4148468); c2 = N1 c1 + 28581; T [mC] = c2 - N c1. N2 and T2 are not used | M-th:392-418, 279 |

For the made-up word, with the count the manual's formula gives for each temperature
(computed here): ratio 197, raw_n40c 1628, c1 526, c2 817581.

| True temperature (manual formula) | Count | Stock reports | Mainline reports |
|---|---|---|---|
| 25 C | 1500 | 24 C | 28.581 C |
| 45 C | 1464 | 43 C | 47.517 C |
| 60 C | 1437 | 56 C | 61.719 C |
| 85 C | 1392 | 79 C | 85.389 C |
| 100 C | 1365 | 93 C | 99.591 C |

One count cannot make the three agree: the clients differ by 4 to 7 C over this range.

### 4.4 The measurement sequence each client runs

| Step | U-Boot (U-gen:896-982, at every start from `print_cpuinfo`, :1011) | Stock Linux (S-th:273-353, every 2 s) | Mainline (M-th) |
|---|---|---|---|
| Fuse check | 0, 0xFFFFFFFF or [31:20] = 0: returns -40 and prints "Temperature: can't get valid data!" with no register access (:908-909, :1000) | the same three cases: "invalid calibration data, disable cooling!!!", ratio 145, cooling off so the alarm handler does nothing; `disable_irq` is called with the interrupt number still 0, since it is assigned later (:883, :1020); the zone still registers and measures (:877-885) | 0 or 0xFFFFFFFF: "invalid sensor calibration data", -EINVAL, the driver does not bind (:377-380, :632-636) |
| Power up | POWER_DOWN to TEMPSENSE0_CLR (:942) | if POWER_DOWN reads 1: POWER_DOWN to TEMPSENSE0_CLR, bit 3 to MISC0_SET (:291-298) | at probe: POWER_DOWN and MEASURE_TEMP to TEMPSENSE0_CLR, 0xFFFF to TEMPSENSE1_CLR, bit 3 to MISC0_SET, POWER_DOWN to TEMPSENSE0_SET (:645-656) |
| Period | TEMPSENSE1 read, [15:0] = 327, plain write (:946-949) | in the same branch: TEMPSENSE1 [15:0] = 3276, plain write (:301-304) | 0xFFFF to TEMPSENSE1_CLR, 3277 to TEMPSENSE1_SET (:701-706) |
| Start | MEASURE_TEMP to _CLR, FINISHED to _CLR, MEASURE_TEMP to _SET (:951-956) | the same three writes on every reading (:306-311) | POWER_DOWN to _CLR, MEASURE_TEMP to _SET, sleep 20 to 50 us; the same in runtime resume (:712-717, :826-844) |
| Wait | five times over: poll TEMPSENSE0 until FINISHED, `udelay(10000)` between reads, no limit; then read TEMP_CNT and write FINISHED to _CLR (:960-969). The measurement is started once, so FINISHED has to set again by itself four times | poll until FINISHED, `msleep(10)` between reads, limit 500 ms: "Thermal sensor timeout, retry!" and the reading is skipped (:316-323); then FINISHED to _CLR (:327-328) | no wait: one read of TEMPSENSE0; FINISHED clear gives -EAGAIN (:267-270). FINISHED is never written |
| Range check | average of five; above raw_n40c gives -40, which prints "can't get valid data!" (:971-975, :996-1000) | outside [N1 - ratio, raw_n40c]: "Invalid temperature, force it to 25C" (:334-339) | none |
| Hot | 80 C or more: prints "CPU is %d C, too hot to boot, waiting...", waits 5 s and measures again, without limit (:987-995) | the alarm interrupt handler resets the system: "Chip is too hot, reboot!!!" (:919-929) | the passive trip is the grade's maximum less 10 C, the critical trip less 5 C (:449-450) |
| Alarm | none | if ALARM_VALUE reads 0: ALARM_VALUE = N1 - ratio (100 - 25) / 100, written through _CLR then _SET (:261-270, :348-350, :912) | ALARM_VALUE = (c2 - trip) / c1 through _CLR then _SET (:234-252); reads MISC1 only on i.MX6SX |
| Power down | POWER_DOWN to _SET after the readings (:977-978) | on suspend only | runtime suspend: MEASURE_TEMP to _CLR, POWER_DOWN to _SET (:797-814) |
| Clock | none | `pll3_main_clk` enabled once the fuse is valid (:913, :1003) | `IMX6QDL_CLK_PLL3_USB_OTG` (M-dtsi:827; :663-676) |

### 4.5 What a model has to return

| Need | Why | Source |
|---|---|---|
| ANA1 non-zero, not all ones, [31:20] non-zero | each client's validity test | 4.4, Fuse check |
| N1 large enough that 15423 N1 > 4148468 and 15976 N1 > 4297157 (N1 at least 269) | the divisors of the two code formulas; mainline divides by the first | M-th:414; S-th:904 (inferred) |
| TEMPSENSE0 reads POWER_DOWN = 1 at reset | the stock driver writes the period only in the branch that sees POWER_DOWN set | S-th:291-305; RM reset 0x1 |
| the `_SET`, `_CLR` aliases of TEMPSENSE0, TEMPSENSE1 and MISC0 act on the register | every start and stop goes through them | 4.4 |
| FINISHED sets after MEASURE_TEMP is set with POWER_DOWN clear, within 20 us of guest time for mainline | mainline reads once after a 20 to 50 us sleep; the others poll | M-th:717 |
| FINISHED clears when the guest writes it to `_CLR`, and sets again while MEASURE_TEMP stays set and MEASURE_FREQ is not 0 | the U-Boot loop takes five readings from one start, with no limit on the wait | U-gen:960-969 |
| TEMP_CNT between N1 - ratio and N1 + 13 ratio / 20 (1303 to 1628 for the made-up word) | the stock range check; outside it the stock driver reports 25 C | S-th:334-339 |
| TEMP_CNT above the alarm counts the clients write, and no alarm interrupt unless a case raises one | the stock handler resets the machine; mainline's critical trip shuts down | S-th:919-929; M-th:449-450 |
| the count the model returns for a set temperature comes from one stated formula | the three clients then report different temperatures, as on a deck (4.3) | |

The unit reported 49 C with the stock program running (unit: `stock-survey-2.txt`).

## 5. GPC and PGC

### 5.1 Register map

| Offset | Name | Access | Reset | Fields | Where |
|---|---|---|---|---|---|
| 0x000 | GPC_CNTR | R/W | 0x0010_0000 | [31:23] reserved, read 0. [22] reserved. [21] GPCIRQM: 1 = interrupt/event masked. [20] reserved, "always has the value 1". [19:17] reserved, 0. [16] DVFS0CR, read-only. [15:6] reserved, 0. [5], [4] reserved. [3:2] reserved, 0. [1] gpu_vpu_pup_req: "GPU/VPU Power Up request. Self-cleared bit." [0] gpu_vpu_pdn_req: "GPU/VPU Power Down request. Self-cleared bit." Both carry the note "Power switch for GPU/VPU power domain is controlled by ANALOG configuration, not GPU/VPU PGC signals" | RM 27.8.1 pp. 1379-1381 |
| 0x004 | GPC_PGR | R/W | 0 | [30:29] DRCIC, a debug mux. Others read 0 | RM 27.8.2 p. 1382 |
| 0x008, 0x00C, 0x010, 0x014 | GPC_IMR1-IMR4 | R/W | 0 | masks for IRQ[63:32], [95:64], [127:96], [159:128]: 1 = masked | RM 27.8.3-6 pp. 1382-1384 |
| 0x018, 0x01C, 0x020, 0x024 | GPC_ISR1-ISR4 | R | 0 | status of the same interrupts | RM 27.8.7-10 pp. 1384-1385 |
| 0x180-0x1C0 | DVFSC block, 17 registers | mixed | THRS 0x0FAF_003E, COUN 0x0007_0020, EMAC 0x4, CNTR 0x0900_000E, PT0-PT3 0x10, the rest 0 | load tracking | RM 27.10 pp. 1391-1410 |
| 0x260 | PGC_GPU_CTRL | R/W | 0 | [0] PCR: 1 = "Switch off power when pdn_req is asserted". "PCR must not change from power-down request (pdn_req) assertion until the target subsystem is completely powered up" | RM 27.9.1 pp. 1386-1387 |
| 0x264 | PGC_GPU_PUPSCR | R/W | 0x0000_0F01 | [13:8] SW2ISO = 15, [5:0] SW = 1, in IPG clocks; neither may be 0 | RM 27.9.2 p. 1387 |
| 0x268 | PGC_GPU_PDNSCR | R/W | 0x0000_0101 | [13:8] ISO2SW = 1, [5:0] ISO = 1, in IPG clocks; neither may be 0 | RM 27.9.3 p. 1388 |
| 0x26C | PGC_GPU_SR | R/W | 0 | [0] PSR: set by hardware when the domain was powered down for the last request; write 1 to clear | RM 27.9.4 pp. 1388-1389 |
| 0x2A0 | PGC_CPU_CTRL | R/W | 0 | [0] PCR | RM 27.9.5 p. 1389 |
| 0x2A4 | PGC_CPU_PUPSCR | R/W | 0x0000_0F01 | as the GPU one, counted in 32 kHz clocks; SW2ISO to exceed the LDO ramp-up time | RM 27.9.6 p. 1390 |
| 0x2A8 | PGC_CPU_PDNSCR | R/W | 0x0000_0101 | the field text says 32 kHz clocks; the stock kernel's comment says "counts in IPG_CLK cycles" | RM 27.9.7 pp. 1390-1391; S-sys:198-200 |
| 0x2AC | PGC_CPU_SR | R/W | 0 | [0] PSR | RM 27.9.8 p. 1391 |

| Point | Statement | Where |
|---|---|---|
| PGC access | "can be accessed only in supervisor mode"; an unimplemented address "might trigger a bus transfer error"; all byte-accessible | RM 27.9 pp. 1385-1386 |
| Offsets the code uses and the map lacks | 0x200-0x20C (PCI) and 0x240-0x24C (DISP) are in mainline's readable ranges; on i.MX6Q the driver creates domains 0 and 1 only and never touches them (M-pd:25-34, 295-299, 327-332, 470-471). The stock kernel writes 0x240-0x24C only on i.MX6SL (S-pm:53-56, 189-222) | |
| GPC_CNTR bit 22 | reserved in the manual; mainline names it `L2_PGE` and writes it only from i.MX6SX code (M-gpc:25, 51-60) | |
| GPC_CNTR bits used by the stock DVFS driver | `MXC_GPCCNTR_STRT`, `ADU`, `FUPD`, `GPCIRQM`, with unbounded polls on STRT (S-dvfs:256, 357), and the DVFSC block; reached only once DVFS is started through sysfs or on resume (S-dvfs:903-908, 1074-1078). Not tabulated here | |

### 5.2 Sequences as the manual gives them

The manual gives no step list with times for the GPU domain. What it has:

| Operation | Statement | Where |
|---|---|---|
| GPU, 3D, 2D and VPU: power down | 1. disable the GPU3D, GPU2D and VPU clocks in the CCM. 2. set PDNSCR ISO ("the delay between the power-down request to enabling the LDO domain isolation"), PUPSCR SW2ISO ("the power-up request to the LDO domain isolation disabling"), CTRL[PCR] "to allow the power down of the block", then "Configure the GPC/PGC GPC_CNTR to power down GPU3D, GPU2D and VPU" | RM 10.4.1.4.3.2 p. 531 |
| The three "can be power gated (together) independently of Cortex-A9 power gating"; no state retention for their logic or memories | | RM 10.4.1.4 p. 530 |
| Reset after power up | "The Power Gated modules require reset after powering up", by a GPC-SRC handshake (figure only) | RM 27.6 p. 1377 |
| The supply | the LDO_PU regulator "powers the GPU, VPU, and display portions of the chip"; REG1_TARG = 0 is "Power gated off" | RM 50.2 p. 4433, 50.7.4 p. 4447 |
| ARM core: power down | 1. software saves the core registers. 2. set PGC_CPU_PDNSCR ISO and ISO2SW, PGC_CPU_PUPSCR SW and SW2ISO, PGC_CPU_CTRL[PCR]. 3. execute WFI. "Power Gating (PGC) is applied to the ARM CPU only in STOP low power mode" | RM 10.4.1.4.3.1 p. 530, 27.6 p. 1376 |
| ARM core: power up | an unmasked interrupt asserts; the power-up request goes to GPC and CCM; the modules power up "according to PGC settings" | RM 27.6 pp. 1376-1377 |

### 5.3 The PU domain, three clients side by side

Each list is in the order the code runs. "RMW" = read, modify, write of the whole register.

Power down:

| # | U-Boot, once at `arch_cpu_init` (U-gen:1156-1170) | Stock Linux, `pu_disable` (S-reg:262-310) | Mainline, `imx6_pm_domain_power_off` (M-pd:60-86) |
|---|---|---|---|
| 1 | RMW 0x260: bit 0 set | RMW anatop 0x170 (MISC2): bit 13 (REG1 brownout enable) cleared | read 0x268: iso = [5:0], iso2sw = [13:8] |
| 2 | RMW 0x000: bit 0 set | RMW 0x260: bit 0 set | 0x260: bit 0 set (read, write only if it changes) |
| 3 | poll: `while (GPC_CNTR & 1)`, no delay, no limit | RMW 0x000: bit 0 set | 0x000: bit 0 set (the same) |
| 4 | RMW anatop 0x140: REG1_TRG = 0, REG2_TRG = 0x14 (1.200 V); REG0 unchanged | poll: `while (GPC_CNTR & 1)`, no delay, no limit | `udelay(ceil((iso + iso2sw) / ipg MHz))`: 1 us for the reset value at 66 MHz. No poll |
| 5 | | with the LDOs enabled only (not this board): RMW 0x014 (IMR4): bit 31 set | `regulator_disable`: anatop 0x140 REG1_TRG = 0 (M-reg:69-72) |
| 6 | | RMW anatop 0x140: REG1_TRG = 0 (when the PU supply is internal, as here) | |
| 7 | | RMW anatop 0x160 (MISC1): bit 31 set, which clears IRQ_DIG_BO | |

Power up:

| # | U-Boot | Stock Linux, `pu_enable` (S-reg:158-260) | Mainline, `imx6_pm_domain_power_on` (M-pd:88-129) |
|---|---|---|---|
| 1 | none: the boot loader leaves the domain off | first call: `clk_get` of `gpu3d_clk`, `gpu3d_shader_clk`, `gpu2d_clk`, `gpu2d_axi_clk`, `openvg_axi_clk` (`vpu_clk` is tested and never fetched, :173) | `regulator_enable`: anatop 0x140 REG1_TRG = the saved selector, 22 (1.250 V) if it read 0 at probe, or 0x1F if the regulator is in bypass (M-reg:60-67, 267-279) |
| 2 | | RMW anatop 0x140: REG1_TRG = REG2_TRG ("Track the voltage of VDDPU with VDDSOC") | the regulator core's ramp delay: steps x (64 << MISC2[27:26]) / 24 + 1 us, from a read of anatop 0x170 (M-reg:34-58; M-dtsi:795-797) |
| 3 | | `udelay(150)` | clocks on: GPU3D_CORE, GPU3D_SHADER, GPU2D_CORE, GPU2D_AXI, OPENVG_AXI, VPU_AXI (M-dtsi:926-931) |
| 4 | | clocks on: the five above (and `clk_enable(NULL)` for the VPU) | 0x260: bit 0 set |
| 5 | | RMW 0x260: bit 0 set | 0x000: bit 1 set |
| 6 | | RMW 0x000: bit 1 set | poll: read 0x000 until bit 1 is 0, 1 us between reads, limit 50 us; on the limit prints "powerup request on domain PU timed out" and carries on |
| 7 | | poll: `while (GPC_CNTR & 2)`, no delay, no limit | sleep 5 to 10 us |
| 8 | | RMW anatop 0x170: bit 13 set | clocks off; returns 0 in every case |
| 9 | | with the LDOs enabled only: RMW 0x014: bit 31 cleared | |
| 10 | | clocks off | |

When each runs:

| Client | When |
|---|---|
| U-Boot | once, before the console is up |
| Stock Linux | through the regulator `cpu_vddgpu`, the supply name of the anatop `vddpu` regulator (S-reg:348-361, 445-451, 589). Galcore takes it with `regulator_get(pdev, "cpu_vddgpu")` (G-dev:374) and enables it for the first core that powers up and disables it when the last powers down (G-os:7038, 7171). The stock VPU driver was not read |
| Mainline | once at the domain's probe (M-pd:193-195), then by the generic power domain code as the devices in the domain suspend and resume. The devices are `gpu_3d`, `gpu_2d`, `vpu` (M-dtsi:237, 248, 524) and `gpu_vg` (M-q:208); etnaviv takes the domain with `pm_runtime_get_sync` (M-etna:839, 994) |

On this board the stock kernel runs in "ldo_bypass" (unit: `stock-dmesg.txt:129`): before
any of this, `mx6_cpu_regulator_init` writes REG0_TRG, REG1_TRG and REG2_TRG = 0x1F and
sets bit 31 of IMR4 (S-cpureg:125-139). The board file sets no name for the PU supply
(S-board:3094-3095 set the other two; S-board:2895-2897), so `regulator_get(NULL, NULL)`
fails with "_regulator_get: get() with no identifier" and "mx6_cpu_regulator_init: failed
to get pu regulator" (S-cpureg:112-115). The unit prints both (unit:
`stock-dmesg.txt:130-131`), and so does our machine (probe: `stock-probe-log`
`kernel.log`): the message is normal and is not the fault.

### 5.4 The ARM domain and the interrupt masks

| Use | U-Boot | Stock Linux | Mainline |
|---|---|---|---|
| PGC_CPU registers at run time | none | none unless a stop mode is entered: PUPSCR = 0x0F0F, PDNSCR = 0x0101, and for dormant CTRL = 1 (S-sys:197-204); saved and restored around suspend (S-pm:243-246, 271-273) | none: the ARM domain is `GENPD_FLAG_ALWAYS_ON` with no callbacks (M-pd:252-257). On suspend with the core off: 0x2A0 = 1, then 0 on resume (M-gpc:46-49, 62-87). PUPSCR and PDNSCR are written only from i.MX6SX idle code |
| IMR1-IMR4 at start | none | with wait mode on (the default, S-cpu:36): IMR2 = 0x0040_0000, IMR3 = 0x2000_0000 (S-irq:121-124); in bypass IMR4 bit 31 set (S-cpureg:136-138) | all four = 0xFFFF_FFFF at interrupt controller init (M-gpc:255-257) |
| IMR at run time | none | one bit RMW per call around low-power entry (S-sys:86-96, 186); all four written on wake-source set-up (S-sys:80-83) | one bit RMW on every mask and unmask of an interrupt routed through the GPC (M-gpc:125-157): the register has to read back what was written |
| ISR1-ISR4 | none | read after resume (S-pm:300-307) | not read |
| PGC_GPU_SR, PGC_CPU_SR, GPC_PGR | none | none | none |

## 6. Anatop and PMU registers on these paths

### 6.1 PMU_REG_CORE, 0x140 (RM 50.7.4 pp. 4446-4448; map p. 4437)

Reset 0x0040_2010. The map lists no SET, CLR or TOG alias for it.

| Bits | Field | Meaning |
|---|---|---|
| 4:0 | REG0_TARG | ARM core supply target |
| 13:9 | REG1_TARG | VPU/GPU (PU) supply target |
| 22:18 | REG2_TARG | SOC supply target |
| 29 | FET_ODRIVE | stronger gate drive on the power-gating FETs; low-power modes only |
| others | reserved; the stock header names [8:5], [17:14], [26:23] `REGn_ADJ`, [28:27] `RAMP_RATE`, [31] `REF_SHIFT` (`regs-anadig.h:563-592`) | |

Target codes: 0x00 = power gated off; 0x01 = 0.725 V; each step 25 mV; 0x10 = 1.100 V;
0x1E = 1.450 V; 0x1F = FET fully on, no regulation (bypass).

| Client | Writes | Expects to read back |
|---|---|---|
| U-Boot | REG1 = 0, REG2 = 0x14 (5.3); from the reset value this leaves 0x0050_0010 (computed) | nothing |
| Stock Linux, bypass | REG0 = REG1 = REG2 = 0x1F: 0x007C_3E1F from the manual's reset value (S-cpureg:127-134); `pu_enable` copies REG2 into REG1; `pu_disable` zeroes REG1 | the fields as written: `pu_enable` reads REG2 to set REG1 (S-reg:201-208) |
| Stock Linux, voltage set through the anatop regulators (used when the LDOs are enabled; not this board's mode) | the field, then `udelay(steps x ((64 << MISC2 step time) / 24 + 1))` when the code rises (S-reg:82-156) | the field (S-reg:65-80) |
| Mainline | fields through `regulator-vddcore`, `-vddpu`, `-vddsoc`: shifts 0, 9, 18, width 5, code 1 = 725 mV, up to 1.450 V (M-dtsi:769-818); the cpufreq driver moves all three by operating point (M-cf:80-102, 174-182; M-q:24-39) | at probe the three fields: 0x1F means bypass; 0 is accepted for `vddpu` only (it becomes 22); 0 for the others fails the probe with "Failed to read a valid default voltage selector." (M-reg:261-288). After every write the field is read back by the regulator core |
| Mainline suspend | bit 29 through 0x144 and 0x148, which the manual's map does not list (M-ana:50-54) | not tabulated |

### 6.2 PMU_MISC0, MISC1, MISC2 (RM 50.7.5-7 pp. 4449-4458)

| Register | Bits | Use by the clients |
|---|---|---|
| MISC0, 0x150, reset 0x0400_0000, SCT | [7] REFTOP_VBGUP, status: "analog bandgap voltage is up and stable" | U-Boot polls it at start with no delay and no limit: `while (!(MISC0 & 0x80))` (U-gen:1093-1094). The manual's reset value has the bit clear |
| | [3] REFTOP_SELFBIASOFF | set through 0x154 by U-Boot (U-gen:1100-1101), stock thermal (S-th:297), mainline thermal (M-th:653) |
| | [12] STOP_MODE_CONFIG | read on the suspend paths (S-sys:210-211; S-pm:129; M-ana:41-46) |
| MISC1, 0x160, reset 0, SCT | [31] IRQ_DIG_BO, [30] IRQ_ANA_BO, [29] IRQ_TEMPSENSE, each write 1 to clear | stock `pu_disable` sets bit 31 by a plain RMW (S-reg:306-308) |
| MISC2, 0x170, reset 0x0027_2727, SCT | [29:28], [27:26], [25:24] REG2, REG1, REG0_STEP_TIME: 0 = 64, 1 = 128, 2 = 256, 3 = 512 periods of 24 MHz per 25 mV step | read for the ramp delay by both kernels (6.1) |
| | [13] REG1_ENABLE_BO; [21], [5] the same for REG2, REG0; [18:16], [10:8], [2:0] brownout offsets; [22], [14], [6] REGn_OK status | stock sets and clears bit 13 around the PU domain (5.3). No client reads the OK bits |
| | [7] named PLL3_disable in the manual's diagram | the stock clock code clears it through 0x178 when enabling PLL3 and sets it through 0x174 when disabling (S-clk:500, 529) |

### 6.3 USB_ANALOG_DIGPROG, 0x260 (RM 66.4.11 p. 5560)

| Item | Value | Where |
|---|---|---|
| Fields | [23:16] MAJOR_UPPER: 0x63 = i.MX 6Dual/6Quad. [15:8] MAJOR_LOWER: "0x00 silicon revision 1.x, 0x01 silicon revision 2.x". [7:0] MINOR: "0x00 silicon revision x.1, 0x01 silicon revision x.2" (sic) | RM p. 5560 |
| Reset in the manual | 0x0000_0000 (sic) | RM p. 5560 |
| U-Boot | reads 0x280 first (the SoloLite's register; chip id 0x60 there ends the search), then 0x260. system_rev = id << 12, or (major << 4) + 0x10, or minor, or 0x700 for the XZ board. Prints "TO%d.%d" from it | U-rev:74-94; U-gen:1006-1008 |
| Stock Linux | chip type = bits 23:16; revision = the low byte, 0 to 5 meaning 1.0 to 1.5 | S-mm:77-81; S-cpu:76-101 |
| Mainline | revision = ((bits 11:8 + 1) << 4) or bits 3:0; chip type = bits 23:16 | M-ana:94-156 |
| The unit | the stock kernel reports Revision 63715 (unit: `stock-survey-1.txt`), which is U-Boot's system_rev; undoing the arithmetic above gives DIGPROG = 0x0063_0005, revision 1.5 (inferred). The manual's minor table stops at 0x01 | |
| What changes with the revision | Stock: memory clocks in wait need 1.2 or later (S-cpu:243-245); suspend choices (S-sys:219, 264; S-pm:324). Mainline: the cpuidle driver is registered only above revision 1.1 ("WAIT mode is broken on imx6 Dual/Quad revision 1.0 and 1.1", M-mach:195-201) | |

### 6.4 PLL and USB registers

Only where one of these paths touches them.

| Register | Use |
|---|---|
| PLL_USB1, 0x010 (PLL3) | stock thermal enables `pll3_main_clk` once the fuse is valid (S-th:913); the enable waits for LOCK (bit 31) for 1.2 ms and then calls `panic("pll enable failed\n")` (S-clk:87, 482-505). Mainline's tempmon holds the PLL3 clock (M-dtsi:827) |
| PFD_480 0x0F0, PFD_528 0x100 | U-Boot gates and ungates all PFDs through the SET and CLR aliases at start (U-gen:1124-1148) |
| GPU clock roots and gates | in the CCM, not anatop; the stock clock code's waits there are bounded and end in `panic` (S-clk:1502-1504, 1560-1562, 1651-1653) |

## 7. What QEMU's SoC model answers today

### 7.1 By address

| Address | In QEMU 10.2.1 | Read | Write |
|---|---|---|---|
| 0x021B_C000 OCOTP | no device: the header has the address and nothing maps it (Q-soch:125-126; Q-soc has no OCOTP object) | 0 | dropped |
| 0x020D_C000 GPC | no device (Q-soch:223-224) | 0 | dropped |
| 0x0013_0000 GPU 3D, 0x0220_4000 GPU VG | no device. Our machine puts its 2D stand-in at 0x0013_4000 only (X-board:137-148) | 0 | dropped |
| 0x020C_4000 CCM | 35 words, 0x00-0x88; every write stored whole, no read-only bits (Q-ccm:466-492; Q-ccmh:18-49). The gate registers reset to all on | the stored word | stored |
| 0x020C_408C-0x020C_7FFF, 0x020C_8264-0x020C_8FFF | inside the CCM's container, no register (Q-ccm:724-739) | 0 | dropped |
| 0x020C_8000-0x020C_8263 anatop | 153 words (Q-ccmh:151), section 7.2 | | |
| 0x020D_8000 SRC | 18 words, 0x00-0x44; reset SCR 0x0000_0521, SRSR 0x1, SIMR 0x1F, all others 0 including SBMR1 and SBMR2 (Q-src:75-87). The manual gives SCR the same reset (RM 60.7 p. 5069) | the stored word; beyond 0x44: 0 and a guest-error log line | SCR: the core enable and core reset bits act on the CPUs and the reset bits clear; bits 3 and 12 (IPU resets) clear at once; every other bit is stored as written (Q-src:150-250; Q-srch:51-53) |

A read of an address with no device returns 0 (Q-mem:1335) and raises no fault on our
machine, because the board sets `ignore_memory_transaction_failures` (X-board:200).

SRC_SCR bits 1 (sw_gpu_rst), 2 (sw_vpu_rst) and 4 (sw_open_vg_rst) are each "a self
clearing bit" in the manual (RM 60.7.1 pp. 5073-5074). In QEMU they stay set once written.

### 7.2 The anatop block, register by register

Index = offset / 4. A write to an index the model has no case for is stored at that index;
a read returns what is stored there (Q-ccm:576-578, 673-678).

| Offset | Register | Reset in QEMU (Q-ccm:419-463) | Manual reset | SET, CLR, TOG in QEMU |
|---|---|---|---|---|
| 0x000 | PLL_ARM | 0x8001_3042 | | act on the register |
| 0x010, 0x020 | PLL_USB1, PLL_USB2 | 0x8001_2000 | | act |
| 0x030 | PLL_SYS | 0x8001_3001 | | act |
| 0x070, 0x0A0 | PLL_AUDIO, PLL_VIDEO | 0x8001_1006, 0x8001_100C | | act, except that QEMU takes 0x0B0 for PLL_VIDEO's TOG and 0x0B8 for its NUM (Q-ccmh:76-81); 0x0B0 is PLL_VIDEO_NUM in the stock clock code. Not on these paths |
| 0x0D0, 0x0E0 | PLL_MLB, PLL_ENET | 0x8001_0000, 0x8001_1001 | | act |
| 0x0F0, 0x100 | PFD_480, PFD_528 | 0x1311_100C, 0x1018_101B | | act |
| 0x110 | PMU_REG_1P1 | 0x0000_1073 | 0x0000_1073 | none: 0x114-0x11C are separate stored words |
| 0x120 | PMU_REG_3P0 | 0x0000_0F74 | 0x0000_0F74 | none. The stock `vdd3p0` regulator enables through 0x124 and tests 0x120 (S-reg:329-346), so it reads back as not enabled |
| 0x130 | PMU_REG_2P5 | 0x0000_5071 | 0x0000_5071 | none |
| 0x140 | PMU_REG_CORE | 0x0040_2010 | 0x0040_2010 | none; the manual lists none either |
| 0x150 | PMU_MISC0 | 0x0400_0080 | 0x0400_0000 | act |
| 0x160 | PMU_MISC1 | 0 | 0 | act; bits 31:29 are stored, not write-1-to-clear |
| 0x170 | PMU_MISC2 | 0x0027_2727 | 0x0027_2727 | act |
| 0x180 | TEMPMON_TEMPSENSE0 | 0 | 0x0000_0001 | none: 0x184, 0x188, 0x18C are separate stored words |
| 0x190 | TEMPMON_TEMPSENSE1 | 0 | 0x0000_0001 | none |
| 0x1A0-0x25C | USB analog | VBUS_DETECT 0x4, MISC 0x2, others 0 | | act for VBUS_DETECT, CHRG_DETECT, MISC |
| 0x260 | USB_ANALOG_DIGPROG | 0x0063_0000 | 0x0000_0000 (sic) | writable: stored like any word |

Every PLL has LOCK (bit 31) set at reset. A whole-word write that leaves bit 31 clear
clears it, since writes are stored as given (Q-ccm:673-678; inferred).

### 7.3 What each client sees on our machine now

| Point | U-Boot | Stock Linux | Mainline |
|---|---|---|---|
| Bandgap wait | passes: QEMU's MISC0 has bit 7 set | | |
| Silicon revision | "TO1.0", board word 0x63710 (probe: `uboot/console.log`); the unit is 1.5 | 1.0 | 1.0: the cpuidle driver is not registered (6.3) |
| Calibration fuse | 0: "Temperature: can't get valid data!" (probe: `uboot/console.log`), no TEMPMON access | 0: would print "invalid calibration data, disable cooling!!!"; not reached, the kernel stops earlier (section 8) | 0: tempmon does not bind; the `bound` case lists `fsl,imx6q-tempmon` under NO_MODEL (X: `tools/emu/cases/bound.py`) |
| Other fuses | none read | 0x430 and 0x440 read 0: every block "available" (by source); speed code 0: "arm_max_freq=800MHz" (probe: `stock-probe-log` `kernel.log`), where the unit prints "arm_max_freq=1GHz" (unit: `stock-dmesg.txt:26`); MAC words 0, as on the unit; sysfs files would read 0x0 | the OCOTP driver binds and returns zeros: speed grade 0, so the 996 MHz point is removed and the top rate is 792 MHz (M-cf:256-266, by source); the unit runs 996 MHz. Temperature grade 0 = commercial. MAC bytes zero |
| PU power down | 0x260 and CNTR writes dropped; CNTR reads 0, the poll ends at its first read; REG_CORE becomes 0x0050_0010 | not called at start | registers read 0: iso + iso2sw = 0, no delay |
| PU power up | | writes dropped; CNTR reads 0, the poll ends at once; MISC2 bit 13 stored | the poll ends at its first read; no time-out message (by source) |
| REG_CORE | written and stored | all three targets 0x1F stored | read at regulator probe: after the stock U-Boot REG1 is 0 and becomes selector 22; when QEMU starts the kernel directly all three read 0x10 |
| IMR | | writes dropped, reads 0 | writes dropped: each unmask writes 0 and each mask writes a single bit, because the register reads 0. Nothing depends on it today |
| TEMPSENSE0 | not touched (fuse invalid) | not reached | not touched (no bind) |
| SRC | SBMR1 reads 0: "Boot Device: NOR" (probe: `uboot/console.log`); SRSR 1: "POR" | clears SCR bit 0 (S-cpu:195-199) | |

A fuse model alone changes this: once ANA1 is valid, U-Boot starts a measurement and waits
on FINISHED without limit (4.4), and QEMU's TEMPSENSE0 never sets it. The fuse model and
the TEMPMON behaviour have to arrive together, or the stock boot loader stops at
"CPU: Freescale i.MX6 family" (inferred from U-gen:960-963 and 7.2).

## 8. The stock kernel's Galcore start

### 8.1 Evidence from the probes

| Fact | Where |
|---|---|
| With `initcall_debug`: "calling gpu_init+0x0/0xc @ 1", then "Galcore version 4.6.9.9754", then no return line; only USB suspend messages follow | probe: `probe-verified/kernel/kernel.log` |
| The log line is printed at G-drv:809, before the device is constructed at G-drv:857 | G-drv |
| CPU 0 at the end of the 30 s limit: PC 0x803bce2c = `cpu_v7_do_idle+0x8`, LR 0x803be288 = `ca9_do_idle+0x10`, interrupts masked, supervisor mode: the idle loop | probe: `probe-verified/kernel/monitor.log`, `result.json`; unit: `boot-rehearsal/stock/kallsyms.txt` |
| The monitor printed CPU 0 only; the other three were not sampled | the same `monitor.log` |
| Earlier probes, before the PMIC interrupt was corrected, stopped elsewhere (`__delay`, `_clk_ipg_perclk_get_rate`) | probe: `stock-probe-01`, `stock-probe-02` `result.json` |
| On the unit the line after "Galcore version" is "Thermal calibration data is ...": `gpu_init` returns there | unit: `stock-dmesg.txt:205-207` |
| The shipped kernel has all three cores built in: `gckHARDWARE_Construct` and `gckVGHARDWARE_Construct` are both in its symbol table | unit: `boot-rehearsal/stock/kallsyms.txt` |

### 8.2 The call path, with every clock enable, power request and wait

| # | Step | Registers and waits | Where |
|---|---|---|---|
| 1 | `gpu_init` registers the platform driver; the device exists already | none | G-drv:1413-1463; S-board:3154 |
| 2 | Device registration: three fuse tests decide which cores get resources. A set fuse gives that core base 0 and interrupt -1 | reads OCOTP 0x440 bits 2 (3D) and 3 (2D), 0x430 bit 30 (VG) | S-gpudev:36-44, 96-115; S-fuse:56-64, 119-130 |
| 3 | `gpu_probe`: resources by name; 16 MiB of reserved memory | none | G-drv:1085-1151; S-board:2353-2355 |
| 4 | `drv_init`: prints the version | none | G-drv:809 |
| 5 | `gckGALDEVICE_Construct`: `pm_runtime_enable`; `regulator_get(pdev, "cpu_vddgpu")`: an error here ends the probe with a failure, it does not wait | none | G-dev:368-385 |
| 6 | `clk_get` for `gpu3d_clk`, `gpu3d_shader_clk`, `gpu2d_clk`, `gpu2d_axi_clk`, `openvg_axi_clk`; a missing clock turns that core off | none | G-dev:388-444 |
| 7 | `ioremap` of each core's registers | none | G-dev:468-507 |
| 8 | 3D core first: `gckKERNEL_Construct` then `gckHARDWARE_Construct` | | G-dev:520-525; G-k:249 |
| 9 | `gckOS_SetGPUPower(core, on, on)`: `regulator_enable`, which is `pu_enable` for the first core | the power-up list of 5.3, with the unbounded poll `while (GPC_CNTR & 2)` (S-reg:236) | G-hw:795; G-os:7038 |
| 10 | `pm_runtime_get_sync` | none seen: the runtime callbacks only call the suspend and resume handlers | G-os:7048; G-drv:1338-1366 |
| 11 | `clk_enable(gpu3d_clk)`, `clk_enable(gpu3d_shader_clk)` under a mutex | CCM gate bits; the clock code's waits are bounded and end in `panic` | G-os:7056-7061 |
| 12 | First access to the GPU itself: write 0x0000_0900 to its register 0x000 | | G-hw:796-799 |
| 13 | `_IdentifyHardware`: reads 0x018, 0x020, 0x024 and the feature words. Every register read first checks `(reg 0x000 & 3) != 3` and that the core's clock flag is on, with `BUG_ON` | no wait | G-hw:54-120, 814; G-os:2441-2446 |
| 14 | `_ResetGPU`, a loop with no limit: write 0 to 0x104; three writes to 0x10C; two writes to 0x000; sleep 1 ms; write 0x000 with bit 19 (isolate) set; write with bit 12 (soft reset) set; sleep 1 ms; clear bit 12; clear bit 19; read 0x004, and if bit 0 (front end idle) is 0 start over; read 0x000, and if bit 16 or bit 17 is 0 start over | exit needs 0x004 bit 0 = 1, and 0x000 bits 16 and 17 = 1. Each pass sleeps twice in `schedule_hrtimeout` | G-hw:857, 5859-5974; G-os:3773-3794 |
| 15 | `gckHARDWARE_InitializeHardware`: reads 0x024 again, which must equal the revision read in step 13 | no wait | G-k:256; G-hw:1078-1102 |
| 16 | 2D core: the same steps 9 to 15 with `gpu2d_clk` and `gpu2d_axi_clk`; the model must identify as a 2D core or construction fails | the same loop | G-dev:565-586; G-os:7062-7065 |
| 17 | VG core: `gckVGKERNEL_Construct`, `gckVGHARDWARE_Construct`: power on, then its own `_ResetGPU` with the same exit condition and no limit, then identification | exit needs 0x004 bit 0 and 0x000 bits 16, 17 | G-dev:625-628; G-k:242; G-vg:51-140, 254-290 |
| 18 | `gckGALDEVICE_Start`: threads, each core's interrupt, then each core to power-off; the regulator is disabled with the last core, which is `pu_disable` | the power-down list of 5.3, with `while (GPC_CNTR & 1)` (S-reg:283) | G-drv:878; G-dev:1622-1670; G-os:7171 |
| not on this path | `gckOS_ResetGPU`: sets SRC_SCR bit 1 (3D) or bit 4 (2D, VG) and polls `while (SRC_SCR & bit)` with no limit. Called only from `gckHARDWARE_Reset`, the recovery of a stuck GPU | | G-os:7201-7240; G-hw:6043; G-k:3064 |

### 8.3 Where it stops on our machine: candidates, ranked

| Rank | Candidate | For | Against |
|---|---|---|---|
| 1 | Step 14 for the 3D core: `_ResetGPU` polling the GC2000's idle and clock-control registers at 0x0013_0004 and 0x0013_0000 | Nothing is mapped at 0x0013_0000 on our machine, so both read 0 and the exit condition is never met. The loop has no limit. It sleeps 2 ms per pass, which matches a CPU found in the idle loop. It is the first core constructed, right after the last line printed. The steps before it pass by source: the regulator exists (the unit takes the same path), and the GPC poll ends because GPC_CNTR reads 0 | Not observed directly: no breakpoint or register trace was taken. Only CPU 0 was sampled, so a busy loop on another CPU is not excluded by the sample alone |
| 2 | Step 17: the VG core's `_ResetGPU` at 0x0220_4000 | The same reasoning: nothing is mapped there and the loop has no limit. It is where the kernel would stop next once the 3D core answers | Reached only after steps 14 and 16 pass, so it cannot be the stop seen now |
| 3 | Step 9: `while (GPC_CNTR & 2)` in `pu_enable` | Unbounded, on the path, and the GPC is not modelled | The unmodelled GPC reads 0, so the loop ends at its first read. It is a busy loop: the CPU running it would not be idle. It becomes a real stop the day a GPC model stores bit 1 and does not clear it |
| 4 | `gckOS_ResetGPU`: `while (SRC_SCR & bit)` | QEMU's SRC keeps bits 1 and 4 set for ever (7.1), so this loop would never end | Not called during start (8.2, last row) |
| 5 | A clock wait: PLL lock, or a CCM busy bit | The path enables five GPU clocks | Those waits are bounded at 1.2 ms and end in `panic` with a message; none is in the log. QEMU's lock bits are set |
| 6 | The 2D stand-in failing step 14 or 16 | The stand-in was written for the etnaviv driver | It returns bit 0 of 0x004 set when not running and bits 16 and 17 of 0x000 always (X-gc:452-455), and identifies as model 0x320, which Galcore takes as 2D (G-hw:824-827). What Galcore does to it after the reset loop was not read |

What the stock kernel needs to get past `gpu_init` (inferred): at 0x0013_0000 and at
0x0220_4000, a register 0x004 that reads bit 0 set and a register 0x000 that reads bits
16 and 17 set, plus whatever identification each driver half accepts; or the disable fuses
for the cores that are to stay out (0x440 bit 2 for 3D, 0x430 bit 30 for VG), which makes
the stock kernel skip them. The second is not the unit's state: its fuses leave all three
available (section 3).

### 8.4 A reading of the unit that this corrects

The unit's interrupt list has one Galcore line: number 43, named "galcore interrupt
service for 2D" (unit: `stock-survey-2.txt`). In the stock numbering 42 is the 2D core and
43 is the vector graphics core (`mach/mx6.h:362-364`), and the driver gives the VG core's
handler the same name string as the 2D core's (G-dev:1260-1263, 1318-1321). So the line is
the VG core (GC355), not the GC320. It shows that the VG core was constructed on the unit.
It does not show which core the stock program draws with: the 3D and 2D handlers are
requested and released as those cores power up and down (G-dev:536-540, 602-606;
G-hw:4524-4526, 4659-4662), which the VG half of the driver does not do, and both were
absent when the list was taken.

## 9. What each model needs

"Refused and counted" follows the machine's rule (`tools/qemu/xdj-xz/xdj-xz.h`): a model
refuses what it does not implement and counts the refusal.

### 9.1 OCOTP

| Behaviour | Needed by | Simplest faithful model | The check should assert |
|---|---|---|---|
| 128 shadow words at 0x400 + 0x10 * n | U (0x4E0), S (0x430, 0x440, 0x4E0, 0x620, 0x630, sysfs, the `mxs_viim` mapping), M (all through nvmem) | an array of 128 words loaded at reset from the machine's fuse values; reads return the word | mainline's nvmem device returns the configured words; the stock sysfs files, when the stock kernel runs, print them |
| The fuse values | all | a table per word with a default: LOCK 0x2022_0003, CFG2 0x2002_001F, CFG3 0x0062_0302, CFG5 0, MAC0, MAC1, GP1, GP2, SRK0-7 0, ANA1 a made-up word of the right format, MEM0 a stated grade, the unique ID a made-up pair; every word not read on the unit 0 and listed as not known | the `bound` case no longer lists `fsl,imx6q-tempmon`; mainline's cpufreq offers 996 MHz; the stock kernel prints "arm_max_freq=1GHz"; nothing unit-unique is in the repository |
| CTRL 0x000 with SET, CLR, TOG | U and S (`imxotp`, sysfs), M | stored bits: ADDR [6:0], WR_UNLOCK [31:16], ERROR [9]; BUSY [8] and RELOAD_SHADOWS [10] read 0 always. ERROR clears only through CTRL_CLR | BUSY never observed set; a guest write of ERROR to the plain register is refused and counted |
| TIMING 0x010 | U, S, M writes | stored; reset 0x0146_1299; no effect | reads back the three clients' values: 0x002B_02BD, 0x0146_1297 |
| Fuse read: READ_CTRL bit 0 | U `imxotp read` | copies the word at ADDR to READ_FUSE_DATA and clears the bit; ADDR above 0x7F cannot occur with 7 bits | `imxotp read 0x04` under the stock U-Boot prints the configured word |
| Fuse write: DATA with the key in CTRL | U `imxotp blow --force`, S sysfs store, M nvmem write | with key 0x3E77: OR the data into the fuse word unless the word's lock field forbids it, clear WR_UNLOCK; without the key: nothing, counted. A locked word: ERROR set, counted. Fuses are a second array; shadows change only on reload | a write to a word under TESTER lock sets ERROR and mainline reports "failed write to locked region"; a write without the key changes nothing |
| Reload: RELOAD_SHADOWS | U, S, M after a write | copies fuses to shadows, reads 0 afterwards | after a blow and reload the shadow shows the new bits |
| Shadow writes | none of the three clients | refuse and count; the manual allows them unless locked | count stays 0 across all three clients |
| Read-locked words (SJC_RESP) | none while the lock is clear, as on the unit | when LOCK bit 6 is set: reads of 0x600, 0x610 return 0xBADABADA and set ERROR | only if a case sets the lock |
| SW_STICKY 0x050, SCS 0x060 | none of the three | stored, with the sticky and lock rules, or refused and counted | count stays 0 |
| VERSION 0x090 | none | reads 0x0200_0000; writes refused and counted | |
| Any other offset | none | refused and counted, reads 0 | count stays 0 |

### 9.2 TEMPMON

| Behaviour | Needed by | Simplest faithful model | The check should assert |
|---|---|---|---|
| TEMPSENSE0, TEMPSENSE1 with working SET, CLR, TOG, reset 0x1 each | U, S, M | the two registers and their aliases, replacing QEMU's stored words at 0x180-0x19C | mainline's thermal zone exists and reads a temperature |
| A measurement | U, S, M | 4.5: FINISHED and TEMP_CNT from a set temperature and the calibration word by the manual's formula; FINISHED re-sets after a guest clear while measuring with a period | the stock U-Boot prints "Temperature: N C, calibration data 0x..." and goes on; mainline reads within a degree of its own formula's value for the count |
| Temperature as a machine property | the check | a QOM property in tenths of a degree; default a plain room value | setting it changes what the guest reads |
| Alarm | S (reset on alarm), M | raise SPI 49 and MISC1 bit 29 when TEMP_CNT is at or below a non-zero ALARM_VALUE; MISC1 bit 29 write-1-to-clear | off by default; a case that sets a hot temperature sees mainline's passive trip |
| POWER_DOWN | S, M | while set, no FINISHED | |

### 9.3 GPC and PGC

| Behaviour | Needed by | Simplest faithful model | The check should assert |
|---|---|---|---|
| GPC_CNTR 0x000 | U, S, M | reset 0x0010_0000; bit 20 reads 1; bit 21 stored; bits 1 and 0 read 0 after the write that sets them (the request completes at once), and each such write is counted as a power-up or power-down request; other bits refused and counted | U-Boot and both kernels pass their polls; mainline prints no "timed out" line; the counts match the client's sequence |
| The PU domain's state | S, M | one flag: on after a power-up request, off after a power-down request with PGC_GPU_CTRL bit 0 set; PGC_GPU_SR bit 0 set on power down, write-1-to-clear | after mainline starts with etnaviv idle the domain has been switched off and on at least once |
| PGC_GPU 0x260-0x26C | U, S, M | stored: CTRL [0]; PUPSCR reset 0x0F01, PDNSCR reset 0x0101, fields [13:8] and [5:0]; SR as above | mainline's power-off delay is computed from 0x0101 |
| PGC_CPU 0x2A0-0x2AC | S and M on suspend only | stored, the same resets | not written during a normal run |
| IMR1-IMR4 0x008-0x014 | S, M | stored, reset 0; no effect on interrupt delivery | reads back what mainline wrote |
| ISR1-ISR4 0x018-0x024 | S after resume | read 0, or the pending state of the GIC lines if wake-up is ever modelled; writes refused and counted | |
| GPC_PGR 0x004, DVFSC 0x180-0x1C0 | S only if DVFS is started | refused and counted until a client is shown to use them | count stays 0 in every run so far |
| Power domain and the GPU models | the stock kernel (8.3) | the GPU core models decide what a powered-off core answers; the manual says the logic keeps no state | open, section 10 |
| Anatop registers the domain uses | U, S, M | QEMU's stored words are enough for REG_CORE and MISC2 as these clients use them; REG_3P0's SET alias and MISC1's write-1-to-clear are not (7.2) | REG_CORE reads back each client's value |

## 10. Open questions

| Question | What would settle it |
|---|---|
| Is the stall at the 3D core's reset loop (8.3, rank 1)? | A read-only debugger sample of all four CPUs with a back trace, or a trace of guest accesses to 0x0013_0000-0x0013_3FFF during the probe |
| What the stock Galcore needs of each core after the reset loop (identity, feature words, the command processor, the MMU, the idle wait at power-off) | Reading `gc_hal_kernel_hardware.c` beyond the lines cited, then running the stock kernel against the models |
| The unit's fuse words that were not read: CFG4 (boot configuration), CFG6, MEM0 (temperature grade), MEM1-4, ANA0, ANA2, words 0x10-0x17, SRK1-7, RESP, 0x24, 0x25, MISC_CONF, FIELD_RETURN, SRK_REVOKE, 0x30-0x7F | One more read of `/sys/fsl_otp/*` on the unit; SRK0 is in the write-up and not in the saved file |
| The meaning of the bits set on the unit that neither the manual nor the code names: LOCK 17, 21, 29; CFG2 29 and 4:0; CFG3 22, 21, 1 | A later revision of the manual or the security reference manual; another unit to see which vary |
| The unit's DIGPROG, GPC, PGC, PMU and TEMPMON register values | A read of 0x020C_8140-0x020C_8190, 0x020C_8260 and 0x020D_C000-0x020D_C2AC on the unit; none was saved |
| The unit's SRC_SBMR1 and SBMR2 (the boot configuration actually in force) | The same kind of read at 0x020D_8004 and 0x020D_801C |
| How long the real power-up request takes, and whether GPC_CNTR bit 1 can read 1 at the first poll | The manual gives PUPSCR in IPG clocks (16 periods at reset) and nothing on the bit's timing. Mainline allows 50 us; a measurement on the unit would say |
| Whether a real power-down request with PGC_GPU_CTRL bit 0 clear completes, and what the PGC does then | Not stated; all three clients set the bit first |
| OCOTP_CTRL after reset: BUSY for how long, given the map's reset of 0 | Not stated beyond "similar to that of a reload"; no client depends on it |
| Which temperature formula is right for this part, and which the count on a deck follows | The manual's two-point formula, the stock universal equation and mainline's differ by 4 to 7 C; counts read on the unit at two known temperatures would say |
| Whether TEMPSENSE0 FINISHED really re-sets by itself after a software clear in periodic mode, as the U-Boot loop assumes | The manual says only that the sensor clears it at the start of a measurement; the unit's boot console would show whether the stock U-Boot prints a temperature |
| The alarm comparison's direction | The manual's figure says "Counter > Alarm ?"; both drivers compute a lower count for a higher temperature |
| Whether the stock system starts DVFS (the `dvfs` interrupt 121 is registered on the unit with a count of 0) | The stock init scripts, or a read of the driver's sysfs `enable` on the unit |
| The stock VPU driver's use of the PU regulator and of SRC_SCR bit 2 | Reading `drivers/mxc/vpu`; the board registers the VPU (S-board:3156) |
| Whether the stock program reads fuses through `/dev/mxs_viim` (a mapping of the first page of the block, which holds every shadow word) | The unit: the device node and the program's open files. With a mapping, any register of the first 4 KiB can be read or written from user space, with no driver in between |
| The stock suspend path (`mx6_suspend.S`, S-pm) register by register | Not tabulated: it reads and writes anatop 0x130 and 0x150 and the GPC; needed only if suspend is ever emulated |
| How a machine-side model takes over TEMPSENSE0/1 and DIGPROG, which sit inside QEMU's CCM device | A design choice for the model's author: an overlapping region above QEMU's, or leaving DIGPROG as QEMU has it. Changing DIGPROG to the unit's 1.5 turns on mainline's cpuidle driver, which no run has exercised |
