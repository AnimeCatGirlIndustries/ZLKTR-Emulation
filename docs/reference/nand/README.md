# NAND reference: what the sources say

Four digests, one per source, each with section, page or file-and-line references back to
it. They are extracts, not specs: each was written by one reader in one pass and
spot-checked on the points [needs.md](needs.md) lists, which also says what each client
needs of the models. Check a line against its source before building on it. The sources
themselves are not in the repository: the reference manual is under
`../xz-vault/references/nxp-imx6/`, the chip's datasheet under `../xz-vault/datasheets/`,
and the vendor's U-Boot and Linux trees in the XDJ-XZ GPL release under
`../xz-vault/vendor/pioneer-dj/xdj-xz/gpl-sources/`. What the unit's own chip holds is in
[unit.md](unit.md).

| File | From | Holds |
|---|---|---|
| [soc-registers.md](soc-registers.md) | i.MX 6Dual/6Quad Reference Manual rev. 2, chapters 14 (APBH-Bridge-DMA), 17 (BCH), 29 (GPMI) | every register and field with reset values, the DMA command structure, the reset sequences, the BCH flows, and where the manual contradicts itself or is silent |
| [chip.md](chip.md) | Macronix MX30LF2G18AC datasheet rev. 1.4 and ONFI 1.0 | organisation, every command, the ID bytes, the parameter page field by field, status bits, timings, the bad-block mark |
| [linux-clients.md](linux-clients.md) | stock Linux 3.0.101 and mainline 7.3.4 driver sources | init order, the DMA chain built for every NAND operation, BCH use, and a table of the differences one model must cover |
| [uboot-client.md](uboot-client.md) | stock U-Boot 2009.08 driver sources | the same for the bootloader, with a checklist of what a model must provide for it |
