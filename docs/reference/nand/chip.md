# MX30LF2G18AC behavioural reference (for a QEMU chip model)

Sources: **DS** = Macronix MX30LF2G18AC/MX30LF4G18AC datasheet, P/N PM2129 rev 1.4 (page numbers are the datasheet's printed page numbers). **ONFI** = ONFI 1.0 specification (section numbers). Timing diagrams were not read; values come from tables and prose. "Derived" marks arithmetic done here from document values. "Not stated" means the documents do not say; nothing is filled from other chips.

Byte-numbering note: the datasheet numbers Read ID bytes from 0 (Byte0..Byte4). The "3rd, 4th, 5th" ID bytes are DS Byte2, Byte3, Byte4.

## 1. Organisation (2 Gbit part)

| Item | Value | Source |
|---|---|---|
| Cell type, bus | SLC, x8 | DS 1 Features p6 |
| Page | 2048 data + 64 spare = 2112 bytes | DS 1 p6; DS 5 p14 |
| Page buffer | 2112 bytes on-chip buffer (also called cache buffer) | DS 2 p7; DS 6-6 p29 |
| Pages per block | 64 | DS 2 p7; Table 7 bytes 92-95 |
| Block | (128K + 4K) bytes = 64 x 2112 | DS 1 p6 |
| Planes | 2, 1024 blocks per plane | DS 1 p6; DS 4 block diagram |
| Blocks | 2048 (block numbers 0..2047) | Table 7 bytes 96-99; Table 18; Figure 47 note 2 |
| LUNs / CE# / R/B# | 1 / 1 / 1 | Table 7 byte 100; DS 2-1 p8 ("Mode A") |
| Device size | 131072 pages; 268,435,456 data bytes; 276,824,064 bytes with spare | Derived |
| OTP area | 30 pages x 2112 bytes, separate from the array | DS 6-15-3 p50 |

### Address cycles (DS Table 1, p14)

Five address cycles for read/program; "L" must be low.

| Cycle | IO7 | IO6 | IO5 | IO4 | IO3 | IO2 | IO1 | IO0 |
|---|---|---|---|---|---|---|---|---|
| 1st (column) | A7 | A6 | A5 | A4 | A3 | A2 | A1 | A0 |
| 2nd (column) | L | L | L | L | A11 | A10 | A9 | A8 |
| 3rd (row) | A19 | A18 | A17 | A16 | A15 | A14 | A13 | A12 |
| 4th (row) | A27 | A26 | A25 | A24 | A23 | A22 | A21 | A20 |
| 5th (row) | L | L | L | L | L | L | A29 (4Gb only; L for 2Gb) | A28 |

| Field | Bits | Source |
|---|---|---|
| Column (byte offset in the 2112-byte page) | A[11:0] | Table 1 |
| Page within block | A[17:12] (6 bits) | DS 6-17 note p57 ("page address = A[17:12]") |
| Block address | A[28:18] for 2Gb (11 bits); DS writes it as A[29:18] | DS 6-17 note p57 |
| Plane select | A18 ("A18 is the plane selection") = least significant block-address bit | Table 1 note 1 |

Derived: row address (cycles 3-5, LSB first) = block*64 + page; plane = block number bit 0 (even blocks plane 0, odd blocks plane 1). Consistent with the DS 6-17 example (block 5h is plane 1, block 18h is plane 0) and with ONFI 3.1.1 ("interleaved address comprises the lowest order bits of the block address").

Other address forms:

| Command | Address cycles | Source |
|---|---|---|
| Block erase 60h | 3 (cycles 3rd, 4th, 5th of Table 1; page bits are sent but the block is selected by "the most significant address bits") | DS 6-7 p32, Figure 16 labels |
| Read status enhanced 78h | 3 row cycles (3rd, 4th, 5th) | Figure 20 labels p38 |
| Block protection status 7Ah | 3: cycle 1 = A19,A18 in IO7,IO6 and L elsewhere; cycle 2 = A27..A20; cycle 3 = A28 in IO0 (A29 in IO1 for 4Gb) | Table 6 p39 |
| 05h / 85h column change | 2 (column only) | DS 6-2 p17; Figure 13 labels |
| 90h, ECh, EDh, EFh, EEh | 1 | DS 6-8, 6-13, 6-14, 6-15 |

## 2. Commands

"Busy" column: only FFh, 70h, 78h are marked "Acceptable While Busy" (DS Table 17-1, p68). DS caution under Table 17-2: "None of the undefined command inputs can be accepted except for the command set in the above table."

| Command | 1st | 2nd | Addr cycles | Busy OK | Behaviour | Source |
|---|---|---|---|---|---|---|
| Read | 00h | 30h | 5 | no | Loads the page into the buffer; busy tR; then data out sequentially from the given column. After a 70h status poll, 00h (no address) returns to data output. | DS 6-2 p17; ONFI 5.11 |
| Random data output | 05h | E0h | 2 (column) | no | Changes the output column within the page currently in the buffer. Also valid in cache read, parameter page, unique ID and OTP read. Host must wait tWHR/tCCS (60 ns) before reading. | DS 6-2, 6-3, 6-13, 6-14, 6-15-3; Table 7 bytes 139-140 |
| Cache read sequential | 31h | - | 0 | no | After a completed 00h/30h read: busy tRCBSY, then the page read by the previous command is output from column 0 while the next sequential page is read into the cache. Valid across block boundaries. | DS 6-3 p22 |
| Cache read random | 00h | 31h | 5 | no | As above but the next page is the one addressed; column address is ignored. | DS 6-4 p24 |
| Cache read end | 3Fh | - | 0 | no | Replaces the last 31h; busy tRCBSY, then the last page is output; no further page is fetched. | DS 6-3, 6-4 |
| ID read | 90h | - | 1 (00h or 20h) | no | Address 00h: ID bytes (section 3). Address 20h: 4Fh 4Eh 46h 49h. No busy period shown. | DS 6-8 p33 |
| Parameter page read | ECh | - | 1 (00h) | no | Busy, then parameter page copies output (section 4). Stays in this mode until the next valid command. 05h/E0h selects position; after 70h, 00h re-enables data out. | DS 6-13 p41 |
| Unique ID read | EDh | - | 1 (00h) | no | Busy, then 16 copies of 32 bytes (16-byte ID followed by its 16-byte bitwise complement; XOR of the halves = FFh). 05h/E0h and 70h+00h as above. ID value itself: not stated. | DS 6-14 p45; ONFI 5.5 |
| Set feature | EFh | - | 1 (feature address) | no | Followed by 4 data bytes P1-P4; busy tFEAT. Volatile; not cleared by FFh. | DS 6-15, 6-15-1 |
| Get feature | EEh | - | 1 (feature address) | no | Busy tFEAT, then P1-P4 output. After 70h, 00h re-enables data out. | DS 6-15-2 p49 |
| Reset | FFh | - | 0 | yes | Aborts read/program/erase; status register becomes E0h (WP# high); busy tRST. A reset during program/erase may leave the selected location partially programmed/erased. A second reset while already resetting is "invalid". Does not reset feature settings. | DS 6-12 p40; DS 6-15 p47 |
| Page program | 80h | 10h | 5 | no | 80h + address loads data into the buffer from the given column; 10h programs; busy tPROG. During programming only 70h and FFh are accepted, "others are ignored". | DS 6-5 p26 |
| Random data input | 85h | - | 2 (column) | no | Within an 80h sequence (page program, cache program, two-plane, OTP program): changes the column for following data. Count not limited. | DS 6-5 p26; Figure 13 note |
| Cache program | 80h | 15h | 5 | no | As page program but 15h: cache busy tCBSY (SR[6]=0), then next 80h sequence may be loaded while the array programs (SR[5]=0). Last page ends with 10h (or 15h if host polls by 70h only; 10h required if host watches only R/B#). | DS 6-6 p29 |
| Block erase | 60h | D0h | 3 (row) | no | Erases the 64-page block; busy tERASE. During erase only 70h and FFh accepted. | DS 6-7 p32 |
| Status read | 70h | - | 0 | yes | Outputs the status register on each RE#; stays in status mode until the next valid command. | DS 6-9 p36 |
| Status enhanced read | 78h | - | 3 (row) | yes | Supported. Status for the plane named by the row address: SR[6], SR[5] shared by both planes; SR[0], SR[1] (DS also lists SR[3], SR[4]) are per plane. "Not allowed at power-on Reset (FFh) command, OTP enabled operation." | DS 6-10 p38 |
| Block protection status read | 7Ah | - | 3 (Table 6) | not marked | Outputs one byte: IO2 = PT#, IO1 = SP#, IO0 = SP (table below). | DS 6-11 p38, Table 5 |

Not in the DS command tables (so not accepted, per the caution): copyback read 00h/35h and copyback program 85h/10h. Note the parameter page nevertheless sets the copyback bits (section 4).

### Two-plane commands (DS Table 17-2, p68; DS 6-16..6-18, p57)

| Operation | Cycle 1 | Cycle 2 | Cycle 3 | Cycle 4 |
|---|---|---|---|---|
| Two-plane program (ONFI) | 80h | 11h | 80h | 10h |
| Two-plane cache program (ONFI) | 80h | 11h | 80h | 15h |
| Two-plane block erase (ONFI) | 60h | D1h | 60h | D0h |
| Two-plane program (traditional) | 80h | 11h | 81h | 10h |
| Two-plane cache program (traditional) | 80h | 11h | 81h | 15h |
| Two-plane erase (traditional) | 60h | 60h | D0h | - |

| Rule | Source |
|---|---|
| 11h / D1h: short busy tDBSY, then the second plane's sequence is given; final 10h/15h/D0h starts the array operation on both planes (tPROG / tERASE). | DS 6-17, 6-18; Figures 38-40 text ("Busy - tDBSY", "Busy - tPROG", "Busy - tERASE") |
| The two addresses must differ in A18. Page address A12-A17 must be the same in both planes. Block address may differ. | DS 6-16, 6-17 notes |
| Only same-type operations can be combined (no erase on one plane with program on the other). | DS 6-16 |
| 85h random data input is allowed inside two-plane program. | DS 6-17 |
| 70h gives combined status; on failure 78h tells which plane failed. | DS 6-16 |
| Traditional form: first address has A18 low and (per the figure text) A12-A17 and upper bits "Fixed Low"; second address has A18 high and the valid page/block. Traditional erase: first 60h address A18 low, second 60h address A18 high. | Figures 38-40 text p61-62 |
| ONFI parameter page declares concurrent (not overlapped) interleaving, no block address restrictions, program cache supported, addresses may change between 15h (byte 114 = 0Eh). | Table 7; ONFI 5.4.1.26 |

### Features (DS 6-15, Tables 8-1..8-3, p47)

| Feature address | Meaning |
|---|---|
| 90h | Array operation mode |
| A0h | Block protection operation (valid only when PT pin is high) |
| 00h-8Fh, 91h-9Fh, A1h-FFh | Reserved |

ONFI 5.20.1 defines feature 01h (timing mode) as required for ONFI 1.0 targets; the datasheet lists 01h as reserved. What the chip does for a set/get of a reserved address: not stated.

Feature 90h, P1 (P2-P4 reserved, 00h):

| P1 | Mode | Notes |
|---|---|---|
| 00h | Normal array operation | Power-on default ("clear to 00h at power cycle") |
| 01h | OTP operation (IO0 = 1) | 00h/30h and 80h/10h address the OTP area |
| 03h | OTP protection (IO1 = 1, IO0 = 1) | Followed by 80h, address, 10h to lock the OTP area |

Feature A0h, P1 (P2-P4 reserved):

| Bit | IO7 | IO6 | IO5 | IO4 | IO3 | IO2 | IO1 | IO0 |
|---|---|---|---|---|---|---|---|---|
| Field | 0 | 0 | BP2 | BP1 | BP0 | Invert | Complementary | SP |

Power-on value 38h (BP2..0 = 111, all locked). Once SP = 1, BPx, Invert, Complementary cannot be changed until the next power cycle. WP# must be high before the set feature for block protection.

### OTP operations (DS 6-15-3, p50-54)

| Item | Value |
|---|---|
| Enter | EFh, 90h, P1 = 01h, P2-P4 = 00h |
| Exit (operation or protect mode) | EFh, 90h, P1 = 00h |
| Read | 00h, col1, col2, OTP page, 00h, 00h, 30h; busy tR; data out. 05h/E0h allowed. Cache read not supported in OTP. (address bytes from Figure 29 text) |
| Program | 80h, col1, col2, OTP page, 00h, 00h, data, 10h; busy tPROG; 85h allowed |
| OTP page addresses | 02h-1Fh (30 pages) |
| Erased state / erase | Default all "1"; non-erasable |
| Partial programs per OTP page | 8 |
| Protect | EFh, 90h, P1 = 03h; then 80h, address (any value; Figure 33 shows 00h cycles), 10h; busy tOBSY (30 us). Whole OTP area becomes read-only permanently; cannot be unprotected. |
| Status | R/B# or 70h; 78h not allowed in OTP mode (DS 6-10) |

### Block protection (DS 6-15-4, Table 9, Figure 34, p55-56)

| PT pin at power-on | Effect |
|---|---|
| Low or floating (internal weak pull-down) | Block protection disabled; feature A0h not valid; only WP# protects (whole chip) |
| High | Block protection enabled; all blocks protected (BP = 111) even with WP# high, until un-protected through feature A0h |

Program or erase of a protected block: R/B# low for tPBSY (3 us), then 70h returns **60h**.

Table 9 (BP2 BP1 BP0 / Invert / Complementary -> locked area):

| BP | I=0,C=0 | I=1,C=0 | I=0,C=1 | I=1,C=1 |
|---|---|---|---|---|
| 000 | all unlocked (I,C = x) | | | |
| 001 | upper 1/64 | lower 1/64 | lower 63/64 | upper 63/64 |
| 010 | upper 1/32 | lower 1/32 | lower 31/32 | upper 31/32 |
| 011 | upper 1/16 | lower 1/16 | lower 15/16 | upper 15/16 |
| 100 | upper 1/8 | lower 1/8 | lower 7/8 | upper 7/8 |
| 101 | upper 1/4 | lower 1/4 | lower 3/4 | upper 3/4 |
| 110 | upper 1/2 | lower 1/2 | block 0 | block 0 |
| 111 | all locked (default; I,C = x) | | | |

Table 5, 7Ah output (IO[7:3] = x):

| State | IO2 (PT#) | IO1 (SP#) | IO0 (SP) |
|---|---|---|---|
| Block protected, device solid-protected | 0 | 0 | 1 |
| Block protected, not solid-protected | 0 | 1 | 0 |
| Block un-protected, device solid-protected | 1 | 0 | 1 |
| Block un-protected, not solid-protected | 1 | 1 | 0 |

## 3. Read ID

Address 00h (DS Table 2, p33):

| DS byte | Order read | 2Gb value | 4Gb value | Meaning |
|---|---|---|---|---|
| Byte0 | 1st | C2h | C2h | Manufacturer |
| Byte1 | 2nd | DAh | DCh | Device ID |
| Byte2 | 3rd | 90h | 90h | see below |
| Byte3 | 4th | 95h | 95h | see below |
| Byte4 | 5th | 06h | 56h | see below |

Bit fields (DS Table 3, p34), with the 2Gb decode:

| Byte | Bits | Field | Encodings listed in DS | 2Gb value |
|---|---|---|---|---|
| Byte2 (90h) | IO1-0 | Die number | 00 = 1, 01 = 2 | 00 = 1 |
| | IO3-2 | Cell structure | 00 = SLC | 00 = SLC |
| | IO5-4 | Number of concurrently programmed pages | 00 = 1, 01 = 2 | 01 = 2 |
| | IO6 | Interleaved operations between multiple die | 0 = not supported | 0 |
| | IO7 | Cache program | 1 = supported | 1 |
| Byte3 (95h) | IO1-0 | Page size (excluding spare) | 01 = 2KB | 01 |
| | IO2 | Spare area size per 512 B | 1 = 16 B | 1 |
| | IO5-4 | Block size (excluding spare) | 01 = 128KB | 01 |
| | IO6 | Organisation | 0 = x8 | 0 |
| | IO7, IO3 | Sequential read cycle time | (0,0) = 25 ns; (1,0) = 20 ns | (1,0) = 20 ns |
| Byte4 (06h) | IO1-0 | ECC level requirement | 10 = 4-bit ECC / 528 B | 10 |
| | IO3-2 | Planes per CE | 00 = 1, 01 = 2, 10 = 4 | 01 = 2 |
| | IO6-4 | Plane size | 000 = 1Gb, 101 = 2Gb | 000 = 1Gb |
| | IO7 | Reserved | 0 | 0 |

Bytes read after Byte4: **not stated** in the datasheet. ONFI 5.3 / 7.1.5: "Reading beyond the first two bytes yields values as specified by the manufacturer."

Address 20h (DS 6-8; ONFI 5.3): returns 4Fh, 4Eh, 46h, 49h ("ONFI"). ONFI: reading beyond four bytes yields indeterminate values; only addresses 00h and 20h are valid for 90h.

## 4. ONFI parameter page as reported (DS Table 7, p43-44; field meanings ONFI 5.4.1)

Multi-byte fields are little-endian (ONFI 5.4.1: least significant byte first).

| Bytes | Field | Bytes as listed (2Gb) | Decoded |
|---|---|---|---|
| 0-3 | Signature | 4Fh 4Eh 46h 49h | "ONFI" |
| 4-5 | Revision number | 02h 00h | bit 1: ONFI 1.0 |
| 6-7 | Features supported | 18h 00h | bit 3 interleaved operations; bit 4 odd-to-even copyback; bit 2 = 0: non-sequential page programming NOT supported; bit 1 = 0 no multi-LUN; bit 0 = 0 8-bit bus |
| 8-9 | Optional commands supported | 3Fh 00h | bit 0 page cache program; bit 1 read cache; bit 2 get/set features; bit 3 read status enhanced; bit 4 copyback; bit 5 read unique ID |
| 10-31 | Reserved | 00h | |
| 32-43 | Device manufacturer | 4Dh 41h 43h 52h 4Fh 4Eh 49h 58h 20h 20h 20h 20h | "MACRONIX    " |
| 44-63 | Device model | 4Dh 58h 33h 30h 4Ch 46h 32h 47h 31h 38h 41h 43h + 8 x 20h | "MX30LF2G18AC        " |
| 64 | JEDEC manufacturer ID | C2h | |
| 65-66 | Date code | 00h 00h | not implemented |
| 67-79 | Reserved | 00h | |
| 80-83 | Data bytes per page | 00h 08h 00h 00h | 2048 |
| 84-85 | Spare bytes per page | 40h 00h | 64 |
| 86-89 | Data bytes per partial page | 00h 02h 00h 00h | 512 |
| 90-91 | Spare bytes per partial page | 10h 00h | 16 |
| 92-95 | Pages per block | 40h 00h 00h 00h | 64 |
| 96-99 | Blocks per LUN | 00h 08h 00h 00h | 2048 |
| 100 | Number of LUNs | 01h | 1 |
| 101 | Address cycles | 23h | column cycles (bits 7-4) = 2; row cycles (bits 3-0) = 3 |
| 102 | Bits per cell | 01h | 1 |
| 103-104 | Bad blocks maximum per LUN | 28h 00h | 40 |
| 105-106 | Block endurance | 01h 05h | 1 x 10^5 |
| 107 | Guaranteed valid blocks at beginning of target | 01h | 1 (block 0) |
| 108-109 | Block endurance for guaranteed valid blocks | 01h 03h | read as value/multiplier: 1 x 10^3 (matches Table 18 "up to 1K P/E cycle"); ONFI 5.4.1.21 itself says "This value is not encoded" |
| 110 | Programs per page | 04h | 4 |
| 111 | Partial programming attributes | 00h | no constraints |
| 112 | Number of bits ECC correctability | 04h | 4 bits (ONFI: per 512 bytes of data) |
| 113 | Number of interleaved address bits | 01h | 1 |
| 114 | Interleaved operation attributes | 0Eh | bit 0 = 0 concurrent; bit 1 no block address restrictions; bit 2 program cache supported; bit 3 addresses may change between 15h |
| 115-127 | Reserved | 00h | |
| 128 | I/O pin capacitance | 0Ah | 10 pF |
| 129-130 | Timing mode support | 3Fh 00h | modes 0-5 |
| 131-132 | Program cache timing mode support | 3Fh 00h | modes 0-5 |
| 133-134 | tPROG max (us) | 58h 02h | 600 |
| 135-136 | tBERS max (us) | ACh 0Dh | 3500 |
| 137-138 | tR max (us) | 19h 00h | 25 |
| 139-140 | tCCS min (ns) | 3Ch 00h | 60 |
| 141-163 | Reserved | 00h | |
| 164-165 | Vendor specific revision number | 00h | |
| 166-253 | Vendor specific | 00h | |
| 254-255 | Integrity CRC | "Set at Test" | value not given in DS |
| 256-511 | Redundant page 1 | copy of bytes 0-255 | |
| 512-767 | Redundant page 2 | copy of bytes 0-255 | |
| 768+ | "Additional Redundant Parameter Pages" | count not stated | |

Copies: DS 6-13 says "three copies of 256-byte data and additional redundant parameter pages"; the number of additional copies and what follows the last one are **not stated**. ONFI 5.4: reading beyond the final copy returns indeterminate values; a host detects the end when fewer than two signature bytes match (ONFI 3.3.2, 5.4.1.39).

Inconsistency to be aware of: bytes 6-7 bit 4 and bytes 8-9 bit 4 claim copyback, but the datasheet defines no copyback commands (no 35h, no 85h/10h copyback program in Tables 17-1/17-2).

### CRC (ONFI 5.4.1.36; DS Table 7 note repeats the polynomial)

| Property | Value |
|---|---|
| Coverage | bytes 0..253 inclusive |
| Polynomial | G(X) = X^16 + X^15 + X^2 + 1 (8005h) |
| Initial value | 4F4Eh |
| Final XOR | none |
| Reflection | none ("no reversal of the data bytes or the CRC calculated value") |
| Data ordering text | "calculated on word (16-bit) quantities starting with bytes 1:0 ... processed from the most significant bit (bit 15) to the least significant bit (bit 0). Even bytes ... in the lower byte (bits 7:0). Odd bytes ... in the upper byte (bits 15:8)." |
| Storage | 16-bit word at bytes 254-255; byte order follows the general rule (LSB in byte 254) |

Ambiguity: read literally, the word ordering feeds the odd byte before the even byte of each pair. A plain byte-sequential MSB-first CRC (byte 0, 1, 2, ...) gives a different result. Computed here over Table 7's 2Gb values (derived, not from the documents):

| Reading | CRC | Bytes 254, 255 |
|---|---|---|
| Byte-sequential (byte 0 first) | EAA8h | A8h, EAh |
| Literal word reading (odd byte of each pair first) | 74D7h | D7h, 74h |

Recommend settling this from a parameter page dump of the real unit (which will also show the true vendor bytes and the number of copies).

## 5. Status register (DS Table 4, p36; DS 6-3, 6-6, 6-10, 6-12, 6-15-4)

| Bit | Name | Applies to | 0 | 1 |
|---|---|---|---|---|
| SR[0] | Chip status (pass/fail) | Page program, cache program (page N), block erase | Passed | Failed |
| SR[1] | Cache program result | Cache program (page N-1) | Passed | Failed |
| SR[2-4] | Not used | | | |
| SR[5] | Ready/Busy of the P/E/R controller (true array state) | Cache program / cache read; in all other operations same as SR[6] | Busy | Ready |
| SR[6] | Ready/Busy (same as R/B# pin) | Page program, block erase, cache program, read, cache read | Busy | Ready |
| SR[7] | Write protect | All | Protected | Unprotected |

| Context | Behaviour | Source |
|---|---|---|
| After reset FFh | E0h when WP# is high (SR7=1, SR6=1, SR5=1, rest 0). With WP# low: not stated explicitly (SR7 = 0 by Table 4 would give 60h; derived). | DS 6-12 |
| Power-up | Value not stated explicitly. | - |
| Page program / erase | SR[6]=SR[5]=0 while busy; SR[0] valid when SR[6] returns to 1. | DS 6-5, 6-7; ONFI 5.6, 5.13 |
| Cache program | SR[6]=0 for tCBSY after 15h, then 1 (cache can take the next page) while SR[5] stays 0 until the array program ends. SR[1] = result of the previous page, updated when SR[6] goes 0->1 or the chip is ready. SR[0] = result of the current page, updated when SR[5] goes 0->1 (end of internal programming). | DS 6-6 p29; Table 4 notes |
| Read / cache read | SR[6] = R/B#; SR[5] = 0 while the chip is doing an internal (background) read, 1 when idle. After 70h, issue 00h to return to data output. | DS 6-3, 6-4 |
| Protected-block program/erase | 70h returns 60h (SR7=0, SR6=1, SR5=1, SR0=0) after tPBSY. | DS 6-15-4 |
| Two-plane | 70h: combined status; 78h + row address: SR[0], SR[1] of that plane; SR[6], SR[5] shared. | DS 6-10, 6-16; ONFI 5.7 Table 18 (FAIL, FAILC are OR-ed for 70h) |
| ONFI validity rule | When RDY (SR6) = 0 all bits except WP# are invalid; WP# is always valid. Reserved bits read 0. FAILC valid only after the second 15h or the 10h. | ONFI 5.10 |
| Output | Status is output on every RE# while in status mode (mode persists until the next valid command). | DS 6-9 |

## 6. Timing constants

| Symbol | Meaning | Min | Typ | Max | Unit | DS table |
|---|---|---|---|---|---|---|
| tR | Array to buffer transfer (page read) | | | 25 | us | Table 15 AC Characteristics |
| tRCBSY | Busy time for cache read (31h/3Fh) | | 3.5 | 25 | us | Table 14 Program and Erase Characteristics |
| tPROG | Page program | | 300 | 600 | us | Table 14 |
| tCBSY | Busy time for cache program (after 15h) | | 5 | 600 | us | Table 14 |
| tDBSY | Busy after 11h / D1h (two-plane) | | 0.5 | 1 | us | Table 14 |
| tERASE (tBERS) | Block erase | | 1 | 3.5 | ms | Table 14 |
| tFEAT | Busy for set/get feature | | | 1 | us | Table 14 |
| tOBSY | Busy for OTP program at OTP protection mode | | | 30 | us | Table 14 |
| tPBSY | Busy for program/erase at a protected block | | | 3 | us | Table 14 |
| NOP | Partial programs in the same page | | | 4 | cycles | Table 14 |
| tRST | Reset time from Idle / Read / Program / Erase | | | 5 / 5 / 10 / 500 | us | Table 15 (single value "5/5/10/500" sits under the Typical/Max columns; taken as max, as ONFI Table of timing modes lists tRST as a maximum) |
| tWB | WE# high to busy | | | 100 | ns | Table 15 |
| tWHR | WE# high to RE# low | 60 | | | ns | Table 15 |
| tRHW | RE# high to WE# low | 60 | | | ns | Table 15 |
| tADL | Last address to data loading (program) | 70 | | | ns | Table 15 |
| tWW | WP# transition to WE# high | 100 | | | ns | Table 15 |
| tRR | Ready to RE# falling | 20 | | | ns | Table 15 |
| tRC / tWC | Read / write cycle | 20 / 20 | | | ns | Table 15 |
| tCCS | Change column setup | 60 | | | ns | Table 7 bytes 139-140 only |
| Power-on ready | Internal power-on reset after VCC reaches VCC min; identify end by R/B# or wait | | | 1 | ms | DS 8-2, Figure 44 ("1 ms (Max.)"; R/B# valid after "10us (Max.)") |

Cache program total (DS Figure 15-2 note): tPROG of the final 10h = programming time of the last page + programming time of page (last-1) - command/address input time - data loading time of the last page.

Busy time for ECh and EDh: the datasheet's figures were not read; ONFI Figures 24/25 show tR.

## 7. Behavioural rules

| Rule | Statement | Source |
|---|---|---|
| Program order | "The page program operation in a block should start from the low address to high address." Parameter page features bit 2 = 0: non-sequential page programming not supported (ONFI 5.4.1.3: host shall program pages in order starting with page 0). What happens on violation: not stated. | DS 6-5; Table 7 |
| Partial page program | Up to 4 times per page (NOP = 4); random data input (85h) within one program is not limited. OTP pages: 8. Exceeding NOP: not stated (ONFI 5.4.1.22: programming the same portion without erase gives indeterminate contents). | DS 6-5; Table 14; DS 6-15-3 |
| Bit direction | Stated explicitly only for OTP ("default to 1 and allows ... program to be 0"). For the array: shipped good blocks are all FFh (DS 9-1); ONFI 5.6: after a successful erase all bits are one. | DS 6-15-3, 9-1; ONFI 5.6 |
| Erase | Erases one block of 64 pages; clears bad-block marks too ("it may be cleared by any erase operation"). | DS 6-7, 9-1 |
| Protected block (PT mode) | Program/erase attempt: busy tPBSY, status 60h; array unchanged (implied by "protect"). | DS 6-15-4 |
| Bad block | "The erase operation at the bad blocks is not recommended." Failed blocks "will be identified and given errors in status register bits for attempts on erasing them" (Figure 50 note). ONFI 3.2.2: erasing/programming a defective block yields indeterminate results. | DS 9-1, Figure 50; ONFI 3.2.2 |
| Invalid command | Only the caution "None of the undefined command inputs can be accepted". Resulting state: not stated. | DS Table 17-2 caution |
| Commands while busy | During program and erase only 70h and FFh are accepted, "others are ignored". Table 17-1 marks FFh, 70h, 78h as acceptable while busy. | DS 6-5, 6-7, Table 17-1 |
| Mode persistence | 70h, ECh, EDh, EFh, EEh each keep the device in that mode "until next valid command". | DS 6-9, 6-13, 6-14, 6-15-1, 6-15-2 |
| WP# pin | WP# low: program/erase not accepted (Table 16 "Program/Erase Inhibit", WP# = L). WP# must be high for command/address input in write mode and during programming/erasing. "WP# going Low can cause program and erase operations automatically reset." WP# must be stable tWW (100 ns) before the WE# rising edge of the confirm. SR[7] = 0 when protected. | DS 3-1 p12; Table 16; DS 8-2-1 |
| WP# in ONFI state machine | 80h or 60h decoded with WP# low returns to idle (command dropped). WP# shall only change when no command is executing. | ONFI 7.1.2 T_Cmd_Decode; ONFI 2.14 |
| CE# | CE# don't care during read and program latency; CE# high while busy does not enter standby. | DS Figures 8, 14 notes; DS 3-1 |
| Address counter | Internal address counter increments by one on each RE# falling edge. Reading past the end of the page: not stated in DS; ONFI 5.11: indeterminate. | DS 3-1 p12 |
| Power-up | No command accepted during internal power-on reset (up to 1 ms); feature 90h = 00h, feature A0h = 38h; PT pin sampled at power-on. Keep WP# low during power on/off. Whether FFh is required as the first command: not stated in DS (ONFI's state machine accepts only FFh after power-on, 7.1.2 T_PowerOnReady). | DS 8-2; Tables 8-2, 8-3 |
| Feature persistence | Features are volatile; FFh does not reset them. | DS 6-15 |
| Reset during P/E | Selected location may be partially programmed/erased. | DS 6-12 |

## 8. Bad blocks

| Item | Value | Source |
|---|---|---|
| Factory mark | 1st byte of the spare area (column 2048, derived) of the 1st **and** 2nd page of the block = 00h | DS 9-1 p73; Figure 47 note 1; revision history 1.2 ("from non-FFh to 00h", "from 1st or 2nd page to 1st and 2nd page") |
| Good blocks at shipment | All data bytes FFh | DS 9-1 |
| Valid blocks | min 2008, max 2048 (so at most 40 bad); parameter page bytes 103-104 = 40 | Table 18; Table 7 |
| Guaranteed | Block 0 good up to 1K P/E cycles with ECC | Table 18 |
| Recommended scan (Figure 47) | For block = 0..2047: read the 1st byte of the spare area of the 1st and 2nd pages; if 00h, add to the bad block table; build the table before any erase or program, since an erase can clear the marks | DS 9-2 p74 |
| ONFI scan (differs) | Checks every spare byte of the first and the last page of each block for 00h | ONFI 3.2.2, Figure 13 |
| Runtime failures | Program/erase failure: status read, then block replacement; read failure: ECC | Table 19 |

## 9. ECC

| Item | Statement | Source |
|---|---|---|
| Requirement | 4-bit ECC per (512+16) bytes, by the host | DS 2 p7; DS 1 p6; ordering code "18A = 4-bit ECC Requirement" |
| ID encoding | Byte4 IO1-0 = 10: "4-bit ECC/528B" | Table 3 |
| Parameter page | byte 112 = 04h | Table 7 |
| Internal ECC | None described. No ECC-enable feature and no ECC status bits (SR[2-4] "Not Used"); Figure 51 says "ECC handling by the host controller". | DS Table 4, Tables 8-x, Figure 51 |

## 10. 2Gb versus 4Gb

| Item | 2Gb | 4Gb | Source |
|---|---|---|---|
| Device ID (Byte1) | DAh | DCh | Table 2 |
| ID Byte4 | 06h (plane size 1Gb) | 56h (plane size 2Gb) | Tables 2, 3 |
| Blocks / blocks per plane | 2048 / 1024 | 4096 / 2048 | DS 1; Table 7 |
| 5th address cycle | A28 only | A29, A28 | Table 1 note 2 |
| Parameter page model string | "MX30LF2G18AC" | "MX30LF4G18AC" | Table 7 bytes 44-63 |
| Parameter page blocks per LUN | 00h 08h 00h 00h | 00h 10h 00h 00h | Table 7 bytes 96-99 |
| Parameter page bad blocks max | 28h 00h (40) | 50h 00h (80) | Table 7 bytes 103-104 |
| Valid blocks min/max | 2008 / 2048 | 4016 / 4096 | Table 18 |
| Scan end block | 2047 | 4095 | Figure 47 note 2 |

Everything else (commands, timings, status, features) is shared.

## 11. From ONFI 1.0 only

| Topic | What ONFI says | Section |
|---|---|---|
| Mandatory commands | Read 00h/30h, Change Read Column 05h/E0h, Block Erase 60h/D0h, Read Status 70h, Page Program 80h/10h, Change Write Column 85h, Read ID 90h, Read Parameter Page ECh, Reset FFh. Optional: copyback, read cache (31h, 00h/31h, 3Fh), interleaved 11h/D1h, 78h, 15h, EDh, EEh, EFh. | 5.1 Table 14 |
| Acceptable while busy | 70h, 78h, FFh only. Target-level commands (need R/B# = 1): Read ID, Read Parameter Page, Read Unique ID, Get/Set Features, Reset. | 5.1 Table 14; 7.1.2 note |
| Parameter page layout | Offsets as in section 4. Unused fields 0. Three mandatory copies (0-255, 256-511, 512-767), further copies optional. Redundant copies shall be stored, not regenerated. Values are static. | 5.4.1, Table 16 |
| Parameter page read flow | ECh, address 00h, R/B# low for tR, then copies output back to back. Change Read Column allowed. After Read Status, 00h resumes data output. 78h shall not be used. Reading past the last copy: indeterminate. | 5.4; 7.1.6 |
| CRC | As in section 4 (init 4F4Eh, poly 8005h, bytes 0-253, no final XOR, no reflection, word ordering text). | 5.4.1.36 |
| Read ID 20h | Returns 4Fh 4Eh 46h 49h; beyond four bytes indeterminate. Only addresses 00h and 20h are valid; reading 36 bytes from 00h is not a valid way to reach the signature. A new command cycle ends the ID output. Read ID invalidates the page register and clears change-column permission. | 5.3; 7.1.5 |
| Read ID 00h | MID, DID, then manufacturer-specified bytes. | 5.3 |
| Reset | Puts the target in its power-up state; may be issued in any state. R/B# and SR[6] go to zero for tRST, then one. Page register invalidated; SR[1:0] cleared to 00b on completion; Read Status is accepted during reset. tRST maxima by state: idle / program / erase = 5 / 10 / 500 us in timing modes 1-5 (1000 us in mode 0). | 5.2; 7.1.4; 7.2.5; 4 (timing mode tables) |
| Power-on | R/B# valid 10 us after VCC min, ready within 1 ms; after power-on the target state machine waits for FFh. | 2.13.1; 7.1.2 |
| Read status | 70h returns SR as WP# / RDY / ARDY / R / R / R / FAILC / FAIL (bits 7..0). While in status mode each read returns status; 00h returns to data output. For interleaved operations FAIL and FAILC are OR-ed across planes for 70h and per-plane for 78h; bits 7..2 are shared. 78h with an invalid row address: indeterminate status. | 5.7, 5.8, 5.10, 6.2, 7.2.4 |
| R/B# | R/B# is the AND of SR[6] of all LUNs. | 2.13.2 |
| Erase result | After a successful erase all bits in the block are one. SR[0] valid from SR[6] 0->1 until the next SR[6] 1->0. | 5.6 |
| Program | Writing beyond the end of the page register is undefined. | 5.13 |
| Read cache | Requires a completed Read first; data output always starts at column 0; host shall not issue 31h after the last page of the LUN. | 5.12 |
| Features | Set: EFh, FA, P1-P4, busy tFEAT. Get: EEh, FA, busy tFEAT, P1-P4; reading beyond the fourth byte is indeterminate. Feature 01h timing mode (P1 = mode number, default 0, retained across reset); 80h-FFh vendor specific. Targets shall not be sensitive to reserved fields. | 5.18-5.20; 7.1.12 |
| Unique ID | 16-byte UID + 16-byte complement, 16 copies (512 bytes); beyond 512 bytes indeterminate. | 5.5 |
| Addressing | Column cycles first, then row; LSB cycle first; unused high bits zero; row = LUN : block : page; interleaved (plane) bits are the lowest block-address bits. | 3.1, 3.1.1 |
| First parameter page read | Host uses timing mode 0, tR = 200 us, tCCS = 500 ns until the page is read. | 4; 5.4 |

## Not determinable from the two documents

- Read ID bytes after Byte4 (wrap, repeat, or other).
- The CRC bytes 254-255 (datasheet: "Set at Test") and which reading of the ONFI word-ordering text the chip uses; number of parameter page copies beyond three and what follows them.
- Unique ID value.
- Status register value at power-up, and after reset with WP# low.
- Whether FFh is required as the first command after power-up (datasheet silent).
- Effect of an undefined opcode, of get/set feature on a reserved address (including ONFI's 01h), and of violating sequential page order or NOP.
- Status bits returned when programming/erasing a factory bad block.
- Whether tRST "5/5/10/500" and tPBSY/tOBSY/tFEAT are typical or maximum is read from column position (taken as max).
- Busy duration for ECh/EDh in the datasheet (figures are images; ONFI shows tR).
- Why the parameter page sets copyback bits while the datasheet has no copyback commands.
