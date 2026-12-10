# The unit's NAND, as read

What the deck's chip holds and how its stock software uses it, from reads of the unit and
runs of its stock U-Boot on the machine's NAND models. The dumps themselves are a deck's
contents and stay outside the repository, in `../xz-vault/unit/xz-1/flash/`. The models these
facts were checked against are in the [emulator spec](../../spec/README.md); what the
sources say of the controller is in [this directory's README](README.md).

## What the boot partition holds

A read of `mtd0` (3 MiB, through the stock kernel's ECC;
`../xz-vault/unit/xz-1/flash/stock-boot-kernel-env-capture/mtd0.bin`) holds the structures the boot ROM
reads, and they state the layout the unit uses:

| Where | What |
|---|---|
| Blocks 0 to 3, first page of each, four identical copies | the firmware control block: fingerprint `FCB `, version 1. Through the kernel's read its fields start at data byte 2 (the block sits 12 bytes into the raw page and the driver takes 10 as metadata). Its checksum, the inverted byte sum, matches over the bytes the read returns intact |
| Its geometry fields | page data 2048, total page 2112, 64 pages a block |
| Its ECC fields | block 0: 512 bytes, ECC type 4; then 3 more blocks of 512, ECC type 4; metadata 10 bytes. The type is half the strength: BCH 8 |
| Its bad-block fields | marker byte 1999, start bit 0, physical offset 2048 |
| Its timing bytes | data setup 80, data hold 60, address setup 25, sample time 6 |
| Its firmware fields | first copy of U-Boot at page 512 (1 MiB), second at page 1024 (2 MiB), 113 pages each; bad-block table search area at page 256 |
| Blocks 4 to 7, first page of each | the ROM's bad-block table: fingerprint `DBBT`, version 1, no entries |
| Blocks 8 to 9 and 16 to 17 | two byte-identical U-Boot images, 114 pages each: one more than the control block's count, because the image's boot data adds the 0x400 header offset to a file that already holds it ([boot-rom.md](../boot-rom.md#61-what-is-on-flash)) |

Driver identity, from the captured kernel's symbol table and U-Boot's strings: stock
Linux 3.0 has `gpmi_nand_probe`, `bch_set_geometry`, `gpmi_scan_bbt`, `gpmi_bbt_descr`
and the `mxs_dma_*` engine with an interrupt handler and a tasklet; stock U-Boot has the
`gpmi_nfc_*` driver over `mxs-dma-apbh`, a "bch timeout" message (it polls), and a
flash-based bad-block table (`Bbt0`/`1tbB` patterns).

## Against the unit's raw pages

Read off the unit with its own `nanddump` 1.5.0, error correction off, the out-of-band
bytes included, each region read twice with the same hash: `boot` (3 MiB), `bb1` (1 MiB),
`env` (1 MiB), the first 7 MiB of `kernel_a`, and `settings` (10 MiB). The unit was
running; nothing was written to its NAND. The dumps are in
`../xz-vault/unit/xz-1/flash/20261114-nand-raw-01/` (`mtd0.raw` to `mtd3.raw`,
`mtd6-whole.raw`); the captures through the stock driver they are compared with are in
`stock-boot-kernel-env-capture/` beside it.

| Question | Answer from the unit's pages |
|---|---|
| Does the model's code decode a real page | `env`, the kernel bank and `boot` decode byte for byte to `mtd2.bin`, `kernel-a-read.bin` and `mtd0.bin`, the captures taken through the stock driver. So the layout, the mark swap, the field polynomial and the bit order are the unit's |
| Does it encode as the unit's chip was written | the decoded data, encoded again, is the unit's cells bit for bit over all 2112 bytes of every programmed page of `env` (64 pages) and `settings`, and of the kernel bank but for six cells |
| Those six cells | real wrong bits on this unit's chip: six in 2129 programmed kernel pages, one in `boot`, never more than one in a block. The code corrects eight |
| The last two bytes of a page | the stock software's layout register says the page is 2112 bytes, and its pages end in two zero bytes after the last parity. `bch.c` makes an encoded page as long as the layout's page size, zeros after the parity. Mainline's layout says 2110 and leaves them alone |
| The boot ROM's control blocks | the first page of blocks 0 to 3 of `boot` does not decode with this layout (twelve blocks uncorrectable, in those four pages): they are in the ROM's own format, as expected. The stock driver hands them over as read, and so does the model: the decoded bytes still equal the capture |
| `bb1` | erased: every byte `0xff` |
| The out-of-band bytes of a good block | the mark, physical byte 2048, is `0xff`; the byte swapped out of its way is in physical byte 0 |

One page of `settings` does not decode: the sixth page of its block 49, two of its four
blocks, with the page after it programmed and good. Its data is mostly zeros. The volume
was mounted read-write on the running unit when it was read, and this is where its
journal was being written; what put the page in that state is not known. With it, our
kernel's UBIFS refuses the volume during recovery (`corruption at LEB 16:6144`). With that
page and the one after it blanked, our kernel attaches the stock UBI, UBIFS recovers and
mounts the stock volume read-write (media format `w4`, 65 blocks). So mainline reads the
stock software's UBI and UBIFS.

A second dump of `settings` (`20261114-nand-raw-02/mtd6-whole.raw`), taken after the unit
had been switched off with its own power switch (not unplugged) and on again (again read
twice with the same hash, again with the volume mounted by the running stock system), has
no page the model cannot decode: 457 programmed pages, one bit corrected. The page
that failed holds other bytes. Unmodified, it attaches under our kernel, UBIFS recovers
and mounts it read-write. So the first dump's page was the journal caught as it was being
written, or one rewritten since. Both dumps are of a mounted volume; none has been read
here with nothing mounting it.

## The stock U-Boot's environment and kernel reads on the models

The captured stock U-Boot, unmodified, on an image built from the capture's environment
and kernel bank A (the retired project's `../xzii/images/nand/nandpack.py`: the capture's
error-corrected data, laid out and encoded by the model), and again on the unit's own raw
pages: the same sixteen outcomes on both. The rehearsal that ran them was the retired
project's and is gone; the outcomes stand as recorded.
U-Boot reads the environment and the kernel through the models with its sequential cache
read, the image's checksum verifies, and the stock kernel starts. Sixteen cases, each with
its outcome asserted; "default" is U-Boot's compiled-in environment, written to the chip
by U-Boot itself, unasked, in the boot that found no environment it accepts.

| Case | What the stock U-Boot did | Environment afterwards |
|---|---|---|
| The capture as it is | read both, started the kernel, wrote nothing | the unit's |
| The staged trial, no server | restored the boot command, saved it (eight erases, 64 programs), ping failed, fell back to NAND, started the kernel | the unit's values, the trial's helpers added |
| Power cut as the save's first erase starts, nothing erased | next boot ran the trial again and completed it | as above |
| Power cut part way through the first erase; in the fourth erase; in the first, a middle or the last page program | next boot: default environment, written; kernel bank A started | default |
| The chip never returns from the save's first erase | U-Boot waits for ever (its wait after an erase has no time-out). After a power cycle: default, written; kernel started | default |
| The chip fails the save's first erase | U-Boot prints `MTD Erase failure: -5`, goes on, programs the new environment over the unerased block and reports the save done; **the trial goes on to the network** with a saved environment that does not read. Next power-on: default, written | default |
| The chip fails one page program of the save | `Writing to Nand... FAILED!`; the trial stops, the fallback starts the kernel from NAND. Next power-on: default, written | default |
| Six wrong bits in one block of the environment's first page | corrected, accepted | the unit's |
| Seven wrong bits there (the code corrects eight) | the page counts as failed: default, written; kernel started | default |
| An erased environment partition | default, written; kernel started | default |
| Nine wrong bits in one block of a kernel page | `NAND read from offset 500000 failed -74`, `Bad Data CRC`, then the U-Boot prompt: bank B is not tried | the unit's |
| The chip never returns from a read in the kernel bank | `Seq cache read failed:-110`, `Bad Data CRC`, the U-Boot prompt | the unit's |

What this says about the trial, all of it **seen on the emulator only**:

- Every case that ends in the default environment still starts the stock kernel from bank
  A. The default differs from the unit's environment in eight variables: `ethaddr` and
  `serial_num`, which are the unit's own and exist nowhere else on the chip that we know
  of, the four `rev_` values and `release`, and `ubifs_formatted`. What the stock software
  does when `ubifs_formatted` is missing has not been looked at.
- The save has no redundancy: any interruption after the first erase has begun loses the
  unit's environment. The capture holds it; putting it back is a write to the unit.
- A failed erase does not stop the trial: U-Boot's `saveenv` returns success after it. The
  trial's rule "nothing is fetched unless the restored boot command was saved" does not
  hold in that one case.
- The stock U-Boot rewrites the environment by itself at seven corrected bits in any one
  block of an environment page. That is the stock software's behaviour on any deck,
  whatever we do.

So the unit's chip answering the ONFI probe is what both stock clients are built to
expect, and the unit's chip does: its stock kernel logs `ONFI param page 0 valid`.
