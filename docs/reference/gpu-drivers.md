# The graphics cores as the kernel's driver uses them: what the sources say

What the kernel's etnaviv driver reads and writes on a core from probe to the first submit,
which a stand-in for a core must answer, and what the vendor's driver does differently on
this core. It is an extract, not a spec. Check a line against its source before building on
it. The sources are not in the repository.

How each statement is marked:

| Mark | Means |
|---|---|
| **run** | shown on the unit or by the emulator check |
| **read** | read in the source itself |
| (no mark) | from a read of the sources delegated to a helper and not checked line by line: verify these first |
| *inferred* | concluded, not stated by any source |

## Sources

| Key | What |
|---|---|
| M | the kernel our build uses, v7.3.4, `drivers/gpu/drm/etnaviv/`: `etnaviv_gpu.c` unless a file is named |
| G | the stock kernel's Galcore 4.6.9 build 9754, `drivers/mxc/gpu-viv/` in the vendor package: `hal/kernel/gc_hal_kernel*.c`, `hal/os/linux/kernel/`, `arch/XAQ2/hal/kernel/`, `hal/kernel/inc/` |
| R | the project's register database, `dl/etnaviv/etna_viv/rnndb/` |
| Mesa | `dl/etnaviv/mesa/src/gallium/drivers/etnaviv/` |

## The etnaviv driver and a core

### Probe and identity

| Step | Detail | Source |
|---|---|---|
| Platform probe | no register access. Needs an interrupt and a "core" clock; "bus", "shader", "reg" clocks and a reset are optional | M 1904-1988 |
| Identity, reads only | `0x18` (family field, bits 31:24, must not be 1), `0x28` date, `0x20` model, `0x24` revision, `0x30` customer, `0xa8` product, `0xe8` eco, `0x1c` features, `0x34` minor features 0 | M 360-499; **read** |
| More identity | only if minor features 0 has bit 21 (`MORE_MINOR_FEATURES`): `0x74`, `0x84`, `0x88`, `0x94`, `0xa0` (minor features 1 to 5) and the limit registers `0x48`, `0x80`, `0x8c`, `0x9c` | M 472, 212; **read** |
| `0x2c`, the chip time | read only for a GC300 at identify, and for a GC320 of revision `0x5007` or `0x5220` at start, where a value other than `0x2062400` makes the driver rewrite the low byte of `VIVS_MC_DEBUG_MEMORY` | M 400, 783-795; **read** |
| No table entry | the driver's table of known cores has none for `0x2000`/`0x5108` or `0x320`/`0x5007`: the registers are used as read. Minor features 6 to 11 are never read and stay 0 | M `etnaviv_hwdb.c` 10-265 |
| Limits when the limit registers read 0 | streams 4 for a model of `0x1000` or more, else 1; register maximum 64; threads 256; vertex cache 8; shader cores 2 for `0x1000` or more, else 1; pixel pipes 1; vertex output buffer 512; constants 168 | M 210-358; **read**. **run**: the 2D stand-in's zero registers reach a program as 1, 64, 256, 8, 1, 1, 512, 0, 256, 168, 8 |
| Fix-ups for `0x2000`/`0x5108` | instruction count 512 when the field is 0; one varying fewer | M 312-314, 353; **read** |
| Limit register fields | `0x48`: streams [3:0], register maximum [7:4] and threads [11:8] as powers of two, vertex cache [16:12], shader cores [24:20], pixel pipes [27:25], vertex output buffer [31:28] as a power of two. `0x80`: buffer size [7:0], instruction count [15:8], constants [31:16]. `0x8c`: varyings [8:4]. `0x9c`: streams [16:12], which overrides `0x48`'s when not 0 | M `state_hi.xml.h` 165-244; **read** |

### What steers the driver

| Bit | Effect | Source |
|---|---|---|
| Features, `PIPE_3D` (`0x4`) | must be set on a 3D core. `PIPE_VG` with `FE20` gets a core refused | M 874 |
| Minor features 1, bit 28 (`MMU_VERSION`) | selects the version-2 MMU. Every core must report the same version or the later one fails with `-ENXIO`. The 2D stand-in is version 1 | M `etnaviv_mmu.c` 483-487 |
| Minor features 5, bit 31 (`BLT_ENGINE`) | must be 0, or the driver's ring emits BLT states | M `etnaviv_buffer.c` 176, 290 |
| Minor features 2, bit 14 | frequency by `clk_set_rate` in place of the `FSCALE` field | M 510 |
| Minor features 0, bit 22 (`MC20`) | drives the choice of the linear window. A 3D core without it leaves the memory base alone unless the command buffer is near 2 GiB, where fast clear is dropped. Cores start in pipe order, so the 2D core then sets the base for both | M 922-934; `etnaviv_drv.c` 50 |
| `0x2000`/`0x5108` | TX clock gating disabled; `0x480` (bus configuration) read, FE field [3:0] = 1 and TX field [7:4] = 0, written | M 690, 810-816 |

The unit's 3D core reports `0xe0296cad 0xc9799eff 0x2efbf2d9 0 0` (**run**): `PIPE_3D` set,
`MC20` set, version-1 MMU, no BLT engine.

### Reset and start

| Step | Registers | Source |
|---|---|---|
| Reset | `0x100` (power controls) = 0, read back. `0x10c` (pulse eater) = `0x01590880` with bit 17, then with bit 0, read back. `0x0` (clock control): `FSCALE` with `0x200`, `FSCALE`, then with `ISOLATE` (`0x80000`), then with `SOFT_RESET` (`0x1000`), then both cleared. Read `0x4`: `(idle & 0x7fffffff) == 0x7fffffff` or the reset is retried. Read `0x0`: `IDLE_3D` (`0x10000`) and `IDLE_2D` (`0x20000`) must both be set. Write `0x0` with bit 11 cleared, then read and write again for `FSCALE` | M 534-650, 433, 588, 597, 518 |
| Start | `0x100` read, bit 0 set, written, read. `0x104` (module controls) read, written with PA (`0x10`, unless minor features 3 has `BUG_FIXES12`), bit 15 (revision below `0x5422`), TX (`0x80`), RA EZ and HZ (`0x30000`), read. `0x8` (AXI configuration) written. `0x480` read and written. `0x10c` = `0x01590880`, read. `0x14` (interrupt enable) = all ones | M 778-831 |
| First submit, version-1 MMU | memory bases `0x418`, `0x41c`, `0x420`, `0x424`, `0x428` (RA, FE, TX, PEZ, PE) and page tables `0x400`, `0x404`, `0x408`, `0x40c`, `0x410` (FE, TX, PE, PEZ, RA) written; then `0x654` (command address) and `0x658` = enable with the prefetch count. The 2D stand-in honours the FE and PE ones only | M 1456, 726-745; `etnaviv_iommu.c` 99-113; the last sentence **read** in `vivante.c` |
| Runtime power | autosuspend after 200 ms. Suspend reads `0x4` ignoring the FE and MC bits, rewrites the ring's wait to a flush and an end, and waits up to 100 ms for full idle. Resume repeats the clock update and the start, with no reset | M 2011, 1723-1744 |
| Interrupt | the handler reads `0x10`; bits 30 and 31 are MMU and AXI errors; every other bit is an event id, and the handler signals that event's fence | M 1596-1651 |
| When it thinks a core hung | reads `0x660`, `0x664`, `0x668`, `0x66c`, `0xc` | M |

The stock kernel's driver starts all three cores, the vector core (GC355, at `0x02204000`)
among them, and waits without limit at its start: on each core's idle and clock-control
answers (`0x004` bit 0, `0x000` bits 16 and 17), then on the vector core's own front end
(`0x500` the buffer, `0x504` its start), whose start buffer is a load of the event state
`0x0E01` naming interrupt 30 and an END naming interrupt 13. **run**: with the emulator's
stand-ins answering these, the captured stock kernel passes its graphics driver's start.

### The driver's own ring, around a submit

| Part | Words | Source |
|---|---|---|
| Before the user's stream, as needed | `FLUSH_MMU` (`0x3810`) = `0x1f` when the page table changed. On a change of pipe: `FLUSH_CACHE` (`0x380c`) with the old pipe's flush (0 the first time), semaphore from FE to PE (`0x3808`), stall, `PIPE_SELECT` (`0x3800`) | M `etnaviv_buffer.c` 24-48, 346 |
| The user's stream | reached by a link; a link back is appended to it | the same, 278-474 |
| After a 3D stream | `FLUSH_CACHE` = depth, colour and shader L1 (`0x23`); `TS_FLUSH_CACHE` (`0x1650`) = 1; semaphore; stall; `EVENT` (`0x3804`) = id with `FROM_PE` (`0x40`); wait; link | the same, 430; suspend's flush is `0x57` (184-188) |
| Opcodes the ring uses | state load, stall, wait, link, end | the same |
| What the stand-ins refuse of these | each core, `PIPE_SELECT` with any value but its own (1 on the 2D core, 0 on the 3D core); the 2D core, `TS_FLUSH_CACHE` | **read** in `vivante.c` |

A stand-in for the 3D core must also run `DRAW_PRIMITIVES` (opcode 5, four words: header,
type, start, count), `DRAW_INDEXED_PRIMITIVES` (6, five words padded to six) and may run
`DRAW_INSTANCED` (12) (M `cmdstream.xml.h` 46-53, 128-160).

### What a program's stream may hold

The command checker runs for a version-1 MMU only (M `etnaviv_gem_submit.c` 544).

| Rule | Detail | Source |
|---|---|---|
| Opcodes | state load, `DRAW_2D`, the three draws, no-operation, stall. Any other (end, wait, link, call, return, chip select) is refused, as is a stream running past its end | M `etnaviv_cmd_parser.c` 140-195 |
| No check of the pipe | any state that is not an address may be loaded on either pipe, `PIPE_SELECT`, `EVENT` and `FLUSH_MMU` included | the same |
| A state load with count 0 | parsed as no values. The 2D stand-in reads it as 1024: never emit it | the same, 169-170; `vivante.c` **read** |
| Addresses | every word of a state that holds a buffer address needs a relocation at exactly that offset, or the stream "touches restricted state". A relocation on any other state only warns | the same, 45-103 |
| Relocations | ascending offsets, a multiple of 4, inside the buffer; the value written is the buffer's GPU address plus the offset. A stream is at most 128 K words, a multiple of 4 bytes. **run**: the 2D encoder's relocations pass on the emulator | `etnaviv_gem_submit.c` 262-303, 435, 459 |

The address states, by the names in R (`state.xml`, `state_3d.xml`):

| Address | Words | Name |
|---|---|---|
| `0x0644` | 1 | `FE_INDEX_STREAM_BASE_ADDR` |
| `0x064c` | 1 | `FE_VERTEX_STREAM_BASE_ADDR` |
| `0x0680` | 8 | `FE_VERTEX_STREAMS_BASE_ADDR` |
| `0x086c`, `0x1028` | 1 each | `VS_INST_ADDR`, `PS_INST_ADDR` |
| `0x1410`, `0x1430`, `0x1458` | 1 each | `PE_DEPTH_ADDR`, `PE_COLOR_ADDR`, `PE_HDEPTH_ADDR` |
| `0x1460`, `0x1480` | 8 each | `PE_PIPE_COLOR_ADDR`, `PE_PIPE_DEPTH_ADDR` |
| `0x1500`, `0x1520`, `0x1540` | 8 each | `PE_RT_ADDR_4` |
| `0x1608`, `0x1610` | 1 each | `RS_SOURCE_ADDR`, `RS_DEST_ADDR` |
| `0x1658`, `0x165c`, `0x1664`, `0x1668`, `0x16a4` | 1 each | tile status: colour status and surface, depth status and surface, hierarchical depth status |
| `0x16c0`, `0x16e0` | 8 each | `RS_PIPE_SOURCE_ADDR`, `RS_PIPE_DEST_ADDR` |
| `0x1740`, `0x17c0`, `0x17e0` | 8 each | `TS_SAMPLER_STATUS_BASE`, `TS_RT_STATUS_BASE`, `TS_RT_SURFACE_BASE` |
| `0x2400` | 224 | `TE_SAMPLER_LOD_ADDR` |
| `0x3824` | 1 | `GL_OCCLUSION_QUERY_ADDR` |
| `0x10800`, `0x14600`, `0x14800` | 512, 16, 64 | `NTE_SAMPLER_ADDR_LOD`, `NFE_VERTEX_STREAMS_BASE_ADDR`, `PE_RT_ADDR_8` |

### What a program sees

| Item | Detail | Source |
|---|---|---|
| One card | one DRM device for every core, with rendering and GEM; one address space and one page table for both cores under a version-1 MMU, so a buffer has the same GPU address on either pipe. Buffers of the display's card come in by PRIME. **run**: the program imports its scan-out buffers this way on the emulator | M `etnaviv_drv.c` 504-520; `etnaviv_iommu.c` 126-140 |
| Pipe numbers | the order the cores bind, which is the order of their nodes in the device tree: 3D, then 2D, then the vector core. *Inferred*: with `gpu_3d` enabled the 2D core moves from pipe 0 to pipe 1. A core that failed to start leaves its number empty and answers `-ENXIO` | M 1841; `etnaviv_drv.c` 56-58, 631-637; `imx6qdl.dtsi` 229, 241; `imx6q.dtsi` 201 |
| Parameters | `0x01` model, `0x02` revision, `0x03` features, `0x04` to `0x09` minor features 0 to 5, `0x0a` to `0x0f` minor features 6 to 11 (0 here), `0x10` to `0x1a` the limits in the order streams, register maximum, threads, vertex cache, shader cores, pixel pipes, vertex output buffer, buffer size, instruction count, constants, varyings; `0x1b` softpin start (all ones under a version-1 MMU); `0x1c` product, `0x1d` customer, `0x1e` eco. **run**: `0x01` to `0x08` and `0x10` to `0x1a` read by the probe on the emulator | M 42-176 |
| The emulator's tree | `gpu_3d` is switched off in xz-linux's `arch/arm/boot/dts/nxp/imx/imx6q-xdj-xz-emu.dts`; enabling it is the one change there. It needs the clocks `GPU3D_AXI`, `GPU3D_CORE`, `GPU3D_SHADER` and the PU power domain | **read** in the tree; `imx6qdl.dtsi` 229-239 |

### States for a textured quad, and where their definitions are

The kernel's own 3D header (`state_3d.xml.h`) is a stub of about 110 lines. The definitions
are in R, with generated headers in `dl/etnaviv/etna_viv/src/etnaviv/`.

| Group | Address range, from R `state_3d.xml` |
|---|---|
| Vertex input (FE) | `0x600` to `0x7fc`: element configuration `0x600` (16), index stream `0x644`, vertex stream `0x64c`, vertex streams `0x680` and `0x6a0` |
| Vertex shader | `0x800` to `0x838`: end and start counters, input and output counts, temporaries, outputs `0x810` (4), inputs `0x820` (4), load balancing `0x830`, range `0x85c`; uniforms at `0x5000` |
| Primitive assembly | `0xa00` to `0xa8c`: viewport scale and offset, configuration `0xa34`, attribute count `0xa30`, shader attributes `0xa40` (16) |
| Set-up, raster | `0xc00` to `0xc24` (scissor, configuration, clip); `0xe00` to `0xe08` |
| Pixel shader | `0x1000` to `0x101c`; uniforms at `0x7000` |
| Shader code | `0xc000` for a core of more than 256 instructions, as this one (the vendor's driver: mirror `0x8000`, with `0x085c` and `0x101c`; G `gc_hal_kernel_context.c` 526-528, 580-582, 698-715). Otherwise `0x4000` and `0x6000` |
| Pixel engine | `0x1400` to `0x1434` and `0x14a4`: depth configuration, alpha operation `0x1420`, blend colour, alpha configuration `0x1428`, colour format `0x142c`, colour address `0x1430` or, with more than one pixel pipe as here, `0x1460`; stride `0x1434` |
| Texture | `0x2000` to `0x21c0` (sampler configuration, size, log size, level-of-detail configuration); level addresses `0x2400` |
| Tile status, resolve | memory configuration `0x1654` (0: no fast clear); resolve `0x1600` to `0x16b8` |
| Global | `0x3800` to `0x3c00`: pipe select, event, semaphore, flush, varying counts `0x381c`, `0x3820`, `0x3828`, API mode `0x384c`, stall |

Which of these a draw strictly needs is established by no source read here.

| From Mesa, for the resolve | Detail | Source |
|---|---|---|
| A resolve's rectangle is aligned | 64 wide by 64 times the pixel pipes high from a supertiled source (64 x 128 on this core), 16 x 4 from a tiled one | Mesa `etnaviv_rs.c`, `etna_get_rs_alignment_mask`; **read** |

### The vendor's driver on this core, for comparison

| Fact | Source |
|---|---|
| No feature word is hard-coded for any core: they are read from the registers | G `gc_hal_kernel_hardware.c` 160 |
| For `0x2000`/`0x5108`: instruction count 256 becomes 512; one varying fewer; FE and TX put on different buses (`0x480` bit 3 set, bit 7 clear, a different encoding from mainline's write of the same register); 12 texture blocks at `0x10800` inside a block gated on minor features 2 bit 11 | the same, 454-458, 504-510, 1256-1279; `gc_hal_kernel_context.c` 616, 641-645 |
| The 256/64 split of constants is for revision `0x5118` only | `gc_hal_kernel_hardware.c` 3034 |

## Gaps

| Gap | For |
|---|---|
| The unmarked rows above are from one delegated pass each and are not verified line by line | whoever builds on one |
| What the kernel's `ipuv3` and `imx-ldb` drivers ask of the display blocks is not digested | `emulator.display` |
