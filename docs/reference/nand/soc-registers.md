# i.MX6 Dual/Quad: APBH-Bridge-DMA, BCH, GPMI register and behaviour reference

Source: *i.MX 6Dual/6Quad Applications Processor Reference Manual*, Rev. 2, 06/2014, part 1
(`../xz-vault/references/nxp-imx6/imx6dq-reference-manual-r2-part1.pdf`; the line numbers below are of a text extraction of it, `p1.txt`, not kept). PDF page index equals the printed page number.

| Block | Chapter | PDF pages | p1.txt lines | Base (ch. 2 memory map) | GIC IRQ (Table 3-1, p. 221) |
|---|---|---|---|---|---|
| APBH-Bridge-DMA | 14 | 589-627 | 30723-32940 | 0x0011_0000 (8 KB) | 45: "Logical OR of APBH-Bridge-DMA channels 0-3 completion and error interrupts" |
| BCH | 17 | 737-795 | 38864-42285 | 0x0011_4000 (16 KB) | 47: "BCH operation complete interrupt" |
| GPMI | 29 | 1443-1493 | 76135-79060 | 0x0011_2000 (8 KB) | 48: "GPMI operation timeout error interrupt" |

Table 3-1 numbers are GIC interrupt IDs (the first 32 are CPU-private and not listed in that table, section 3.2).

Conventions used below

- "SCT" = the manual's memory map lists `_SET` (+0x4), `_CLR` (+0x8), `_TOG` (+0xC) aliases for the register.
  Registers without SCT are listed only at their base offset in the map.
- **Access caveat.** The manual gives access per register in the memory map (R/W or R). Per-field access is
  conveyed only by the R/W rows of the bit diagrams, which do not survive text extraction. Field access below is
  "RW" unless the field description itself says otherwise (read-only, sticky, write-0-to-clear, ...). Treat the
  "RW" entries as *not confirmed per field*.
- Field reset values are decoded from the diagram "Reset" rows and the register reset value; they agree.
- "(sic)" marks text reproduced as the manual has it where it looks wrong.

---

## 1. APBH-Bridge-DMA (chapter 14)

### 1.1 Register map (section 14.5, pp. 600-604)

| Offset | Name | Reset | SCT | Access (map) |
|---|---|---|---|---|
| 0x000 | APBH_CTRL0 | 0xE000_0000 | yes | R/W |
| 0x010 | APBH_CTRL1 | 0x0000_0000 | yes | R/W |
| 0x020 | APBH_CTRL2 | 0x0000_0000 | yes | R/W |
| 0x030 | APBH_CHANNEL_CTRL | 0x0000_0000 | yes | R/W |
| 0x040 | APBH_DEVSEL | 0x0000_0000 | no | R/W |
| 0x050 | APBH_DMA_BURST_SIZE | 0x0055_5555 | no | R/W |
| 0x060 | APBH_DEBUG | 0x0000_0000 | no | R/W |
| 0x100 + n*0x70 | APBH_CHn_CURCMDAR | 0x0000_0000 | no | R/W (map); field is drawn read-only |
| 0x110 + n*0x70 | APBH_CHn_NXTCMDAR | 0x0000_0000 | no | R/W |
| 0x120 + n*0x70 | APBH_CHn_CMD | 0x0000_0000 | no | R/W |
| 0x130 + n*0x70 | APBH_CHn_BAR | 0x0000_0000 | no | R/W |
| 0x140 + n*0x70 | APBH_CHn_SEMA | 0x0000_0000 | no | R/W |
| 0x150 + n*0x70 | APBH_CHn_DEBUG1 | 0x00A0_0000 | no | R/W (map) |
| 0x160 + n*0x70 | APBH_CHn_DEBUG2 | 0x0000_0000 | no | R/W (map) |
| 0x800 | APBH_VERSION | 0x0301_0000 | no | R/W (map); fields "fixed read-only" |

Per-channel block: base 0x100, stride 0x70 ("112d x i"), n = 0..15 (16 channel register sets are listed, CH0 at
0x100 ... CH15 at 0x790-0x7F0). Spot checks from the map: CH1_CURCMDAR 0x170, CH2 0x1E0, CH3 0x250, CH4 0x2C0,
CH8 0x480, CH15 0x790, CH15_DEBUG2 0x7F0.

### 1.2 Channel assignment on this SoC

| Statement | Where |
|---|---|
| "The DMA supports four channels of DMA services": channel 0 = GPMI0, 1 = GPMI1, 2 = GPMI2, 3 = GPMI3 | 14.3, Table 14-2, p. 590 |
| Register map nevertheless defines 16 channel register sets (CH0..CH15) | 14.5 |
| CLKGATE_CHANNEL / RESET_CHANNEL / FREEZE_CHANNEL enumerate NAND0..NAND7 = bits 0..7 (0x0001..0x0080) and SSP = 0x0100 | 14.5.1, 14.5.4 |
| DMA_BURST_SIZE: CH0..CH7 are "GPMI channel 0..7", CH8 is SSP | 14.5.6 |
| NAND_LOCK and NAND_WAIT4READY apply to "GPMI channels (from channel 0 to channel 3)" | 14.3, p. 593 |
| BCH flowcharts say "GPMI DMA channel 4 (or 0/1/2/3/5/6/7)"; BCH text says "APHB DMA Channel (0,1,2 or 3)" and elsewhere "up to eight NAND devices" | 17.4.1 Fig. 17-6, 17.4.2, 17.4.2.2 |
| GPMI: "Individual state machine and DMA channel for each chip select"; up to four chip selects; one-to-one mapping (DMA channel n = chip select n) unless GPMI_CTRL1[DECOUPLE_CS]=1 | 29.4, 29.4.1 |
| IRQ 45 is the OR of channels 0-3 completion and error interrupts | Table 3-1 |

The manual is internally inconsistent between "four" and "eight" NAND channels; the SoC-specific statements
(Table 14-2, Table 3-1, 29.1 "up to four NAND flash chip selects") all say channels 0-3.

### 1.3 APBH_CTRL0 (0x000, SCT, reset 0xE000_0000) - 14.5.1

| Bits | Field | Access | Reset | Meaning |
|---|---|---|---|---|
| 31 | SFTRST | RW | 1 | 0 = normal operation. 1 (default) = "disable clocking with the APBH DMA and hold it in its reset (lowest power) state". "Can be turned on and then off to reset the APBH DMA block to its default state." |
| 30 | CLKGATE | RW | 1 | Must be 0 for normal operation; 1 gates off the clocks to the block. |
| 29 | AHB_BURST8_EN | RW | 1 | 1 (default) enables AHB 8-beat burst; 0 disables it. |
| 28 | APB_BURST_EN | RW | 0 | 1 = APB master does a continuous transfer when a device requests a burst DMA; 0 = a burst request is treated as 4/8 individual requests. |
| 27:16 | RSVD0 | - | 0 | Reserved, always set to zero. |
| 15:0 | CLKGATE_CHANNEL | RW | 0 | Per-channel clock gate; must be 0 for normal operation of each channel. Bit values: 0x0001 NAND0 ... 0x0080 NAND7, 0x0100 SSP. |

### 1.4 APBH_CTRL1 (0x010, SCT, reset 0) - 14.5.2

| Bits | Field | Access | Reset | Meaning |
|---|---|---|---|---|
| 31:16 | CHn_CMDCMPLT_IRQ_EN (bit 16+n, n=0..15) | RW | 0 | "Setting this bit enables the generation of an interrupt request for APBH DMA channel n." |
| 15:0 | CHn_CMDCMPLT_IRQ (bit n, n=0..15) | RW, sticky | 0 | "Interrupt request status bit for APBH DMA channel n. This sticky bit is set by DMA hardware and reset by software. It is ANDed with its corresponding enable bit to generate an interrupt." |

The register example clears it by writing the bitfield to 0; the BCH flowcharts say "Must use SCT clear" (Fig. 17-6, 17-9).

### 1.5 APBH_CTRL2 (0x020, SCT, reset 0) - 14.5.3

| Bits | Field | Access | Reset | Meaning |
|---|---|---|---|---|
| 31:16 | CHn_ERROR_STATUS (bit 16+n) | not stated (likely RO) | 0 | "Valid when corresponding Error IRQ is set." 0 = TERMINATION, "An early termination from the device causes error IRQ"; 1 = BUS_ERROR, "An AHB bus error causes error IRQ". |
| 15:0 | CHn_ERROR_IRQ (bit n) | RW, sticky | 0 | "Error interrupt status bit ... This sticky bit is set by DMA hardware and reset by software. It is ORed with the corresponding cmdcmplt irq to generate an irq to ARM." |

There is no separate error-interrupt enable. The manual does not say whether the error IRQ is ORed before or
after the CMDCMPLT enable gating. (Channel 0-7 descriptions say "APBX DMA Channel" - a copy/paste artefact.)

### 1.6 APBH_CHANNEL_CTRL (0x030, SCT, reset 0) - 14.5.4

| Bits | Field | Access | Reset | Meaning |
|---|---|---|---|---|
| 31:16 | RESET_CHANNEL | RW, self-clearing | 0 | "Setting a bit in this field causes the DMA controller to take the corresponding channel through its reset state. The bit is reset after the channel resources are cleared." Bit 16+n = channel n (NAND0..NAND7, SSP=0x0100). |
| 15:0 | FREEZE_CHANNEL | RW | 0 | "Setting a bit in this field will freeze the DMA channel associated with it. This field is a direct input to the DMA channel arbiter. When frozen, the channel is denied access to the central DMA resources." |

### 1.7 APBH_DEVSEL (0x040, reset 0) - 14.5.5

"In this chip, APBH DMA channel resource is enough for high speed peripherals, so this register is of no use and
reserved." Sixteen 2-bit fields CH15 (31:30) ... CH0 (1:0), all "Reserved".

### 1.8 APBH_DMA_BURST_SIZE (0x050, reset 0x0055_5555) - 14.5.6

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:18 | CH15..CH9 (2 bits each) | 0 | Reserved. |
| 17:16 | CH8 | 1 | DMA burst size for SSP: 0 BURST0, 1 BURST4, 2 BURST8. |
| 15:0 | CH7..CH0 (2 bits each, CHn at 2n+1:2n) | 1 each | "DMA burst size for GPMI channel n. Do not change. GPMI only support burst size 4." |

### 1.9 APBH_DEBUG (0x060, reset 0) - 14.5.7

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:1 | - | 0 | Reserved. |
| 0 | GPMI_ONE_FIFO | 0 | 1 = the 8 GPMI channels share one DMA FIFO; 0 = each uses its own. "Internal use only." |

### 1.10 Per-channel registers - 14.5.8 to 14.5.14

| Register | Bits | Field | Access | Reset | Meaning |
|---|---|---|---|---|---|
| CHn_CURCMDAR (+0x00) | 31:0 | CMD_ADDR | RO per diagram (map says R/W) | 0 | "Pointer to command structure currently being processed for channel n." |
| CHn_NXTCMDAR (+0x10) | 31:0 | CMD_ADDR | RW | 0 | "Pointer to next command structure for channel n." Software loads it with the first command and increments the semaphore to start. |
| CHn_CMD (+0x20) | 31:16 | XFER_COUNT | RW | 0 | Bytes to transfer to/from the device PIO register. "A value of 0 indicates a 64 KBytes transfer." |
| | 15:12 | CMDWORDS | RW | 0 | Number of PIO command words to send, "starting with the base PIO address of the GPMI0 control register and incrementing from there. Zero means transfer NO command words". |
| | 11:9 | - | - | 0 | Reserved. |
| | 8 | HALTONTERMINATE | RW | 0 | 1 = "immediately terminate the current descriptor and halt the DMA channel if a terminate signal is set". 0 = still terminates immediately, "but the channel will continue as if the count had been exhausted, meaning it will honor IRQONCMPLT, CHAIN, SEMAPHORE, and WAIT4ENDCMD". |
| | 7 | WAIT4ENDCMD | RW | 0 | Wait for the end-of-command signal from the APBH device before starting the next DMA command. |
| | 6 | SEMAPHORE | RW | 0 | Decrement the channel semaphore at completion of the current command structure. "If the semaphore decrements to zero, then this channel stalls until software increments it again." |
| | 5 | NANDWAIT4READY | RW | 0 | NAND channel waits until the NAND device reports ready before executing the command. Ignored for non-NAND channels. |
| | 4 | NANDLOCK | RW | 0 | NAND channel remains locked in the arbiter at the expense of other NAND channels. Ignored for non-NAND channels. |
| | 3 | IRQONCMPLT | RW | 0 | Set the interrupt status bit upon completion of the current command, "i.e. after the DMA transfer is complete". |
| | 2 | CHAIN | RW | 0 | Another command is chained; at completion the channel follows "the pointer in APBH_CHn_CMDAR" (sic; NXTCMDAR). |
| | 1:0 | COMMAND | RW | 0 | 0 NO_DMA_XFER, 1 DMA_WRITE, 2 DMA_READ, 3 DMA_SENSE (section 1.11). |
| CHn_BAR (+0x30) | 31:0 | ADDRESS | RW | 0 | "Address of system memory buffer to be read or written over the AHB bus." Byte address; "transfers can start on any byte boundary". |
| CHn_SEMA (+0x40) | 31:24 | - | - | 0 | Reserved. |
| | 23:16 | PHORE | RO | 0 | "This read-only field shows the current (instantaneous) value of the semaphore counter." |
| | 15:8 | - | - | 0 | Reserved. |
| | 7:0 | INCREMENT_SEMA | W, reads 0x00 | 0 | Value written is added to the semaphore count atomically. "Writing a value of 0x02 increments the semaphore count by two, unless the DMA channel decrements the count on the same clock, then the count is incremented by a net one." |
| CHn_DEBUG1 (+0x50) | 31 | REQ | RO | 0 | DMA Request signal from the APB device. |
| | 30 | BURST | RO | 0 | DMA Burst signal from the APB device. |
| | 29 | KICK | RO | 0 | DMA Kick signal sent to the APB device. |
| | 28 | END | RO | 0 | DMA End Command signal from the APB device. |
| | 27 | SENSE | RO | 0 | Text: "reserved for this DMA Channel and always reads 0". |
| | 26 | READY | RO | 0 | Text: "reserved for this DMA Channel and always reads 0". |
| | 25 | LOCK | RO | 0 | Text: "reserved for this Channel and always reads 0". |
| | 24 | NEXTCMDADDRVALID | RO | 0 | Internal bit: the channel's next command address is valid. |
| | 23 | RD_FIFO_EMPTY | RO | 1 | Read FIFO empty. |
| | 22 | RD_FIFO_FULL | RO | 0 | Read FIFO full. |
| | 21 | WR_FIFO_EMPTY | RO | 1 | Write FIFO empty. |
| | 20 | WR_FIFO_FULL | RO | 0 | Write FIFO full. |
| | 19:5 | RSVD1 | - | 0 | Reserved. |
| | 4:0 | STATEMACHINE | RO | 0 | Channel state (table below). |
| CHn_DEBUG2 (+0x60) | 31:16 | APB_BYTES | RO | 0 | APB bytes remaining in the current transfer. |
| | 15:0 | AHB_BYTES | RO | 0 | AHB bytes remaining in the current transfer. |

The XFER_COUNT/CMDWORDS descriptions say "GPMI0" for every channel n (generic text).

CHn_DEBUG1.STATEMACHINE values (14.5.13):

| Value | Name | Meaning |
|---|---|---|
| 0x00 | IDLE | Idle state. |
| 0x01 | REQ_CMD1 | Waiting to receive the first word of a command. |
| 0x02 | REQ_CMD3 | Waiting for the third word. |
| 0x03 | REQ_CMD2 | Waiting for the second word. |
| 0x04 | XFER_DECODE | Processes the descriptor command field and branches. |
| 0x05 | REQ_WAIT | Waits for the PIO APB cycles to complete. |
| 0x06 | REQ_CMD4 | Waiting for the fourth word, or the PIO words when PIO count > 1. |
| 0x07 | PIO_REQ | Determines whether another PIO cycle is needed before DMA transfers. |
| 0x08 | READ_FLUSH | Read transfer: waiting for the last bytes to be pushed out on the APB. |
| 0x09 | READ_WAIT | Waiting for an AHB read to complete. |
| 0x0C | WRITE | DMA write: waiting for the AHB master arbiter to accept the request. |
| 0x0D | READ_REQ | DMA read: waiting for the AHB master arbiter to accept the request. |
| 0x0E | CHECK_CHAIN | After the DMA transfers, checks the CHAIN bit and branches. |
| 0x0F | XFER_COMPLETE | After the DMA transfers; determines the next step. |
| 0x14 | TERMINATE | Terminate signal set; waits for the current AHB transfer to complete. |
| 0x15 | WAIT_END | WAIT4ENDCMD set; waits until the device indicates the command is complete. |
| 0x1C | WRITE_WAIT | DMA write: waits until the AHB master completes the write. |
| 0x1D | HALT_AFTER_TERM | "If HALTONTERMINATE is set and a terminate signal is set, the state machine enters this state and effectively halts. A channel reset is required to exit this state". |
| 0x1E | CHECK_WAIT | "If the Chain bit is a 0, the state machine enters this state and effectively halts." |
| 0x1F | WAIT_READY | NANDWAIT4READY set; waits until GPMI indicates the external device is ready. |

### 1.11 APBH_VERSION (0x800, reset 0x0301_0000) - 14.5.15

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:24 | MAJOR | 0x03 | Fixed read-only. Example: `if (APBH_VERSION.B.MAJOR != 3) Error();` |
| 23:16 | MINOR | 0x01 | Fixed read-only. |
| 15:0 | STEP | 0x0000 | Fixed read-only. |

### 1.12 DMA command structure (14.3, Fig. 14-2, Table 14-4, pp. 590-593)

A channel command in system memory, little-endian 32-bit words:

| Word | Content | Loaded into |
|---|---|---|
| 0 | NEXTCMDADDR (NEXT_COMMAND_ADDRESS) | APBH_CHn_NXTCMDAR |
| 1 | Command word, same layout as APBH_CHn_CMD: XFER_COUNT[31:16], CMDWORDS[15:12], HALTONTERMINATE[8], WAIT4ENDCMD[7], SEMAPHORE (a.k.a. DECREMENT_SEMAPHORE)[6], NANDWAIT4READY[5], NANDLOCK[4], IRQONCMPLT (IRQ_COMPLETE)[3], CHAIN[2], COMMAND[1:0] | APBH_CHn_CMD |
| 2 | BUFFER ADDRESS ("DMA Buffer or Alternate CCW") | APBH_CHn_BAR |
| 3..n | 0-15 PIO words, "to Write to the Associated Peripheral Starting at its Base Address on the APBH Bus" | written to the device |

"Each word of the three-word DMA command structure corresponds to a PIO register of the DMA that is accessible
on the APBH bus. Normally, the DMA copies the next command structure onto these registers for processing at the
start of each command by following the value of the pointer previously loaded into the NEXTCMD_ADDR register."
(14.4, p. 596.) Bit positions come from the APBH_CHn_CMD diagram (14.5.10); the prose says "CHAIN bit in bit 2 of
the second word".

COMMAND values (Table 14-3, p. 591, and 14.5.10):

| Value | Name | Behaviour |
|---|---|---|
| 0 | NO_DMA_XFER | "Perform any requested PIO word transfers, but terminate the command before any DMA transfer." |
| 1 | DMA_WRITE | PIO words, then DMA transfer **from the peripheral to system memory** for XFER_COUNT bytes. |
| 2 | DMA_READ | PIO words, then DMA transfer **from system memory to the peripheral** for XFER_COUNT bytes (buffer at BUFFER_ADDRESS). |
| 3 | DMA_SENSE | PIO words, then conditional branch. "This command becomes a no-operation for any channel other than a GPMI channel." |

**DMA_SENSE polarity is stated both ways in the manual.**

- Table 14-3 and the prose of 14.3 (p. 592): "Follow the NEXTCMD_ADDR pointer if the peripheral sense is false.
  Follow the BUFFER_ADDRESS as a chain pointer if the peripheral sense line is true."
- APBH_CHn_CMD field description (14.5.10, p. 621): "Follow the NEXCMD_ADDR pointer if the perpheral sense is
  true. Follow the BUFFER_ADDRESS as a chain pointer if the peripheral sense line is false."

The usage examples agree with the first form: the sense descriptor's BAR points at the error chain
(`read[3].dma_bar = dma_error_handler; // if sense check fails, branch to error handler`, 17.4.2.1), and GPMI
DEBUG.DMA_SENSE = 1 means "a read and compare command failed or a timeout occured" (29.6.13).

Behaviour, in the manual's order:

| Topic | Manual statement | Section |
|---|---|---|
| PIO words | "The CMDPIOWORDS field, if non-zero, instructs the DMA engine to copy these words to the APB, beginning at the first register address offset for the peripheral and incrementing the register offset each cycle." For GPMI that is CTRL0 (0x00), COMPARE (0x10), ECCCTRL (0x20), ECCCOUNT (0x30), PAYLOAD (0x40), AUXILIARY (0x50) - see the descriptor legend, Fig. 17-7. | 14.3 |
| No SCT from DMA | "The DMA master generates only normal read/write transfers to the APBH. It does not generate set, clear, or toggle (SCT) transfers." | 14.3 |
| Order | "After any requested PIO words have been transferred to the peripheral, the DMA examines the two-bit command field". | 14.3 |
| Byte alignment | "The DMA engine contains a shared byte aligner ... Peripherals always assume little-endian-aligned data arrives or departs on their 32-bit APB." | 14.3 |
| Next command | "As each DMA command completes, it triggers the DMA to load the next DMA command structure in the chain", found via NEXTCMD_ADDR. | 14.3 |
| Sense and CHAIN | "The sense command ignores the CHAIN bit, so that both pointers must be valid when the DMA comes to a sense command." | 14.3 |
| Sense line source | A GPMI read-and-compare (CHECKSTATUS) drives the peripheral sense line; "The sense flip-flop is only updated by CHECKSTATUS for the device that is executed." | 14.3 |
| WAIT4ENDCMD | "the DMA channel waits for the device to signal completion of a command by toggling the endcmd signal before proceeding to load and execute the next command structure. Then, if DECREMENT_SEMAPHORE is set, the semaphore is decremented after the end command is seen." | 14.3 |
| CHAIN | 1 if NEXT_COMMAND_ADDRESS points to another structure. "If a null pointer (0) is loaded into the NEXT_COMMAND_ADDRESS, it is not detected by the DMA hardware. Only the CHAIN bit indicates whether a valid list exists beyond the current structure." With CHAIN = 0 the state machine enters CHECK_WAIT "and effectively halts". | 14.3, 14.5.13 |
| IRQONCMPLT | "the last act of the DMA before loading the next command is to set the interrupt-status bit corresponding to the current channel. The sticky interrupt request bit in the DMA CSR remains set until cleared by the software." | 14.3 |
| NANDLOCK | "Once a NAND channel (from channel 0 to channel 3) succeeds in the arbiter with its NAND_LOCK bit set, then the arbiter ignores the other NAND channels until a command is completed in which the NAND_LOCK is not set." A channel goes locked "at the beginning of a command when the NAND_LOCK bit is set"; the last command of an atomic sequence has NANDLOCK clear, is still the only NAND command that can run, and "At the end, it drops from the atomic state within the arbiter." | 14.3 |
| NANDWAIT4READY | "The GPMI peripheral supplies a sample of the ready line from the NAND device. This ready value is used to hold off of a command with this bit set until the ready line is asserted to 1. Once the arbiter sees a command with a wait-for-ready set, it holds off that channel until ready is asserted." | 14.3 |
| HALTONTERMINATE | "allows GPMI to signal to the DMA engine that an error has occurred. If a command is stalled due to an error, a HOT signal is sent from the peripheral to the DMA engine and causes an IRQ after terminating the DMA descriptor being executed." Recommended: always set it; on an error IRQ (as opposed to IRQONCOMPLETE) software resets the channel, then reads the error from the peripheral. | 14.3 |
| Error IRQ | CHn_ERROR_IRQ is set with CHn_ERROR_STATUS = 0 (early termination from the device) or 1 (AHB bus error). Sticky, cleared by software, ORed with the cmdcmplt IRQ. | 14.5.3 |
| Terminate with HALTONTERMINATE = 1 | Channel enters HALT_AFTER_TERM; "A channel reset is required to exit this state". | 14.5.13 |
| Invalid GPMI BUFFER_MASK | "Invalid buffer mask values will cause the DMA descriptor command to be terminated." | 29.6.3 |

### 1.13 Semaphore, start, reset, freeze

| Topic | Manual statement | Section |
|---|---|---|
| Semaphore | "Each channel has an eight-bit counting semaphore that controls whether it is in the idle state. When the semaphore is non-zero, the channel is ready to run, process commands and perform DMA transfers. Whenever a command finishes its DMA transfer, it checks the DECREMENT_SEMAPHORE bit. If set, it decrements the counting semaphore. If the semaphore goes to 0 as a result, then the channel enters the idle state and remains there until the semaphore is incremented by the software." | 14.3 |
| Restart from idle | "When the semaphore goes to non-zero and the channel is in its idle state, then it uses the value in the APBH_CHn_NXTCMDAR register ... to fetch a pointer to the next command to process." NOTE: "This is a double indirect case. This method allows the software to append to a running command list under the protection of the counting semaphore." | 14.3 |
| First start | Software "writes the address of the first command into the APBH_CHn_NXTCMDAR register, and then writes 1 to the counting semaphore in APBH_CHn_SEMA. The DMA channel loads APBH_CHn_CURCMDAR register and then enters the normal state machine processing for the next command." This "causes the DMA to schedule the targeted channel for the DMA command structure load, just as if it had finished its previous command." | 14.3, 14.4 |
| Increment | "When the software writes a value to the counting semaphore, it is added to the semaphore count by hardware, protecting the case where both hardware and software are trying to change the semaphore on the same clock edge." | 14.3 |
| Stall wording in the register text | "DMA processing continues until the DMA attempts to decrement a semaphore that has already reached a value of zero. When the attempt is made, the DMA channel is stalled until software increments the semaphore count." (Differs slightly from 14.3, which stalls when the count reaches 0.) | 14.5.12 |
| CURCMDAR | "Software can examine the value of APBH_CHn_CURCMDAR at any time to determine the location of the command structure currently being processed." | 14.3 |
| Channel reset | RESET_CHANNEL bit takes the channel "through its reset state" and self-clears "after the channel resources are cleared". Which registers are cleared is not listed. | 14.5.4 |
| Freeze | FREEZE_CHANNEL: "direct input to the DMA channel arbiter. When frozen, the channel is denied access to the central DMA resources." | 14.5.4 |
| Soft reset / clock gate | SFTRST = 1 disables clocking and holds the block in reset; turning it on then off resets the block to default state. CLKGATE = 1 gates the clocks. Bring-up used in 17.4.1.2: `APBH_CTRL0_CLR(SFTRST); APBH_CTRL0_CLR(CLKGATE);`. Chapter 14 has no "Behavior During Reset" section (the SFTRST/CLKGATE polling sequence appears only in 17.5 and 29.5). | 14.5.1, 17.4.1.2 |
| Arbitration with CPU PIO | DMA is favoured over the AHB-to-APB bridge; the arbiter "inverts the priority, guaranteeing the ARM platform every fourth transfer on the APB". | 14.1 |

---

## 2. GPMI (chapter 29)

### 2.1 Register map (section 29.6, pp. 1466-1467)

"NOTE: All ATA or UDMA features are not supported for the chip."

| Offset | Name | Reset | SCT | Access (map) |
|---|---|---|---|---|
| 0x000 | GPMI_CTRL0 | 0xC000_0000 | yes | R/W |
| 0x010 | GPMI_COMPARE | 0x0000_0000 | no | R/W |
| 0x020 | GPMI_ECCCTRL | 0x0000_0000 | yes | R/W |
| 0x030 | GPMI_ECCCOUNT | 0x0000_0000 | no | R/W |
| 0x040 | GPMI_PAYLOAD | 0x0000_0000 | no | R/W |
| 0x050 | GPMI_AUXILIARY | 0x0000_0000 | no | R/W |
| 0x060 | GPMI_CTRL1 | 0x0004_0004 | yes | R/W |
| 0x070 | GPMI_TIMING0 | 0x0001_0203 | no | R/W |
| 0x080 | GPMI_TIMING1 | 0x0000_0000 | no | R/W |
| 0x090 | GPMI_TIMING2 | 0x0302_3336 | no | R/W |
| 0x0A0 | GPMI_DATA | 0x0000_0000 | no | R/W |
| 0x0B0 | GPMI_STAT | 0x0000_0005 | no | R |
| 0x0C0 | GPMI_DEBUG | 0x0000_0000 | no | R |
| 0x0D0 | GPMI_VERSION | 0x0501_0000 | no | R |
| 0x0E0 | GPMI_DEBUG2 | 0x0000_F100 | no | R/W |
| 0x0F0 | GPMI_DEBUG3 | 0x0000_0000 | no | R |
| 0x100 | GPMI_READ_DDR_DLL_CTRL | 0x0000_0038 | no | R/W |
| 0x110 | GPMI_WRITE_DDR_DLL_CTRL | 0x0000_0038 | no | R/W |
| 0x120 | GPMI_READ_DDR_DLL_STS | 0x0000_0000 | no | R |
| 0x130 | GPMI_WRITE_DDR_DLL_STS | 0x0000_0000 | no | R |

### 2.2 GPMI_CTRL0 (0x000, SCT, reset 0xC000_0000) - 29.6.1

| Bits | Field | Access | Reset | Meaning |
|---|---|---|---|---|
| 31 | SFTRST | RW | 1 | 0 = normal. 1 (default) = "the entire block is held in its reset state. This will not work if the CLKGATE bit is already set to '1'. CLKGATE must be cleared to '0' before issuing a soft reset. Also the GPMICLK must be running for this to work properly." |
| 30 | CLKGATE | RW | 1 | 0 = normal; 1 (default) gates all block-level clocks. |
| 29 | RUN | RW | 0 | "The GPMI is busy running a command whenever this bit is set to '1'. The GPMI is idle whenever this bit set to zero. This can be set to one by a CPU write. In addition, the DMA sets this bit each time a DMA command has finished its PIO transfer phase." IDLE = 0, BUSY = 1. |
| 28 | DEV_IRQ_EN | RW | 0 | "When set to '1' and ATA_IRQ pin is asserted, the GPMI_IRQ output will assert." |
| 27 | LOCK_CS | RW | 0 | ATA/NAND mode: 0 (DISABLED) = "Deassert chip select (CS) after RUN is complete"; 1 (ENABLED) = "Continue to assert chip select (CS) after RUN is complete". |
| 26 | UDMA | RW | 0 | 0 = ATA-PIO, 1 = ATA-Ultra DMA (ATA not supported on this chip). |
| 25:24 | COMMAND_MODE | RW | 0 | 0 WRITE; 1 READ; 2 READ_AND_COMPARE ("setting sense flop"); 3 WAIT_FOR_READY. |
| 23 | WORD_LENGTH | RW | 0 | 0 = Reserved, 1 = 8_BIT ("8-bit Data Bus mode"). "This bit should only be changed when RUN==0." Note the reset value 0 is the reserved encoding. |
| 22:20 | CS | RW | 0 | "Selects which chip select is active for this command." |
| 19:17 | ADDRESS | RW | 0 | "In NAND mode, use A0 for CLE and A1 for ALE." 0 NAND_DATA (read/write data bytes); 1 NAND_CLE (write command bytes); 2 NAND_ALE (write address bytes). |
| 16 | ADDRESS_INCREMENT | RW | 0 | "In NAND mode, the address will increment once, after the first cycle (going from CLE to ALE)." 0 DISABLED, 1 ENABLED. |
| 15:0 | XFER_COUNT | RW | 0 | "Number of bytes to transfer for this command. A value of zero will transfer 64K bytes." |

### 2.3 GPMI_COMPARE (0x010, reset 0) - 29.6.2

| Bits | Field | Meaning |
|---|---|---|
| 31:16 | MASK | "16-bit mask which is applied after the read data is XORed with the REFERENCE bit field." |
| 15:0 | REFERENCE | "16-bit value which is XORed with data read from the NAND device." |

"This register is used by the Read and Compare command." The manual does not spell out the pass/fail equation
beyond "XOR and MASK against an expected value" (14.3); a failed compare sets the channel's sense (29.6.13).

### 2.4 GPMI_ECCCTRL (0x020, SCT, reset 0) - 29.6.3

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:16 | HANDLE | 0 | "available to software to attach an identifier to a transaction in progress. This handle will be available from the ECC register space when the completion interrupt occurs." (BCH_STATUS0.HANDLE is only 12 bits, 31:20.) |
| 15 | RSVD2 | 0 | Always write zero. |
| 14:13 | ECC_CMD | 0 | 0 DECODE; 1 ENCODE; 2, 3 reserved. (Code examples use the names DECODE_8_BIT / ENCODE_8_BIT.) |
| 12 | ENABLE_ECC | 0 | 1 ENABLE = "Use integrated ECC for read and write transfers"; 0 DISABLE = "Integrated ECC remains in idle". |
| 11:9 | RSVD1 | 0 | Always write zero. |
| 8:0 | BUFFER_MASK | 0 | "The BCH error correction only allows two configurations of the buffer mask - software may either read just the first block on the flash page or the entire flash page. Write operations must be for the entire flash page. Invalid buffer mask values will cause the DMA descriptor command to be terminated." 0x100 BCH_AUXONLY = "transfer from only the auxiliary buffer (block 0 on flash)"; 0x1FF BCH_PAGE = "transfer to/from the entire page". |

### 2.5 GPMI_ECCCOUNT, PAYLOAD, AUXILIARY - 29.6.4 to 29.6.6

| Register | Bits | Field | Meaning |
|---|---|---|---|
| ECCCOUNT (0x030) | 31:16 | RSVD2 | Always write zero. |
| | 15:0 | COUNT | "Number of bytes to pass through ECC. This is the GPMI transfer count plus the syndrome count that will be inserted into the stream by the ECC. In DMA2ECC_MODE this count must match the GPMI_CTRL0_XFER_COUNT. A value of zero will transfer 64K words." |
| PAYLOAD (0x040) | 31:2 | ADDRESS | "Pointer to an array of one or more 512 byte payload buffers." Must be word aligned. |
| | 1:0 | RSVD0 | Always write zero. |
| AUXILIARY (0x050) | 31:2 | ADDRESS | "Pointer to ECC control structure and meta-data storage." Must be word aligned. |
| | 1:0 | RSVD0 | Always write zero. |

### 2.6 GPMI_CTRL1 (0x060, SCT, reset 0x0004_0004) - 29.6.7

| Bits | Field | Access | Reset | Meaning |
|---|---|---|---|---|
| 31 | DEV_CLK_STOP | RW | 0 | 1 stops the GPMI IO working clock. |
| 30 | SSYNC_CLK_STOP | RW | 0 | 1 stops the source-synchronous mode clock. |
| 29 | WRITE_CLK_STOP | RW | 0 | ONFI source-synchronous: host may stop CLK during data write. |
| 28 | TOGGLE_MODE | RW | 0 | Enable Samsung toggle mode. |
| 27 | GPMI_CLK_DIV2_EN | RW | 0 | 0 in asynchronous mode (device clock : gpmi clock = 1:1); 1 in source-synchronous or toggle mode (1:2). |
| 26 | UPDATE_CS | RW | 0 | Force the CS value onto the external chip select pin even when GPMI is idle. |
| 25 | SSYNCMODE | RW | 0 | 0 ASYNC, 1 SSYNC. |
| 24 | DECOUPLE_CS | RW | 0 | "Decouple Chip Select from DMA Channel. Setting this bit to 1 will allow a DMA channel to specify any value in the CTRL0_CS register field. Software can use one DMA channel to access all 8 Nand devices." |
| 23:22 | WRN_DLY_SEL | RW | 0 | WRN delay: 0 = 4-8 ns, 1 = 6-10 ns, 2 = 7-12 ns, 3 = no delay. |
| 21 | RSVD1 | - | 0 | Always write zero. |
| 20 | TIMEOUT_IRQ_EN | RW | 0 | "Setting this bit to '1' will enable timeout IRQ for transfers in ATA mode only, and for WAIT_FOR_READY commands in both ATA and Nand mode. The Device_Busy_Timeout value is used for this timeout." |
| 19 | GANGED_RDYBUSY | RW | 0 | 1 forces all NAND RDY_BUSY inputs to be sourced from RDY_BUSY0. |
| 18 | BCH_MODE | RW | 1 | "This bit must always be set to '1', since only the BCH unit is available in this design." |
| 17 | DLL_ENABLE | RW | 0 | Enable the GPMI DLL (needed above 30 MHz read strobe); wait 64 GPMI clock cycles for lock. |
| 16 | HALF_PERIOD | RW | 0 | Set if the GPMI clock period is greater than 16 ns. DLL_ENABLE must be 0 while changing. |
| 15:12 | RDN_DELAY | RW | 0 | Read-strobe sample delay: AD = RDN_DELAY x 0.125 x RP. DLL_ENABLE must be 0 while changing. |
| 11 | DMA2ECC_MODE | RW | 0 | "mainly for testing HWECC without involving the Nand device. Setting this bit will cause DMA write data to redirected to HWECC module (instead of Nand Device) for encoding or decoding." |
| 10 | DEV_IRQ | RW, write 0 to clear | 0 | "This bit is set when an Interrupt is received from the ATA device. Write 0 to clear." |
| 9 | TIMEOUT_IRQ | RW, write 0 to clear | 0 | "This bit is set when a timeout occurs using the Device_Busy_Timeout value. Write 0 to clear." |
| 8 | BURST_EN | RW | 0 | 1 = each DMA request generates a 4-transfer burst on the APB bus. |
| 7 | ABORT_WAIT_REQUEST | RW, hardware-cleared | 0 | "Request to abort 'wait for ready' command on channel indicated by ABORT_WAIT_FOR_READY_CHANNEL. Hardware will clear this bit when abort is done." |
| 6:4 | ABORT_WAIT_FOR_READY_CHANNEL | RW | 0 | Channel whose wait-for-ready is aborted. |
| 3 | DEV_RESET | RW | 0 | 0 ENABLED = NANDF_WP_B pin held low (asserted); 1 DISABLED = held high (de-asserted). |
| 2 | ATA_IRQRDY_POLARITY | RW | 1 | NAND mode: 0 = RDY_BUSY[1:0] are ready when low; 1 = ready when high, busy when low. "NAND_RDY_BUSY[3:2] are not affected by this bit." |
| 1 | CAMERA_MODE | RW | 0 | UDMA interface becomes a camera interface (not applicable). |
| 0 | GPMI_MODE | RW | 0 | 0 NAND mode, 1 ATA mode. |

### 2.7 GPMI_TIMING0/1/2 - 29.6.8 to 29.6.10

| Register | Bits | Field | Reset | Meaning |
|---|---|---|---|---|
| TIMING0 (0x070) | 31:24 | RSVD1 | 0 | Always write zero. |
| | 23:16 | ADDRESS_SETUP | 0x01 | GPMICLK cycles CE/ADDR are active before a strobe. "A value of zero is interpreted as 0." |
| | 15:8 | DATA_HOLD | 0x02 | Data hold / strobe de-asserted time in GPMICLK cycles. 0 is interpreted as 256. |
| | 7:0 | DATA_SETUP | 0x03 | Data setup / strobe asserted time in GPMICLK cycles. 0 is interpreted as 256. |
| TIMING1 (0x080) | 31:16 | DEVICE_BUSY_TIMEOUT | 0 | "Timeout waiting for NAND Ready/Busy or ATA IRQ. Used in WAIT_FOR_READY mode. This value is the number of GPMI_CLK cycles multiplied by 4096." |
| | 15:0 | RSVD1 | 0 | Always write zero. |
| TIMING2 (0x090) | 31:27 | RSVD1 | 0 | Always write zero. |
| | 26:24 | READ_LATENCY | 3 | DDR read latency: 0..5 = latency 0..5; others = 3. |
| | 23:21 | RSVD0 | 0 | Always write zero. |
| | 20:16 | CE_DELAY | 2 | Delay from CEn assert to W/Rn edge; 0 is interpreted as 32. |
| | 15:12 | PREAMBLE_DELAY | 3 | Pre-amble delay in GPMICLK cycles; 0 = 16. |
| | 11:8 | POSTAMBLE_DELAY | 3 | Post-amble delay; 0 = 16. |
| | 7:4 | CMDADD_PAUSE | 3 | Command/address pause to resume; 0 = 16. |
| | 3:0 | DATA_PAUSE | 6 | Data pause to resume; 0 = 16. |

### 2.8 GPMI_DATA (0x0A0) - 29.6.11

| Bits | Field | Meaning |
|---|---|---|
| 31:0 | DATA | "used by the DMA to read or write data to or from the ATA/NAND control state machine." "In 8-bit mode, one, two, three or four bytes can be accessed to send the same number of bus cycles." |

### 2.9 GPMI_STAT (0x0B0, read-only, reset 0x0000_0005) - 29.6.12

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:24 | READY_BUSY | 0 | "Read-only view of NAND Ready_Busy Input pins." |
| 23:16 | RDY_TIMEOUT | 0 | "When any bit is set to '1' in this field, it indicates that a time out has occurred while waiting for the ready state of the requested NAND device. Multiple bits may be set simultaneously." DECOUPLE_CS = 0: bit n is the NAND on chip_select[n]. DECOUPLE_CS = 1: bit n is DMA channel n ("if DMA channel 6 sends a WAIT_FOR_READY command for NAND Device 2, and a timeout occured on READY_BUSY2, then READY_TIMEOUT[6] will be set instead of READY_TIMEOUT[2]"). |
| 15:8 | DEV7_ERROR..DEV0_ERROR (bit 8+n) | 0 | "DMA channel n (Timeout or compare failure, depending on COMMAND_MODE)." 1 = an error has occurred on the device accessed by DMA channel n. |
| 7:5 | RSVD1 | 0 | - |
| 4 | ATA_IRQ | 0 | Status of the ATA_IRQ input pin. |
| 3 | INVALID_BUFFER_MASK | 0 | 1 = ECC buffer mask is invalid. |
| 2 | FIFO_EMPTY | 1 | 1 = FIFO is empty. |
| 1 | FIFO_FULL | 0 | 1 = FIFO is full. |
| 0 | PRESENT | 1 | 1 = GPMI is present in this product. |

How RDY_TIMEOUT and DEVn_ERROR are cleared is not stated.

### 2.10 GPMI_DEBUG, VERSION, DEBUG2, DEBUG3 - 29.6.13 to 29.6.16

| Register | Bits | Field | Reset | Meaning |
|---|---|---|---|---|
| DEBUG (0x0C0, RO) | 31:24 | WAIT_FOR_READY_END | 0 | "Read Only view of the Wait_For_Ready End toggle signals to DMA. One per channel". |
| | 23:16 | DMA_SENSE | 0 | "Read-only view of sense state of the 8 DMA channels. A value of '1' in any bit position indicates that a read and compare command failed or a timeout occured for the corresponding channel." |
| | 15:8 | DMAREQ | 0 | DMA request line per channel; "A toggle on any bit position indicates a DMA request". |
| | 7:0 | CMD_END | 0 | "Read Only view of the Command End toggle signals to DMA. One per channel". |
| VERSION (0x0D0, RO) | 31:24 | MAJOR | 0x05 | Fixed read-only. |
| | 23:16 | MINOR | 0x01 | Fixed read-only. |
| | 15:0 | STEP | 0x0000 | Fixed read-only. |
| DEBUG2 (0x0E0) | 31:28 | RSVD1 | 0 | Always write zero. |
| | 27:24 | UDMA_STATE | 0 | UDMA state machine (USM_IDLE = 0 ... USM_RTERM = 0xF). |
| | 23 | BUSY | 0 | "When asserted the GPMI is busy. Undefined results may occur if any registers are written when BUSY is asserted." |
| | 22:20 | PIN_STATE | 0 | 0 PSM_IDLE, 1 PSM_BYTCNT, 2 PSM_ADDR, 3 PSM_STALL, 4 PSM_STROBE, 5 PSM_ATARDY, 6 PSM_DHOLD, 7 PSM_DONE. |
| | 19:16 | MAIN_STATE | 0 | 0 MSM_IDLE, 1 MSM_BYTCNT, 2 MSM_WAITFE, 3 MSM_WAITFR, 4 MSM_DMAREQ, 5 MSM_DMAACK, 6 MSM_WAITFF, 7 MSM_LDFIFO, 8 MSM_LDDMAR, 9 MSM_RDCMP, 0xA MSM_DONE. |
| | 15:12 | SYND2GPMI_BE | 0xF | Data byte enable input from BCH. |
| | 11 | GPMI2SYND_VALID | 0 | Data handshake output to BCH. |
| | 10 | GPMI2SYND_READY | 0 | Data handshake output to BCH. |
| | 9 | SYND2GPMI_VALID | 0 | Data handshake input from BCH. |
| | 8 | SYND2GPMI_READY | 1 | Data handshake input from BCH. |
| | 7 | VIEW_DELAYED_RDN | 0 | 1 = drive the delayed RE_B onto the CLE pin (debug). The only field described as settable. |
| | 6 | UPDATE_WINDOW | 0 | 1 = DLL is busy generating the required delay. |
| | 5:0 | RDN_TAP | 0 | DLL tap calculated by the DLL controller. |
| DEBUG3 (0x0F0, RO) | 31:16 | APB_WORD_CNTR | 0 | Bytes remaining to be transferred on the APB bus. |
| | 15:0 | DEV_WORD_CNTR | 0 | Bytes remaining to be transferred on the ATA/NAND bus. |

### 2.11 DDR DLL registers - 29.6.17 to 29.6.20

READ_DDR_DLL_CTRL (0x100) and WRITE_DDR_DLL_CTRL (0x110) have identical layouts; reset 0x0000_0038.

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:28 | REF_UPDATE_INT | 0 | DLL control loop update interval = (2 + REF_UPDATE_INT) x GPMICLK. |
| 27:20 | SLV_UPDATE_INT | 0 | Slave delay-line update interval; 0 = 256 GPMICLK cycles (default). |
| 19:18 | RSVD1 | 0 | Reserved. |
| 17:10 | SLV_OVERRIDE_VAL | 0 | With SLV_OVERRIDE = 1, selects 1 of 256 physical taps manually. |
| 9 | SLV_OVERRIDE | 0 | 1 = manual override of the slave delay chain; does not require ENABLE. |
| 8 | REFCLK_ON | 0 | 1 turns on the reference clock. |
| 7 | GATE_UPDATE | 0 | 1 forces the slave delay line not to update. |
| 6:3 | SLV_DLY_TARGET | 7 | Delay target in 1/16th increments of a GPMICLK half-period. |
| 2 | SLV_FORCE_UPD | 0 | 1 forces the slave delay line to update immediately (edge triggered). |
| 1 | RESET | 0 | 1 forces a DLL reset (edge sensitive). |
| 0 | ENABLE | 0 | 1 enables the DLL and delay chain; 0 bypasses the DLL. |

READ_DDR_DLL_STS (0x120) and WRITE_DDR_DLL_STS (0x130), read-only, reset 0, identical layouts.

| Bits | Field | Meaning |
|---|---|---|
| 31:25 | RSVD1 | Reserved. |
| 24:17 | REF_SEL | Reference delay line select status. |
| 16 | REF_LOCK | Reference DLL lock status. |
| 15:9 | RSVD0 | Reserved. |
| 8:1 | SLV_SEL | Slave delay line select status. |
| 0 | SLV_LOCK | Slave delay-line lock status. |

### 2.12 GPMI behaviour

| Topic | Manual statement | Section |
|---|---|---|
| Chip selects | "up to four NAND flash chip selects", "ganged ready/busy pins"; pins NAND_CE0_B..NAND_CE3_B and a single NAND_READY (pad NANDF_RB0). | 29.1, 29.2, 29.4.1 |
| CS to channel mapping | One-to-one: "DMA channel 'n' accesses only NAND attached to chip select 'n'". Decoupled: a channel writes its chip select in GPMI_CTRL0[CS] with GPMI_CTRL1[DECOUPLE_CS] = 1; "useful if software chooses to use only one DMA channel to access all the attached NAND devices". | 29.4.1 |
| One device at a time | "Since they share a data bus and control lines, the GPMI can only actively communicate with a single NAND at a time." | 29.4.1 |
| RUN | Set by a CPU write, or by the DMA "each time a DMA command has finished its PIO transfer phase"; 1 while a command runs, 0 when idle. | 29.6.1 |
| LOCK_CS | CS stays asserted after RUN completes when 1, is deasserted when 0. | 29.6.1 |
| Command/address/data cycles | ADDRESS selects NAND_DATA (0), NAND_CLE (1), NAND_ALE (2); with ADDRESS_INCREMENT = 1 the address increments once after the first cycle, CLE to ALE. Example: COMMAND_MODE WRITE, ADDRESS NAND_CLE, ADDRESS_INCREMENT 1, XFER_COUNT 1+5 sends one command byte then five address bytes from the DMA_READ buffer. | 29.6.1, 17.4.2.1 |
| Data/register read/write | "The GPMI can be programmed to read or write multiple cycles to the NAND address, command or data registers." | 29.4 |
| Wait for ready | "The GPMI's Wait-for-Ready mode can monitor the ready/busy signal of a single NAND flash and signal the DMA when the device has become ready. It also has a time-out counter and can indicate to the DMA that a time-out error has occurred. The DMAs can conditionally branch to a different descriptor in the case of an error." | 29.4 |
| Timeout value | TIMING1.DEVICE_BUSY_TIMEOUT x 4096 GPMI_CLK cycles. Reset value 0; the meaning of 0 is not stated. | 29.6.9 |
| Timeout reporting | STAT.RDY_TIMEOUT[n], STAT.DEVn_ERROR, DEBUG.DMA_SENSE[n]; CTRL1.TIMEOUT_IRQ set ("Write 0 to clear"), raised as an interrupt when TIMEOUT_IRQ_EN = 1. IRQ 48 is "GPMI operation timeout error interrupt". | 29.6.7, 29.6.12, 29.6.13, Table 3-1 |
| DEV_IRQ | Set "when an Interrupt is received from the ATA device. Write 0 to clear." DEV_IRQ_EN gates ATA_IRQ pin to GPMI_IRQ. ATA is not supported on this chip. | 29.6.1, 29.6.7 |
| Check status | "The Read-and-Compare mode allows the GPMI to check NAND status against a reference. If an error is found, the GPMI can instruct the DMA to branch to an alternate descriptor". Read data XOR REFERENCE, then MASK. | 29.4, 29.6.2 |
| Abort wait | Set ABORT_WAIT_FOR_READY_CHANNEL, then ABORT_WAIT_REQUEST; hardware clears the request when done. | 29.6.7 |
| ECC engagement | ECCCTRL.ENABLE_ECC = 1 with ECC_CMD = ENCODE (1) or DECODE (0) and BUFFER_MASK = 0x1FF (page) or 0x100 (block 0 only; reads only). "Setting the ECC_ENABLE bit redirects the data flow within the GPMI so that read data flows to the BCH engine instead of flowing to the GPMI's DMA channel." | 29.6.3, 17.4.2.1 |
| ECC writes | "When BCH ECC is enable, parity information is inserted on-the-fly during writes to 8-bit NAND devices. The BCH will supply payload and parity to the GPMI to write to the NAND." | 29.4.4 |
| ECC reads | "the GPMI reads the NAND device and redirects the data and parity to the BCH module for ECC processing." | 29.4.4 |
| PIO write order | "access to these registers must be written in progressive register order. Thus, to write to the GPMI_ECCCOUNT register, write first (in order) to registers GPMI_CTRL0, GPMI_COMPARE, and GPMI_ECCCTRL before writing to GPMI_ECCCOUNT. These additional register writes need to be accounted for in the CMDWORDS field". | 29.4.4 |
| Buffers | PAYLOAD = data buffers, AUXILIARY = metadata plus status (and optional syndromes). Both "need to be word-aligned for proper ECC operation. If those pointers are non-word-aligned, then the BCH engine will not operate properly and could possibly corrupt system memory". | 29.4.4, 17.2.4 |
| Transfer counts with ECC | Write: descriptor is NO_DMA_XFER, CTRL0.XFER_COUNT = 0 ("the total amount DMA transferred to GPMI via DMA (0)!"), ECCCOUNT = page size incl. spare (4096+218). Read: NO_DMA_XFER, CTRL0.XFER_COUNT = 4096+218, ECCCOUNT = 4096+218. | 17.4.1.1, 17.4.2.1 |
| Reset | "A soft reset (SFTRST) can take multiple clock periods to complete, so do NOT set CLKGATE when setting SFTRST. The reset process gates the clocks automatically." | 29.5 |
| Bring-up | `GPMI_CTRL0_CLR(SFTRST); GPMI_CTRL0_CLR(CLKGATE); GPMI_CTRL1_SET(DEV_RESET \| BCH_MODE);` | 17.4.1.2 |

---

## 3. BCH (chapter 17)

### 3.1 Register map (section 17.6, pp. 768-772)

Every register in the BCH map is listed with SET/CLR/TOG aliases, including the read-only ones.

| Offset | Name | Reset | SCT | Access (map) |
|---|---|---|---|---|
| 0x000 | BCH_CTRL | 0xC000_0000 | yes | R/W |
| 0x010 | BCH_STATUS0 | 0x0000_0010 | yes | R |
| 0x020 | BCH_MODE | 0x0000_0000 | yes | R/W |
| 0x030 | BCH_ENCODEPTR | 0x0000_0000 | yes | R/W |
| 0x040 | BCH_DATAPTR | 0x0000_0000 | yes | R/W |
| 0x050 | BCH_METAPTR | 0x0000_0000 | yes | R/W |
| 0x060 | (nothing listed) | - | - | - |
| 0x070 | BCH_LAYOUTSELECT | 0xE4E4_E4E4 | yes | R/W |
| 0x080 | BCH_FLASH0LAYOUT0 | 0x070A_4080 | yes | R/W |
| 0x090 | BCH_FLASH0LAYOUT1 | 0x10DA_4080 | yes | R/W |
| 0x0A0 | BCH_FLASH1LAYOUT0 | 0x070A_4080 | yes | R/W |
| 0x0B0 | BCH_FLASH1LAYOUT1 | 0x10DA_4080 | yes | R/W |
| 0x0C0 | BCH_FLASH2LAYOUT0 | 0x070A_4080 | yes | R/W |
| 0x0D0 | BCH_FLASH2LAYOUT1 | 0x10DA_4080 | yes | R/W |
| 0x0E0 | BCH_FLASH3LAYOUT0 | 0x070A_4080 | yes | R/W |
| 0x0F0 | BCH_FLASH3LAYOUT1 | 0x10DA_4080 | yes | R/W |
| 0x100 | BCH_DEBUG0 | 0x0000_0000 | yes | R/W |
| 0x110 | BCH_DBGKESREAD | 0x0000_0000 | yes | R |
| 0x120 | BCH_DBGCSFEREAD | 0x0000_0000 | yes | R |
| 0x130 | BCH_DBGSYNDGENREAD | 0x0000_0000 | yes | R |
| 0x140 | BCH_DBGAHBMREAD | 0x0000_0000 | yes | R |
| 0x150 | BCH_BLOCKNAME | 0x2048_4342 | yes | R |
| 0x160 | BCH_VERSION | 0x0100_0000 | yes | R |

Not present in this revision's map: BCH_STATUS1 and BCH_DEBUG1. The prose still refers to "BCH_STATUS0/1"
(17.4.2.2, 17.4.3, BCH_CTRL.COMPLETE_IRQ) and to a "BLOCKVERSION register" (17.6.21).

### 3.2 BCH_CTRL (0x000, reset 0xC000_0000) - 17.6.1

| Bits | Field | Access | Reset | Meaning |
|---|---|---|---|---|
| 31 | SFTRST | RW | 1 | 0 RUN, 1 RESET. "Set this bit to one (default) to disable clocking with the BCH and hold it in its reset (lowest power) state. This bit can be turned on and then off to reset the BCH block to its default state. This bit resets all state machines except for the AHB master state machine". |
| 30 | CLKGATE | RW | 1 | 0 RUN, 1 NO_CLKS (clocks gated). |
| 29:23 | RSVD5 | - | 0 | Reserved. |
| 22 | DEBUGSYNDROME | RW | 0 | Debug only. "Enable write of computed syndromes to memory on BCH decode operations. Computed syndromes will be written to the auxiliary buffer after the status block. Syndromes will be written as padded 16-bit values." |
| 21:20 | RSVD4 | - | 0 | Reserved. |
| 19:18 | M2M_LAYOUT | RW | 0 | Flash page format (layout index) for memory-to-memory operations. |
| 17 | M2M_ENCODE | RW | 0 | Encode (1) or decode (0) for memory-to-memory operations. |
| 16 | M2M_ENABLE | RW | 0 | "WRITING THIS BIT INITIATES A MEMORY-TO-MEMORY OPERATION. The BCH module must be inactive (not processing data from the GPMI) when this bit is set." ENCODEPTR, DATAPTR, METAPTR, M2M_ENCODE and M2M_LAYOUT must be programmed first. |
| 15:11 | RSVD3 | - | 0 | Reserved. |
| 10 | DEBUG_STALL_IRQ_EN | RW | 0 | 1 = interrupt on debug stall mode enabled; "raised on every block". |
| 9 | RSVD2 | - | 0 | Reserved. |
| 8 | COMPLETE_IRQ_EN | RW | 0 | "1 = interrupt on completion of correction is enabled." |
| 7:4 | RSVD1 | - | 0 | Reserved. |
| 3 | BM_ERROR_IRQ | status, clear via CLR address | 0 | "AHB Bus interface Error Interrupt Status. Write a one to the SCT clear address to clear the interrupt status bit." No enable bit is defined for it. |
| 2 | DEBUG_STALL_IRQ | status, clear via CLR address | 0 | "DEBUG STALL Interrupt Status. Write a one to the SCT clear address to clear". |
| 1 | RSVD0 | - | 0 | Reserved. |
| 0 | COMPLETE_IRQ | status, clear via CLR address | 0 | "This bit indicates the state of the external interrupt line. Write a one to the SCT clear address to clear the interrupt status bit. NOTE: subsequent ECC completions will be held off as long as this bit is set. Be sure to read the data from BCH_STATUS0,1 before clearing this interrupt bit." |

### 3.3 BCH_STATUS0 (0x010, read-only, reset 0x0000_0010) - 17.6.2

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:20 | HANDLE | 0 | "Software supplies a 12 bit handle for this transfer as part of the GPMI DMA PIO operation that started the transaction. That handle passes down the pipeline and ends up here at the time the BCH interrupt is signaled." |
| 19:16 | COMPLETED_CE | 0 | "the chip enable number corresponding to the NAND device from which this data came". |
| 15:8 | STATUS_BLK0 | 0 | "Count of symbols in error during processing of first block of flash (metadata block). The number of errors reported will be in the range of 0 to the ECC correction level for block 0." 0x00 ZERO (no errors); 0x01.. ERRORn; 0xFE UNCORRECTABLE; 0xFF ERASED ("Page is erased"). |
| 7:5 | RSVD1 | 0 | Reserved. |
| 4 | ALLONES | 1 | "1 = All data bits of this transaction are ONE." |
| 3 | CORRECTED | 0 | "1 = At least one correctable error encountered during last processing cycle." |
| 2 | UNCORRECTABLE | 0 | "1 = Uncorrectable error encountered during last processing cycle." |
| 1:0 | RSVD0 | 0 | Reserved. |

### 3.4 BCH_MODE (0x020, reset 0) - 17.6.3

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:8 | RSVD | 0 | Reserved. |
| 7:0 | ERASE_THRESHOLD | 0 | "This value indicates the maximum number of zero bits on a flash page for it to be considered erased. For SLC NAND devices, this value should be programmed to 0 (meaning that the entire page should consist of bytes of 0xFF. For MLC NAND devices, bit errors may occur on reads (even on blank pages), so this threshold can be used to tune the erased page checking algorithm." |

This revision has the erased-page threshold. The description counts zero bits "on a flash page"; whether the
hardware counts per block or per page, and what is written to the data buffer for a below-threshold block, is not
stated.

### 3.5 BCH_ENCODEPTR, DATAPTR, METAPTR - 17.6.4 to 17.6.6

| Register | Bits | Field | Meaning |
|---|---|---|---|
| ENCODEPTR (0x030) | 31:0 | ADDR | Memory-to-memory encode buffer: "the source for decode operations and the destination for encode operations". 4-byte aligned. |
| DATAPTR (0x040) | 31:0 | ADDR | Data buffer: "the source for encode operations and the destination for decode operations". 4-byte aligned. |
| METAPTR (0x050) | 31:0 | ADDR | Metadata buffer: source for encode, destination for decode. 4-byte aligned. |

All three are used only for memory-to-memory operations and must be programmed before writing M2M_ENABLE.

### 3.6 BCH_LAYOUTSELECT (0x070, reset 0xE4E4_E4E4) - 17.6.7

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 2n+1:2n, n = 0..15 | CSn_SELECT | n mod 4 | "Selects which layout is used for chip select n." Reset maps CS0..3 to layouts 0..3, repeating for CS4..15. |

"When the BCH engine receives a request to process a data block from the GPMI interface, it will use this
register to map the incoming chip select to one of the four possible flash layout registers".

### 3.7 BCH_FLASHnLAYOUT0 (0x080 + n*0x20, n = 0..3, reset 0x070A_4080) - 17.6.8, .10, .12, .14

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:24 | NBLOCKS | 7 | "Number of subsequent blocks on the flash page (excluding the data0 block). A value of 0 indicates that only the DATA0 block is present and a value of 8 indicates that 8 subsequent blocks are present for a total of 9 blocks on the flash (including the DATA0 block). Any values from 0 to 255 are supported by the hardware." |
| 23:16 | META_SIZE | 0x0A | Metadata size in bytes, 0-255; 0 = no metadata. "Metadata is stored before the associated data in block 0. If the DATA0_SIZE field is programmed to a zero, then metadata effectively be stored with its own parity. When both the metadata and data0 fields are programmed with non-zero values, the first block will contain both portions of data and will be covered by a single parity block." |
| 15:11 | ECC0 | 8 (ECC16) | ECC level for the first block (metadata + DATA0). Encoding: value v = ECC level 2v; 0x0 NONE, 0x1 ECC2, 0x2 ECC4, ... 0x14 ECC40. |
| 10 | GF13_0_GF14_1 | 0 | "Select GF13 or GF14: 0-GF13; 1-GF14". |
| 9:0 | DATA0_SIZE | 0x080 | "size of the data 0 block (in DWORDS / four bytes)". 0 = first block contains only metadata. Reset = 512 bytes. |

### 3.8 BCH_FLASHnLAYOUT1 (0x090 + n*0x20, n = 0..3, reset 0x10DA_4080) - 17.6.9, .11, .13, .15

| Bits | Field | Reset | Meaning |
|---|---|---|---|
| 31:16 | PAGE_SIZE | 0x10DA (4314) | "total size of the flash page (in bytes). This should be set to the page size including spare area." |
| 15:11 | ECCN | 8 (ECC16) | ECC level for blocks 1..n (data only). Same encoding as ECC0. |
| 10 | GF13_0_GF14_1 | 0 | 0 = GF13, 1 = GF14. |
| 9:0 | DATAN_SIZE | 0x080 | Size of subsequent data blocks "in DWORDS / four bytes". Need not match block 0. Reset = 512 bytes. |

The four layout pairs have identical field layouts and identical reset values (checked in the diagrams).

### 3.9 BCH_DEBUG0 (0x100, reset 0) - 17.6.16

| Bits | Field | Meaning |
|---|---|---|
| 31:25 | RSVD1 | Reserved. |
| 24:16 | KES_DEBUG_SYNDROME_SYMBOL | 9-bit value shifted into the KES syndrome register array when KES_DEBUG_SHIFT_SYND toggles. |
| 15 | KES_DEBUG_SHIFT_SYND | Toggle to shift the symbol in. |
| 14 | KES_DEBUG_PAYLOAD_FLAG | Stand-alone debug: input payload flag (DATA / AUX). |
| 13 | KES_DEBUG_MODE4K | Stand-alone debug: input mode (4K / 2K pages). |
| 12 | KES_DEBUG_KICK | Toggle to start the KES FSM as if kicked by the bus master. |
| 11 | KES_STANDALONE | 1 suppresses KES_BM_DONE / CF_BM_DONE to the bus master. |
| 10 | KES_DEBUG_STEP | Toggle to step past the stall state. |
| 9 | KES_DEBUG_STALL | 1 = KES FSM stalls after each block's key equations are solved. |
| 8 | BM_KES_TEST_BYPASS | 1 = point all synd_gen writes to a dummy area at the end of the auxiliary block. |
| 7:6 | RSVD0 | Reserved. |
| 5:0 | DEBUG_REG_SELECT | Selects the internal register view of the KES or Chien search engine. |

### 3.10 Debug read, name and version registers - 17.6.17 to 17.6.22

| Register | Bits | Field | Reset | Meaning |
|---|---|---|---|---|
| DBGKESREAD (0x110, RO) | 31:0 | VALUES | 0 | "This register will return the ROM BIST CRC value after a BIST test." |
| DBGCSFEREAD (0x120, RO) | 31:0 | VALUES | 0 | Reserved. |
| DBGSYNDGENREAD (0x130, RO) | 31:0 | VALUES | 0 | Reserved. |
| DBGAHBMREAD (0x140, RO) | 31:0 | VALUES | 0 | Reserved. |
| BLOCKNAME (0x150, RO) | 31:0 | NAME | 0x2048_4342 | "Should be the ASCII characters BCH (0x20, H, C, B)." Readable as a string, "zero termination coming from the first byte of the BLOCKVERSION register". |
| VERSION (0x160, RO) | 31:24 | MAJOR | 0x01 | Fixed read-only. |
| | 23:16 | MINOR | 0x00 | Fixed read-only. |
| | 15:0 | STEP | 0x0000 | Fixed read-only. |

Block version value: 0x0100_0000 (major 1, minor 0, step 0).

### 3.11 Code and page layout

| Topic | Manual statement | Section |
|---|---|---|
| Capability | Corrects "from 2 to 40 single bit errors within a block of data no larger than about 1900 bytes (512 bytes or 1024 bytes are typical)". Decode level "MUST be programmed to the same correction level as was used during the encode phase." | 17.1 |
| Field | "performed over GF(2^13 = 8192) or GF(2^14 = 16384)"; systematic encoding, parity appended to the block. | 17.1 |
| Parity size | "The BCH encode process creates t*13 (or t*14)-bit parity symbols for each data block ... The parity symbols are written to the flash device after the corresponding data block, and together these are collectively called the codeword." "the size of the parity will be 13 (or 14 for GF(2^14))*ECC level bits -- so for ECC8, 13 (or 14) bytes are required (per block)." | 17.1, 17.2.3 |
| ECC0 | "ECC0 is supported as a pass-through, non-correcting mode." | 17.2.1 |
| Block size | "Data block sizes must be a multiple of 4 bytes and be aligned in system memory." | 17.2.1 |
| Metadata | 0 to 255 bytes; "written at the beginning of the flash page"; either its own ECC block (DATA0_SIZE = 0) or combined with the first data block. | 17.2.1, 17.2.2 |
| Partial page | "The BCH does not support a partial page write". "Flash read operations can read the entire page or the first block on the page." | 17.2.1 |
| Layout selection | Four layout register pairs; "it selects one of the layouts by using the chip select as an index into the BCH_LAYOUTSELECT register". | 17.2.2 |
| On-flash order (Fig. 17-3) | meta, d0, parity0, d1, parity1, ... dn, parityn. Three variants: separate ECC over metadata (block 0 = 10 B meta only, ECC4; blocks 512 B, ECC14); combined unbalanced (block 0 = 10 B meta + 512 B = 522 B); combined balanced (block 0 = 32 B meta + 484 B = 516 B, others 516 B). | 17.2.2 |
| Layout parameters | DATA0_SIZE (excludes parity and metadata, multiple of 4 bytes), ECC0 (first block = data0 + metadata), META_SIZE, NBLOCKS (blocks following DATA0), DATAN_SIZE (multiple of 4 bytes), ECCN, GF0/GFN, PAGE_SIZE ("includes the spare area and is typically 4096+128, 4096+218, or 2048+64 bytes"). | 17.2.2 |
| Example 1 (GF13) | 4K+218, 10 B metadata separate: PAGE_SIZE 0x10DA, META_SIZE 0x0A, DATA0_SIZE 0, ECC0 16, DATAN_SIZE 512 ("in register interface, assigned as 0x80"), ECCN 14, NBLOCKS 8. | 17.2.3.1, Table 17-1 |
| Example 2 (mixed GF) | 4K+128, 10 B metadata separate, 1024 B blocks: PAGE_SIZE 0x1080, META_SIZE 0x0A, DATA0_SIZE 0, ECC0 2, GF0 GF(2^13), DATAN_SIZE 0x100, ECCN 16, GFN GF(2^14), NBLOCKS 4. | 17.2.3.2, Table 17-2 |
| Unused spare | "there will be additional unused spare bits, with the BCH will pad out with zeros" (sic). | 17.2.3.2 |
| Parity bit packing | **Not specified.** The manual gives the parity length in bits per block (13t or 14t) and the order on flash, but does not say whether blocks are bit-contiguous or byte-aligned, nor the bit order within a byte. The examples budget spare area in bits, which implies no per-block byte padding, but the manual does not state it. | 17.2.2, 17.2.3 |

### 3.12 Memory buffers and the auxiliary/status format (17.2.4, Fig. 17-4, Fig. 17-5, Table 17-3)

| Topic | Manual statement |
|---|---|
| Contiguity | "While the data on the flash is interleaved with parity symbols, the BCH assumes that the data buffers in memory are contiguous." |
| Payload | "data will be written to the address specified in the GPMI_PAYLOAD register" - consecutive data blocks (Payload A, B, C, D ...). |
| Auxiliary | "Metadata read from the flash will be stored to the location pointed to by the GPMI_AUXILIARY register". |
| Status location | "the BCH also writes individual block correction status to the auxiliary pointer at the word-aligned address following the end of the metadata." "The metadata area will be padded with 0's until the next word boundary and the status for blocks 0-3 will be written to the next word. The status for subsequent blocks will then be written to the buffer." |
| Status size | "Status bytes are allocated based on the NBLOCKS programmed into the flash format register. The number of status bytes will be computed by the NBLOCKS+1. The status area will be padded with zeros to the next word boundary." |
| Status byte order (Fig. 17-5) | One byte per block; within each 32-bit word, byte 0 = lowest-numbered block: word 0 = {Block 3, Block 2, Block 1, Block 0}, word 1 = {Block 7 .. Block 4}, word 2 = {0, 0, 0, Block 8}. |
| Block 0 status | "The status for the first block (metadata block) is also stored in the STATUS_BLK0 register in the BCH_STATUS register." |
| Syndromes | Optional (CTRL.DEBUGSYNDROME): after the status block; "2*t 13 (or 14)-bit symbols written as 16-bit half word". |
| Sizing example | Read example uses a 412-byte auxiliary buffer for 65 bytes of metadata, 8 blocks (comment: "aux area + parity and syndrome bytes for both data and aux blocks"). |

Status byte values (Table 17-3):

| Code | Meaning |
|---|---|
| 0x00 | No errors found |
| 0x01-0x28 | Number of errors corrected (1 to 40) |
| 0xFE | Block is uncorrectable |
| 0xFF | Block is erased |

17.4.2.2 repeats these for STATUS0 but with stale wording: "a 4-bit field", "A value of 1 to 20 inclusive
indicates that many correctable errors were found and fixed", and "All other values are disallowed by the
hardware design." The register definition (8-bit STATUS_BLK0, range "0 to the ECC correction level for block 0")
and Table 17-3 (0x01-0x28) are the consistent pair.

Erased detection (17.4.2.2): "As the BCH decoder reads the data and parity blocks, it records a special
condition, i.e., that all of the bits of a payload data block or metadata block are one, including any associated
parity bytes. The all-ones case for both parity and data indicates an erased block in the NAND device."

### 3.13 Encode flow (NAND write) - 17.2, 17.4, 17.4.1

| Step | Manual statement |
|---|---|
| Setup | Clear SFTRST and CLKGATE in BCH_CTRL, program the layout registers and BCH_LAYOUTSELECT. |
| Trigger | "The bulk of the programming is actually applied to the GPMI through PIO operations embedded in DMA command structures." PAYLOAD and AUXILIARY "are located in the GPMI PIO data space and are communicated to the BCH hardware at the beginning of the transfer". |
| Data path | "The DMA need only program the GPMI control registers ... since the BCH will handle all data operations using its AXI bus interface. The BCH will then send the data to the GPMI controller to be written to flash as it computes the parity symbols. At the end of each data block the BCH will insert the parity symbols into the data stream so that the GPMI sees only a continuous stream of data to be written." |
| Descriptor (Fig. 17-8, descriptor 2) | NO_DMA_XFER, CMDWORDS = 4 in the figure (CTRL0, COMPARE, ECCCTRL, ECCCOUNT; the code comment also says "send 4 words", yet the code assigns PAYLOAD and AUXILIARY, which would need 6), WAIT4ENDCMD = 1, NANDLOCK = 1, CHAIN = 1. CTRL0 = write, 8_bit, LOCK_CS enabled, NAND_DATA, XFER_COUNT 0. ECCCTRL = ENCODE, ENABLE, BUFFER_MASK 0x1FF. ECCCOUNT = 4096+218. |
| Interrupts | "for writing NANDs (ECC encoding), only GPMI DMA command complete interrupts are used. The BCH engine is used for writing to the NAND but may optionally produces an interrupt." "For write operations, this is the only interrupt that is generated". |
| Write chain | CLE/ALE (ECC disabled); ECC-enabled data; CLE execute (ECC disabled); wait for ready (NANDWAIT4READY, lock released); DMA_SENSE for timeout; CLE status; read-and-compare; DMA_SENSE; final NO_DMA_XFER with IRQONCMPLT. The text says "ten descriptor structures" and lists nine tasks. |

### 3.14 Decode flow (NAND read) - 17.2, 17.4.2, 17.4.3

| Step | Manual statement |
|---|---|
| Data path | "As the GPMI controller reads the device, all data is sent to the BCH hardware for error detection/correction. The BCH controller writes all incoming read data to system memory and in parallel computes the syndromes used to detect bit errors. If errors are detected within a block, the BCH hardware activates the error correction logic ... and ultimately correct them in the data buffer in system memory. After an entire flash page has been read and corrected, the BCH will signal an interrupt to the CPU." |
| Correction | Bus interface unit "performs a read, modify, write operation on the buffer in memory to correct the data". |
| Read chain (Fig. 17-10) | 1: CLE+ALE (DMA_READ 1+5 bytes, 3 PIO words, ECC disabled, NANDLOCK). 2: CLE execute (DMA_READ 1 byte, 1 PIO word). 3: wait for ready (NO_DMA_XFER, 1 PIO word, COMMAND_MODE WAIT_FOR_READY, NANDWAIT4READY = 1, NANDLOCK = 0). 4: DMA_SENSE, BAR = error chain. 5: NO_DMA_XFER, 6 PIO words, WAIT4ENDCMD = 1, NANDLOCK = 1: CTRL0 = READ, 8_BIT, NAND_DATA, XFER_COUNT 4096+218; ECCCTRL = DECODE, ENABLE, BUFFER_MASK 0x1FF; ECCCOUNT = 4096+218; PAYLOAD; AUXILIARY. 6: NO_DMA_XFER, 3 PIO words, NANDWAIT4READY = 1, NANDLOCK = 1, ECC disabled. 7: NO_DMA_XFER, no PIO, CHAIN = 0, NANDLOCK = 0. |
| Partial read | "it is equally possible to read just one 512-byte payload block or just the uniquely protected metadata block" (BUFFER_MASK 0x100 = block 0 only). |
| Completion | "As every read transaction completes, it posts the status of all of the blocks to the HW_BCH_STATUS0 and HW_BCH_STATUS1 registers and sets the completion interrupt." COMPLETE_IRQ is raised to the CPU when COMPLETE_IRQ_EN = 1. |
| Two interrupts | "For reads, however, two interrupts are needed": the GPMI DMA completion interrupt feeds the front of the pipeline, the BCH completion interrupt drains the back. Results "can come back out of order with respect to the multiple chains". |
| Back-pressure | "The hardware monitors the state of the HW_BCH_CTRL_COMPLETE_IRQ bit. If it is still set when the last pipeline stage is ready to post data, then the stage will stall." "CAUTION: It is important that firmware read the STATUS0/1 results and save them before clearing the interrupt request bit. Otherwise, a transaction and its results could be completely lost." |
| Identification | STATUS0.COMPLETED_CE identifies the device; ECCCTRL.HANDLE "is passed down the pipeline with each transaction". |
| Clearing | "Must use SCT clear": write 1 to BCH_CTRL_CLR bit 0. |

### 3.15 Memory-to-memory mode and reset

| Topic | Manual statement | Section |
|---|---|---|
| M2M encode | Write DATAPTR, METAPTR, ENCODEPTR; set M2M_ENCODE and M2M_ENABLE. "The BCH can be programmed to either issue an interrupt at the end of the operation or software may poll the status bits for completion." | 17.3 |
| M2M decode | ENCODEPTR = encoded data; "software must set the M2M_ENCODE bit to 0 while writing the M2M_ENABLE bit". | 17.3 |
| Alignment | DATAPTR, METAPTR, ENCODEPTR "should always be aligned on a 4 byte boundary". | 17.3 |
| Soft reset | "A soft reset (SFTRST) can take multiple clock periods to complete, so do NOT set CLKGATE when setting SFTRST. The reset process gates the clocks automatically." | 17.5 |
| Reset sequence | Clear SFTRST; clear CLKGATE; set SFTRST; poll until CLKGATE reads 1; clear SFTRST; clear CLKGATE. A model must therefore make CLKGATE read 1 after SFTRST is set. | 17.5 |
| Order | "Turning off the soft reset must take place by itself, prior to programming the rest of the control registers." | 17.4.1.2 |

---

## 4. i.MX6-specific statements, leftovers and inconsistencies

The three chapters contain no explicit "differs from i.MX23/i.MX28" notes and no errata section. What they do
contain is SoC-specific wording and text inherited from the earlier parts:

| Item | Where |
|---|---|
| APBH has four DMA channels, all GPMI (0-3); DEVSEL is "of no use and reserved" "in this chip". | 14.3, 14.5.5 |
| Sixteen channel register sets and NAND0-7/SSP enumerations remain in the register definitions. | 14.5 |
| CTRL2 descriptions for channels 0-7 say "APBX DMA Channel". | 14.5.3 |
| CTRL2 example code is the CTRL1 example (CH5_CMDCMPLT_IRQ). | 14.5.3 |
| DMA_SENSE branch polarity is stated in opposite senses in Table 14-3 and in the CHn_CMD field description. | 14.3, 14.5.10 |
| CHAIN description names a non-existent "APBH_CHn_CMDAR". | 14.5.10 |
| DEBUG1 SENSE/READY/LOCK are described as reserved, always 0, although the diagram draws READY. | 14.5.13 |
| "All ATA or UDMA features are not supported for the chip"; UDMA, CAMERA_MODE, GPMI_MODE, DEV_IRQ, ATA_IRQ fields remain. | 29.6 |
| "only the BCH unit is available in this design": CTRL1.BCH_MODE must always be 1. | 29.6.7 |
| GPMI supports four chip selects, but DECOUPLE_CS text says "all 8 Nand devices", STAT/DEBUG have 8 per-channel bits, CTRL0.CS is 3 bits. | 29.1, 29.6 |
| WORD_LENGTH 0 is "Reserved" (16-bit mode removed); reset value is 0. | 29.6.1 |
| ECCCTRL.HANDLE is 16 bits; STATUS0.HANDLE is 12 bits. | 29.6.3, 17.6.2 |
| ECC_CMD is DECODE/ENCODE only; example code uses DECODE_8_BIT/ENCODE_8_BIT names. | 29.6.3, 17.4 |
| BCH_STATUS1, "BLOCKVERSION" and HW_-prefixed names are referenced but not defined. | 17.4.2.2, 17.4.3, 17.6.21 |
| STATUS0 described as "4-bit field", "1 to 20" in prose versus 8 bits and up to 40 in the definitions. | 17.4.2.2 |
| Bring-up code writes PINCTRL_MUXSEL registers, which do not exist on i.MX6. | 17.4.1.2 |
| `APBH_CTRL0_CLR(BM_APBH_CTRL0_SFRST)` is misspelled in the sample. | 17.4.1.2 |
| Flowcharts name "DMA channel 4" yet clear `HW_APBH_CTRL1_CH0_CMDCMPLT_IRQ`. | Fig. 17-6, 17-9 |
| GPMI clock table: registers on usdhc3_clk_root (APB), BCH on usdhc4_clk_root, IO on enfc_clk_root; APBH hclk on usdhc3_clk_root. | 14.2, 29.3 |

## 5. Not determinable from this manual

- Per-field R/W access (diagram rows lost in extraction); only register-level access and explicit statements are reliable.
- Bit-level packing of parity on flash: byte alignment between blocks and bit order within bytes.
- Exact effect of a channel reset on CHn registers and the semaphore; effect of SFTRST on individual registers.
- Whether CHn_ERROR_IRQ is gated by CHn_CMDCMPLT_IRQ_EN.
- How GPMI STAT.RDY_TIMEOUT, DEVn_ERROR and the sense flop are cleared; behaviour when DEVICE_BUSY_TIMEOUT = 0.
- Exact read-and-compare pass/fail equation and how many bytes are compared.
- How ERASE_THRESHOLD is applied (per block or per page) and what the buffer holds for a below-threshold block.
- Contents of STATUS0 after an encode; whether COMPLETE_IRQ is set after encodes ("may optionally").
- Auxiliary buffer contents on encode beyond the metadata bytes.
