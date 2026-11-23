# The USB-A hub, TUSB4020BI

The deck's host port has a TI TUSB4020BI two-port USB 2.0 hub (IC1805) with the two USB-A
jacks behind it (xzii's `docs/boards/xdj-xz/hardware.md`). What the hub model is built from.

## From the data sheet

TI, *TUSB4020BI Two-Port USB 2.0 Hub*, SLLSEI0E (July 2015, revised July 2024), read in TI's
HTML viewer at `https://www.ti.com/document-viewer/lit/html/SLLSEI0E/...` on 2026-11-22.

| What | The data sheet | Where |
|---|---|---|
| Mode | the external interface is enabled when SCL/SMBCLK and SDA/SMBDAT are pulled up at the deassertion of reset; SMBus target or I2C controller is chosen by the SMBUSz terminal at reset | 6.4.1 |
| SMBus address | `1000 1xyz`: x the GANGED/SMBA2/HS_UP terminal at reset, y the FULLPWRMGMTz/SMBA1 terminal at reset, z read/write. Both low gives 0x44, the address the deck's tree names | 6.5.3 |
| SMBus protocols | read block and write block, as a target only; an unsupported protocol gets no response | 6.5.3 |
| Waiting for the host | "waits indefinitely for configuration by the SMBus host"; "does not connect on the upstream port until the SMBus host indicates configuration is complete by clearing the CFG_ACTIVE bit" | 6.5.3 |
| 0x01, 0x02 Vendor ID | 51h, 04h: TI's 0451h; R/W | 6.6.1.2, 6.6.1.3 (Tables 6-5, 6-6) |
| 0x03, 0x04 Product ID | 25h, 80h by the contents' headings (0x8025); the pages themselves were not read | 6.6.1.4, 6.6.1.5 |
| 0x05 Device Configuration | reset 1Xh: bit 7 customStrings, 6 customSernum, 3 ganged and 2 fullPwrMgmtz loaded from their terminals at reset (fullPwrMgmtz 0: port power switching and over-current reporting enabled), 4 reads 1, 0 reads 0, 1 and 5 reserved | 6.6.1.6 (Table 6-9) |
| 0x0A Device Configuration 2 | bit 6 customBCfeatures, 5 pwrctlPol (the inverse of PWRCTL_POL at reset), 4 HiCurAcpModeEn, 2 dsportEcrEn, 1 autoModeEnz | 6.6.1.11 (Table 6-14) |
| 0xF8 Device Status and Command | bits 7:2 read 0. Bit 1 smbusRst: "loads the registers back to the GRSTz values"; set by writing 1, cleared by hardware when the reset completes; writing 0 does nothing. Bit 0 cfgActive: "set by hardware when the device enters the I2C or SMBus mode", "cleared by a writing 1"; "does not connect on the upstream port while this bit is 1" | 6.6.1.23 (Table 6-26) |
| Not read | the register map's own table (6.6.1), the ROM signature, battery charging, removable and port-used configuration, PHY, strings, 0xF0, 0xF2; power-up and reset (6.3.4); the hub descriptor's fields; bcdDevice; single or multi TT | |

Revision note: SLLSEI0D (January 2022) and SLLSEI0E word smbusRst differently (0E's
search abstract has it set by hardware on entering SMBus mode and cleared by writing 1; 0E's
register page read here has it set by writing 1). The model follows the register page.

## From the unit and its software

| What | Source |
|---|---|
| The host side shows one hub, `0451:8027`, and the stick behind it (2026-11-14, under the stock software) | xzii's `docs/boards/xdj-xz/stock-software.md`, `hardware.md` |
| The stock software writes six registers at start besides releasing it; what they are for is not looked at, and they are not needed for the hub to appear | xz-linux `xz/docs/kernel/spec/README.md` |
| Our kernel writes only 0xF8 = 1 (cfgActive cleared), at probe and on resume (`drivers/usb/misc/tusb4020-smbus.c`); the hub is at 0x44 on I2C1 (`ti,tusb4020b`) | xz-linux |

Open: the unit's product ID was read under stock, which may write the Product ID registers
(the data sheet's default is 0x8025, the unit showed 0x8027); which a deck shows under our
kernel, which keeps the defaults, is asked of xz-linux.
