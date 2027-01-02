# The command and its files: the interface

How other projects use the emulator: the `zlktr-emu` command, its environment, the run
directory it writes, the monitor and the build's files. Each is an interface: a change to one is
told to its callers first, and this document changes in the same commit. How the machine is
built and what it models is in [architecture.md](architecture.md) and [spec/](spec/).

## The command

`.venv/bin/zlktr-emu VERB` in this checkout or in a store entry (below), or
`uv run --project <this checkout> zlktr-emu VERB`.

| Verb | Does | Takes |
|---|---|---|
| `build` | QEMU with the machine, into `build/qemu/` | |
| `status` | the build's path and hash, and the machines running now, one a line, the first started first | |
| `direct` | a kernel and its tree placed by QEMU, and a RAM root if given: four CPUs, an entropy stand-in, the board's own Ethernet on QEMU's user network with SSH forwarded, QMP, the microcontroller sockets, the NAND chip | `--run DIR --kernel K --dtb D`, `--counted` (the clock: "Machines at a time"), `--initrd I` (without it, no RAM root: the kernel mounts its root as its tree's bootargs say, from the NAND as on the unit; machine.json records no initrd), `--nand N` (without it, a blank chip in memory, forgotten at exit; no file is written), `--ssh-port P` (a free one by default), `--gpu-logs`, `--gui`, `--fault SPEC`, `--sound-rate MILLIHERTZ`, `--link-hold-us MICROSECONDS`, `--warm`, `--pcap`, `--wire SOCKET` (all as for `boot`) |
| `boot` | the machine from its boot ROM, as a deck starts, on four CPUs: the ROM reads the loader from the NAND image; with `--tftp`, the board's own Ethernet on QEMU's user-mode network (isolated: `restrict=on`), whose DHCP gives the address and names the boot file, whose TFTP serves the tree, and on which a boot host tells a loader of ours that the TFTP's host is its boot server (see "The boot host") | `--run DIR --rom R --nand N`, `--counted` (the clock: "Machines at a time"), `--tftp DIR` (a tree `xs export-tftp` wrote; its `manifest.json` is recorded, and checking the tree against it is the caller's), `--bootfile` (default `xdj/boot.img`), `--ssh-port P`, `--uart` (the serial port as the socket `DIR/uart`, to type at the prompts), `--deck` (the entropy stand-in and the microcontroller sockets, as `direct` gives), `--fault SPEC`, `--warm` (the microcontrollers as after a warm restart, their start-up times long over; by default a cold start, as at the switch; recorded in machine.json as `warm`), `--link-hold-us MICROSECONDS` (the least time the mixer and the jogs hold their ready lines after each frame, accepted or refused; by default the firmware's, its work after each frame (50 us) and 2 ms after a refused frame, with each transfer taking its time on the wire, so the driver clocks them as fast as on the unit; a longer hold cuts how often the driver clocks them and the guest's load, a departure from the unit: recorded in machine.json as `link_hold_us`; `tests/speed/run.sh` measures it), `--sound-rate MILLIHERTZ` (the frame clock of the sound path's far end; the unit's 44,100,400 by default: for a machine whose audio clock is to drift against its own time or another machine's), `--no-boot-host` (with `--tftp`: a network on which nothing tells a loader its boot server; the lease is given and the tree served as before; recorded in machine.json as `boot_host`), `--pcap` (with `--tftp`: every frame on the network, both ways, to `DIR/net.pcap`), `--wire SOCKET` (with `--tftp`: this machine's Ethernet on one wire with another machine's that names the same socket; see below), `--halted`, `--gdb SOCKET` |
| `stop` | the machine of a run directory, by the process id its `machine.json` names | `--run DIR` |

`direct` starts the kernel on its tree's own `/chosen/bootargs`: no `-append`, as the unit
starts on its tree's.

## Its environment

| Variable | Its value | Used for |
|---|---|---|
| `ZLKTR_HOLDER` | a short name for who starts the machine (`emu`, `linux`, ...) | the name in `status` |
| `ZLKTR_BUILD_DIR` | the shared build store's directory, the same for every ZLKTR component | a start records itself in its `emulator/running/`, and `status` reads it. Unset, or no directory, a start says in one line that it is not recorded, and runs. The store of tagged builds below is its `emulator/` |

## Machines at a time

A start becomes QEMU at once, with the same process id, whatever else runs on the host: nothing refuses it or has
it wait. It leaves a record in `$ZLKTR_BUILD_DIR/emulator/running/`: the process id and when that process began, who
started it (`ZLKTR_HOLDER`), the run directory, the clock, the checkout and the command. `zlktr-emu status` lists the
machines that run now and removes the records of those that have ended. A start also says, in one line on standard
error, when a disk it writes to has under 5 GB free.

How many machines a host takes is for whoever starts them. A machine with `--counted` takes one host thread, one
without takes four. A caller ends a run at a bound on the machine's clock; its bound on the host's clock only tells
a machine that has stopped, and with many machines a tight one fails a run in which nothing is wrong.

With `--counted` the guest's clock is counted from the
instructions it runs (QEMU's `-icount`, 2 ns an instruction, `COUNTED_SHIFT` in `launch.py`), asleep while the guest idles: the
guest's four processors take turns on one host thread in place of one each (work on all four at once
takes four times the guest's time it takes on one), the SoC's real-time clock is on the same
count (`-rtc clock=vm`), and what the guest reads on its clock does not move
with the host's load. What it does not change: a host program that talks to the guest (a far
end's socket, SSH, the boot server) is on the host's clock, and an idle guest is woken by it;
each graphics core's work is on a host thread of its own, so how long the guest waits for a
core's event, on its clock, still moves with the host's load; the main loop is a host thread as before.
A round of the processors' turns is bounded at 20 µs of the machine's clock (`COUNTED_ROUND_NS`,
the machine's `round-ns`, in `machine.json` as `round_ns`; patch 0014, where QEMU makes a
round's budget, and no timer: an idle machine sleeps as before). QEMU shares a round's budget
equally among the four processors and each runs its share whether it works or spins, so a turn
is at most 5 µs and a processor that spins while it waits for another is charged at most that
a round. Without the bound a round lasts to the clock's next deadline (QEMU's own kick timer
makes that 100 ms at most) unless a host timer or event cuts it short: the kernel's two
stop_machine passes at the end of boot (the TLB flushed a page at a time on one processor,
three spinning) took 22.9 to 36.9 s of the machine's clock, different each boot. With it they
take 0.11 s, `/init` comes within 1.4 ms over two boots, and the boot costs the host 9 s as on
its own clock (0.14 s there; 0.49 s at 100 µs, 0.04 s at 5 µs for 15 s of the host's). What
stays: work that spins across processors is still charged up to a turn a round, so such a
stretch is longer on a counted clock than on the unit; and a host timer can still end a round
early, so it is equal between runs only to the bound times the rounds.
The kernel's 83 cases counted with the bound: 83 of 83 in 576 s on one machine (2026-12-26;
595 to 754 s uncounted and alone; 1,214 s and more counted before the bound). Two counted
machines at once did not slow each other (measured before the bound).
Not the default until every runner's cases are read on the guest's clock (the
umbrella's development guide, "Emulator time"). The machine's time begins when QEMU exists, not when the start was asked. A caller that asserts a time or ends a run at a deadline counts from the run directory's
`qmp` socket appearing (QEMU makes it as it starts, and `console.log` with it except under `--gui`),
never from its own spawn of the command or from `machine.json`. What machines
on the host's clock do to each other: three at once overload the host (measured by emu on 2026-11-23,
build e412e597c3ca, xz-linux a24a39f1, on this host), 60 s of guest time a phase, machines A and B: with C
paused, panel polls 338 and 344 a second, 61.3 flips a second, no underrun, load 5 to 6; with C
running, polls 149 and 146, flips 40.3 and 39.4, underruns 27,650 and 18,834, load to 22; with C
reset every 10 s, polls 114, flips 35.5 and 35.1, underruns 414 and 8,484, load to 51; with C
paused again, polls 166 and 165, flips 50.5, no underrun, load falling from 48. Two machines share nothing: each caller brings its own run directory and its own NAND
image.

## The run directory

The caller names it and owns it. Its path is kept under 80 bytes, since the sockets in it
(a Unix socket's path is limited to 104 bytes) add their own names. A start writes:

| File | What it is |
|---|---|
| `machine.json` | written just before the start becomes QEMU: the time (`started`), the process id, which is the machine's until it has gone and nobody's or another's after (`stop --run` signals that id as it finds it: call it for a start that has not been seen to end), the QEMU build and its SHA-256 with what it was built from (`build/qemu/build.json`: this checkout's commit and the SHA-256 of every machine source, patch and the build script), the SSH port, the sound path's rate (`sound_rate_millihertz`), the gated links' hold (`link_hold_us`, null for the firmware's), whether it started warm (`warm`), its clock (`clock`: `kind` `host`, or `counted` with its `shift` and `round_ns`), the wire (`wire`: its `socket`, this machine's `end`, `listens` or `connects`, and the `guest_address` its guest takes by DHCP; null without `--wire`), the inputs with their SHA-256 (the NAND image by path only: the machine writes it) |
| `console.log` | the serial console; with `--uart`, QEMU writes it beside the socket |
| `uart` | with `--uart`: the serial port as a socket, read and typed by the caller; `machine.json` names it |
| `qmp` | the monitor's socket |
| `erp`, `panel`, `mixer`, `jog-l`, `jog-r` | a socket per microcontroller: what the SoC clocks out arrives there; a whole reply written there stands the microcontroller's inputs (erp: 36 bytes; mixer: 96; jogs: 148; the panel takes none), as "The microcontrollers" says |
| `sound` | a socket for the sound path's far end, the mixer DSP's two links: once `capture` of `/machine/sound` is set, records of 20 bytes of what the links saw ([spec](spec/README.md), the sound path) |
| `gpu2d.log`, `gpu3d.log` | with `--gpu-logs`: the graphics cores' operations |
| `void.log` | with `boot`: every address the ROM touched that no model answers |

## The guest reaching the host

A machine started with `direct` reaches a TCP or UDP server on the host's loopback through its
user network: the guest connects to 10.0.2.2 and a port, and QEMU connects to 127.0.0.1 and
that port on the host (any port; the server must listen on the loopback). A machine started
with `boot --tftp` cannot: its user network is restricted (`restrict=on`), and the guest
reaches nothing beyond it but its TFTP and DHCP; SSH still comes in.

## The boot host

A machine started with `--tftp` has a boot host on its network (`-M xdj-xz,boot-host=on`),
as a unit's network has the development host running `xs serve`. A boot loader that names
itself by the vendor class `zlktr.loader` (DHCP option 60) in its discovery or request gets,
1 ms later, a second answer beside the network's own: a BOOTP reply that gives no address
and names 10.0.2.2, the network's TFTP host, as the server. The lease the network's DHCP
gives is unchanged, and a client of any other class gets no such answer. A loader that takes
its boot server from that answer alone therefore fetches from the tree here as it does from
the development host on a unit's network; a machine without `--tftp` has no boot host.
`--no-boot-host` starts the network without it, as a unit's network is when no development
host serves: the loader gets its lease and no server.

## Two machines on one wire

Two machines started with `--wire` and the same socket path (under 100 bytes) have their
Ethernet on one segment. The first started listens on the socket, the second connects to it;
a machine restarted takes the end that is free. Each keeps its own user network, its DHCP and
its SSH forward, which serve only its own guest: the guest of the machine that listens takes
10.0.2.15, the other's 10.0.2.16, and each reaches the other at that address (unicast,
broadcast and multicast cross; the routers' own frames do not). `machine.json` records which
end a machine took and its guest's address. The wire is cut and joined again over the monitor
(`/objects/wire`, `cut`), with each machine's SSH untouched.

Run on 2026-12-28 with v20261228-1's QEMU: one pair of `direct --counted` starts, idle guests, five of
five pings each way (0.1 to 3.6 ms by the guests' clocks) and a TCP connection each way. Not
run: `boot` on a wire, a load on it, a cut and a join, a machine restarted, and how far the two
guests' clocks, each counting its own instructions, drift apart. Both guests have QEMU's
default Ethernet address, 52:54:00:12:34:56, so nothing may tell the machines apart by it.

## The power controller

The power controller is modelled as its firmware behaves on the link, to xz-linux's
`xz/docs/mculink/spec/power-controller.md` (`machine/erp.h`): it builds its own reply, takes a frame from the SoC only when its check
passes, and drives the audio outputs' mute line and the SoC's supply.

The mute line is low (outputs muted) at start. Once the controller's 10 s timer is out (it
starts 0.44 s after the controller releases the SoC's reset: at a cold start the machine's
start; with `--warm` already out; `hold-ms` restarts it), a frame whose byte 109 bit 0 is 1
raises it 2000 ms later (for a request held from before the timer's end, 2000 ms from 0.24 s
after it). Only the end of the run lowers it:

- an accepted byte 111 of `0x53`: the line low 8 ms after the frame, the supply off 310 ms
  after that, whatever the switch says;
- the switch going off: the run ends 100 s later, or at once if no whole 116-byte transfer
  (whatever its check) has completed since the controller started the machine;
- the switch back on within those 100 s: the run ends and the controller starts the machine
  again by itself (a reset, not a stop).

After a power-down the machine waits in standby, with the switch on until `key` is pressed,
with it off until it goes on; then the supply comes back and the machine is reset and runs
again, muted, its first frame not taken and the 10 s timer starting 0.44 s after the reset.
While the run ends, and after a frame with byte 110 `0x55` (its firmware update, not
otherwise modelled), the link is off: the reply is zeros and nothing is taken. A frame setting
byte 111 to another value, or byte 110 to `0x55`, is a fault: `fault` reads true. Byte 108
sets its side lines (`ERP_REQ`, and `ERP_WRITE` with `ERP_PNL_WRITE`), low in mode 0, as the
deck runs. The machine's reset does not touch the controller.

The outside world's two inputs, the power switch (on at start) and the second key, are set with
`qom-set` (`switch`, `key`) or by a peer on `DIR/erp` writing a whole reply of 36 bytes that
passes the links' check (32 bytes, a CRC-16/X-25 over them high byte first, two zero bytes):
its first 32 bytes are every input the controller reports (byte 27 bit 0 the switch, byte 24
bit 0 the second key, the analogue words at 2 to 5 and 14 to 17, the key bits at 6 to 11 and 18
to 23), passed to the reply as they are. These two set the switch on and off:

    on:  0000000000000000000000000000000000000000000000000000000100000000c6340000
    off: 0000000000000000000000000000000000000000000000000000000000000000cd700000

The reply the SoC gets is the controller's: those inputs, `01 00` at bytes 28 and 29, its check. What the SoC sends still reaches the peer, each select period's bytes when
they differ from the period before.

## The microcontrollers

Each of the five behaves as its firmware does on its link, to xz-linux's
`xz/docs/mculink/spec/` (power-controller.md, panel.md, mixer.md, jog.md): it answers by
itself, builds its own reply and drives its own ready line, and is reset only when the main
supply comes back, never by the SoC's reset. A far end on its socket stands what the
microcontroller reads from the outside (keys, knobs, the wheel, versions) by writing whole
replies; the microcontroller's own bits go over them.

| Device | Reply | A far end's whole reply |
|---|---|---|
| erp | the inputs, `01 00` at 28 and 29, its check | stands every input until the next |
| panel | the echo of the last accepted frame's twelve bytes, one transfer late, `01 00`, the write line's bit (`write`), its check | not used: no control is on this link |
| mixer | the inputs with byte 0 bit 7 (standby prepared, 11 ms into a standby request, for good), bit 6 (the frame's), bit 4 and byte 1 (test mode); the first reply's idle bit clear | one an exchange, queued, the last standing; its first 52 bytes |
| jog-l, jog-r | built from each accepted frame and sent two transfers later: the inputs with byte 0 bits 7, 6, 2, 0 the frame's, bit 4 and byte 1 test mode; the version reversed in the first replies; nothing for 6 s after the supply comes | one a frame, queued, the last standing; its first 20 bytes |

The mixer and the jogs have no chip select: a frame is their DMA's count of bytes (96, 148),
so a short transfer leaves a frame open until the next completes it, wrongly. Their ready
lines are low (ready) but for the processing after each frame (50 us) and for 2 ms after a
frame that fails its check; a transfer takes its time on the wire at the bus clock the driver
set (`patches/0012`); what the SoC clocks while a line is high is lost, which puts a link back in step
after a short frame. A machine starts cold, as at the switch: the power controller's 10 s
(from 0.44 s after the start), the mixer's 7 s (waiting, its on-air flags and effects zero)
and the jogs' 6 s (silent, their lines high) count from the machine's start; `--warm` starts
it as after a warm restart, all of them long over. A jog's calibration pair (reply byte 2) is
4 and 4 unless `-global xdj-xz-mcu.calibration=0xNN` sets another for both.

## Over the monitor

The `qmp` socket is QEMU's own protocol. Callers rely on these of the machine's:

| What | Where |
|---|---|
| a machine started `--halted` runs on `cont` | QMP |
| the NAND controller's counters (`bch-stat-*`, `fault-fired-*`, `chip-last-refused`), read; its `fault` property, read and set while the machine runs | `qom-get`, `qom-set` on `/machine/gpmi` |
| the Ethernet switch: each port's cable (`link-0` to `link-7`), read and set while the machine runs, none connected at start; the two registers the loaders write (`ext0-mode`, `ext0-ability`), `select`, `released` and its counters, read | `qom-get`, `qom-set` on `/machine/rtl8309` |
| each model's counters (`/machine/apbh`, `gpc`, `ocotp`, `tempmon`, `void`, the graphics cores, the microcontrollers) | `qom-get` |
| guest memory and registers, read | `human-monitor-command` with `xp` |
| the image processing unit: whether a display scans out (`scanning`), `conf`, `cha-en` and its counters, read | `qom-get` on `/machine/ipu1` |
| the picture the image processing unit scans out, as a PPM: a machine has this display from the first time its guest starts one | `screendump` with `device` `ipu1` |
| the USB-A hub: `released` (whether its host has cleared cfgActive) and its counters, read | `qom-get` on `/machine/tusb4020` |
| the touch on the panel: `touch`, read and set: `"X Y OHMS"` presses or moves (the controller's raw values, 0 to 4095 each, X high at the left; the touch's resistance, lower is harder), `"up"` releases; its counters, read | `qom-get`, `qom-set` on `/machine/tsc2007` |
| the backlight: `enabled` and `duty-permille` (its level in thousandths), read | `qom-get` on `/machine/pwm1` |
| the panel's enable line, GPIO5_IO19: bit 19 of GPIO5's data register, read | `human-monitor-command` with `xp /1wx 0x020ac000` |
| the sound path's far end: `clock-1`, `clock-2` (true while a link's clock runs; false holds it), `capture`, `record-ramp`, read and set; `frames` (the far end's one clock) and its counters, read | `qom-get`, `qom-set` on `/machine/sound` |
| the power controller took the supply (an accepted power-off frame, 310 ms on; or the switch off for 100 s): the machine stops, as a unit in standby, until reset and continued; nothing else on the machine raises a shutdown | `query-status` gives `status` `shutdown`; the event `SHUTDOWN` with `guest` true and `reason` `guest-shutdown` |
| the pad controller: `reg-OOO` and `writes-OOO` for each of its 590 registers (`OOO` its offset in the window, three lower-case hex digits: `reg-04c` is `SW_MUX_CTL_PAD_SD2_DATA1`), `dump` (every register on its own line, `OOO VVVVVVVV WRITES NAME`, the reference manual's name without `IOMUXC_`), `count-writes`, `count-no-register`, read. The registers keep their values over a guest reset and read their reset values after the power controller has cycled the supply, as GPR10 does ([parity](spec/parity.md) has what of that is measured) | `qom-get` on `/machine/iomuxc` |
| each microcontroller: `periods` (select periods or frames), `missed` (select periods answered with zeros because they began before the port was ready again: the power controller's 0.5 ms after the last ended, the unit's median; the panel's before its scan's fourth high sample of the select after a low one), `unseen` (the panel: periods answered with zeros because no sample saw the period before low, a select shorter than its sampling interval, 125.5 to 144 us), `lost` and `lost-ns` (the mixer's and jogs' bytes clocked while their ports were not armed, and when the last was, in the machine's time), read | `qom-get` on `/machine/mcu-NAME` |
| the panel: `accepted`, `refused`, read; `write` (the power controller's line into it, `ERP_PNL_WRITE`: driven by the power controller from byte 108 of its frame, low as the deck runs; a set stands until the line next moves), read and set | `qom-get`, `qom-set` on `/machine/mcu-panel` |
| the mixer: `state` (`waiting`, `armed`, `running`, `standby-asked`, `standby-prepared`, `standby-done`, `test`), `prepared`, `accepted`, `refused`, `bodies` (frames whose counter moved), read | `qom-get` on `/machine/mcu-mixer` |
| each jog: `lights` (bit 0 PLAY, 1 CUE, 2 LOOP IN, 3 LOOP OUT), `ring`, `backlight` (0 off, 1 to 16, 0x80 the screen saver's level), `display-dark` (since a standby request), `accepted`, `refused`, read | `qom-get` on `/machine/mcu-jog-l`, `/machine/mcu-jog-r` |
| the power controller: `mute-line` (true: high, the outputs on), `supply`, `fault`, `lights-dark` (the last accepted frame's light blocks, bytes 0 to 103, all zero), `standby-light` (the last accepted frame's byte 104 bit 0; in standby, lit while the switch is on), `mode` (the last accepted frame's byte 108), `state` (`running-muted`, `unmuting`, `running`, `powering-off`, `standby`; set to `running-muted`, `running` or `standby` to place it, as at a machine started `--halted`), `mute-changes` (the line's latest 64 changes, `NS:1` or `NS:0` in the machine's time, oldest first), `last-frame` (the last accepted frame in hex), the counts `accepted`, `refused`, `releases`, `closings`, `updates` (frames asking for its firmware update: a fault), `blocked`, `last-frames` (accepted power-off frames), read; `switch`, `key`, `hold-ms` (the 10 s timer's milliseconds left), read and set | `qom-get`, `qom-set` on `/machine/mcu-erp` |
| the acknowledgement: `asked`, the last number the guest asked, read; `done`, up to which number the driver has acted, read and set (refused above `asked` and below what it is): below | `qom-get`, `qom-set` on `/machine` |
| the far end's replies: `handed`, the whole replies taken from the socket, and `carried`, how many of them are past, of the power controller, the mixer and each jog, read: below | `qom-get` on `/machine/mcu-NAME` |
| how many times the machine has been reset (`resets`: 1 once started, one more for every reset after, whatever asked for it) and when the last was (`reset-ns`: the machine's time in ns, the clock of the power controller's `mute-changes`; the SoC's resets released then), and the machine's time now on that clock (`clock-ns`: read beside the guest's uptime it places a guest's event on the machine's clock, and a wait counted on it is a wait in the guest's time. On a counted machine the clock is brought up to date when the processors' turn ends or an idle wait does, so `clock-ns` is never ahead and is behind by what the guest has run or idled since: at most to its next timer, and no more than a turn while it runs (5 µs on a counted start; a share of up to 100 ms with no bound). It is a time no earlier than which the read happened, never one no later; exact on the host's clock), and a mark, a time of that clock known on both sides (setting `clock-mark` to a number of the asker's own, not 0, asks for one; `clock-mark` reads 0 from the set until the mark comes, whatever came before; once it reads that number, `clock-mark-ns` is its time, which is no earlier than the machine's time at the set and no later than at that read: an event seen between two marks happened between their times. One asker at a time: a second set before the first has come replaces it. Only a running machine gives one: stopped, paused or shut down, its clock stands and the mark comes when it runs again), read; `clock-mark` read and set | `qom-get`, `qom-set` on `/machine` |
| the boot host (with `--tftp`): `answered`, how many answers it has sent the guest, read | `qom-get` on `/objects/boot-host` |
| the wire to the other machine (with `--wire`): `cut`, read and set (true: no frame crosses either way; each machine's own network and SSH go on); `sent`, `received`, `dropped`, `refused`, read | `qom-get`, `qom-set` on `/objects/wire` |
| a USB stick in one of the USB-A hub's two ports (a stick and the MIDI device can be in together): an image file, raw, plugged and pulled while the machine runs; the guest sees it at `1-1.1` or `1-1.2`, behind the hub at `1-1`, once its kernel has released the hub (the tree's `usb-hub@44` on) | `blockdev-add` (`raw` on a `file`, under a `throttle` node and `object-add` `throttle-group` to slow its reads, as zlktr-xz's test-deck does), then `device_add` with `driver` `usb-storage`, `bus` `usb-bus.1`, optionally `port` `1.1` or `1.2` (a free one if not given), `drive`, `id`, `removable` true; pull: `device_del`, then `blockdev-del` once the device has let go; the node below the deleted top node can stay 'in use' for some tens of milliseconds after (QEMU's block layer drops its last reference once the unplug and in-flight requests finish; zlktr-xz measured 10 to 125 ms), so wait until `query-named-block-nodes` no longer lists it before reusing it |
| a USB MIDI device in one of the USB-A hub's two ports (beside a stick if one is in): plugged and pulled while the machine runs, its MIDI wire a socket the caller names (raw MIDI bytes both ways); its counters (`count-to-host`, `count-from-host`, `count-stray`, `count-undefined`, `count-broken`, `count-reserved`, `count-no-cable`, `dropped`), read | `chardev-add` (a socket), then `device_add` with `driver` `xdj-xz-usb-midi`, `bus` `usb-bus.1`, optionally `port`, `chardev`, an `id` and optionally `ways` (`both`, the default; `out`: the deck writes and the device only receives; `in`: the device only sends); `device_del`; `qom-get` on `/machine/peripheral/ID` |
| a USB keyboard and a USB relative pointer, QEMU's own `usb-kbd` and `usb-mouse`, each in one of the USB-A hub's two ports (both together, or either beside a stick or the MIDI device): plugged and pulled while the machine runs; the guest sees each at `1-1.1` or `1-1.2` as a HID device and, with the kernel's generic HID and event drivers, as an event node. With one of each plugged, a key goes to the keyboard and motion, a button or the wheel to the pointer; two of a kind were not run, and which of them a call reaches is not stated | `device_add` with `driver` `usb-kbd` or `usb-mouse`, `bus` `usb-bus.1`, optionally `port`, an `id`; `device_del`. `input-send-event` with `events`: a key `{"type": "key", "data": {"down": true, "key": {"type": "qcode", "data": "a"}}}`; motion `{"type": "rel", "data": {"axis": "x", "value": 7}}` (`x`, `y`, in counts); a button `{"type": "btn", "data": {"down": true, "button": "left"}}` (`left`, `right`, `middle`; `wheel-up` or `wheel-down` pressed is one wheel step, and is then released; the kernel reports a step up as `REL_WHEEL` 1 and `REL_WHEEL_HI_RES` 120). Run on the kernel's cases: a key, motion on both axes, `left` and `wheel-up`, a keyboard and a pointer together |
| SRC's GPR10 keeps its value over a guest reset (a watchdog's, a restart the guest asks for) and reads 0 after the power controller has cycled the supply (a power-on reset, the part's only reset of it) | the machine |

### An acknowledgement between the guest and its driver

A program in the guest and whatever drives the machine from outside wait for each other by
two counts, and neither for a fixed time.

| | The guest | The driver |
|---|---|---|
| `asked` | the word at `0x02301000`, read and written | `asked` of `/machine`, read |
| `done` | the word at `0x02301004`, read; a write is dropped | `done` of `/machine`, read and set |

1. The guest makes itself ready (it opens the device it will read), says what it wants in its
   own way (a line on the console, a command's output) with the number it is about to ask,
   `asked` plus 1, in it, and writes `asked` that number.
2. The driver does what the request with that number says, after every one before it, waits
   until `asked` is at least that number, and then sets `done` to it. The request and the word
   do not come in step: a console's line is still on its way when `asked` has risen. So the
   driver goes by the request it has read, never by `asked` alone. Its wait for `asked` ends by
   itself too: the program may have died between the two, or a reset come.
3. The guest waits until `done` is at least its number. If it started something for the driver
   to see, it goes on there; if it was to be there while the driver acted, it stays until then,
   and then still waits for the event itself: `done` says that the driver has acted, not that
   anything has reached the guest.

Rules:

- Both are 0 at every reset of the machine, whatever asked for it, and only rise between two.
  Until the guest's first write both read 0.
- One asker at a time in the guest. A write that is not `asked` plus 1 is dropped, so two askers
  at once, or a wrong number, show as a request never acknowledged.
- `done` is refused above `asked`, so an answer to a request from before a reset acknowledges
  nothing. The driver reads `resets` after its wait for `asked` and before it sets `done`, and
  drops what was asked before a reset. What that leaves is a reset and as many new requests between the two commands.
- The guest's wait ends by itself, at 60 s of its own clock, as a failure of its own ("not
  acknowledged: asked N, done M"), never as an event that did not come.
- Only words of 32 bits. The rest of the page reads 0 and drops writes.

The address is in the reserved part of the i.MX6's map (`0x0220c000` to `0x023fffff`) that the
virtio transport is in: no block of the SoC is there, and what an access does on the unit is not
known. No device tree names it. The guest reaches it through `/dev/mem`, which the utility
kernel has and the recovery and release kernels do not. The utility kernel also runs on the
unit, so a program first reads the tree's model (`/proc/device-tree/model`): only
`Pioneer DJ XDJ-XZ (QEMU xdj-xz)` is this machine, and on any other it stops with a message and
does not map the page. An emulator from before this answers the address as every other that no
model has: it reads 0 and drops the write, so `asked` still reads 0 after a write of 1, and the
program says that the emulator has no acknowledgement.

### Replies handed over and carried

`handed` counts the whole replies a microcontroller's model has taken from its socket, from
the machine's start (of the power controller's, those whose check passes: another is not
used). `carried` counts how many of those are past, in the order they were handed over, each
once. Neither goes back: not at a reset of the SoC, nor when the supply goes and returns.

A driver that needs the link to have had its replies counts every one it has sent to that
socket since the machine's start, and waits until `carried` is at least that total. (Not
`handed` as it reads now plus those about to be sent: one sent earlier may still be unread in the
socket.) Then only what the kernel and the program do with a reply is left.

| | A reply is past when |
|---|---|
| the mixer | an exchange that had it has ended. The first reply after the supply comes is the firmware's own: one handed over before it is taken up by it and goes with the second exchange, unless another waited behind it: then the second has that one, and both are past with it. One whose exchange a reset of the SoC cut is not sent again if another waits, and is past with that one |
| a jog | the transfer that had it has ended: it is built after one accepted frame and sent two transfers later. So none becomes past until the guest's program has written a frame: the zeros the driver sends before that are refused |
| the power controller | a transfer that began after it was taken has clocked a whole reply. Nothing queues here: the newest stands at once, so one that another replaced before a transfer began was never sent, and counts as past with it. One taken while a transfer runs changes the rest of that transfer's reply: the guest may refuse it by its check, or already have the new one, and the one before it counts as past all the same. So does the switch or the key set over the monitor (`switch`, `key`), which are bytes of the same reply. So give this one a change at a time, by the socket or the monitor, and wait for each reply before the next. While its link is off (the power-down's last 0.3 s, the update) the guest is sent zeros and no reply becomes past; one handed over then stands over the supply's return and is past once it is sent |

A transfer counts whatever the check of the frame it brought. The mixer's and the jogs' transfers
are the driver's to start, so with no transfers nothing becomes past: a wait for `carried` is a wait
for the guest to use the link. Both queue 64; past that the newest takes the last one's place, and
`carried` runs ahead by the number replaced until the newest has gone: then only the total
ever sent says anything. When the supply goes, what waits in the mixer's or a jog's queue is
dropped at its return and counts as past then; one still unread in the socket is taken when it is
read, before or after the return, and counted once either way.

## The build's files

`build/qemu/qemu-system-arm` and `build/qemu/build.json` (`commit`, `modified`, `qemu_sha256`,
`sources`) are read by other projects where they lie; they are part of the interface.

So is the BCH code as source: xz-uboot's suites compile their host NAND codec from
`machine/bch.c` with `machine/` on the include path (`bch.h`, `apbh.h`). A change to those
three files is told to xz-uboot first, and not made while a campaign of its runs.

## Building QEMU

The build starts as many compilers as the host has processors, or `ZLKTR_BUILD_JOBS` of them when a
caller names a count (the umbrella's `tools/wide` does, for a build that is to leave the host room);
anything but a count there is refused before anything is fetched or made.

`build_qemu.sh` fetches QEMU's release once into the main checkout's `.cache/qemu/` (the main checkout: the submodule's working tree inside the ZLKTR umbrella), and gives
each checkout (a worktree too) its own tree there, so checkouts never share one; QEMU's
configure refuses a path with a space or a colon. The tree holds `patches/` applied as a series
and records it (`.xz-patches`); when the series changes the tree is made again from the release
and the whole series applied to it, since a patch may change what an earlier one did. The
machine's files are copied into `hw/arm/xdj-xz/` only when they differ, so a rebuild compiles only what changed. The binary is
replaced, not overwritten: macOS kills a signed binary rewritten in place.


## The release asset

A tag `v<date>-<n>` pushed to GitHub makes the CI workflow (`.github/workflows/ci.yml`) build on
a Linux arm64 runner (Ubuntu 24.04) and publish `zlktr-emu-<tag>-linux-arm64.tar.gz` with its
`.sha256` as the tag's release. It unpacks to a checkout's layout: `build/qemu/qemu-system-arm`
and `build/qemu/build.json` (that build's `commit` and `qemu_sha256`), `src/`, `pyproject.toml`
and `uv.lock`; `uv sync` in it gives `.venv/bin/zlktr-emu`. The binary links the system's GLib,
pixman and libslirp (on Ubuntu: `libglib2.0-0t64`, `libpixman-1-0`, `libslirp0`). A caller pins the tag, the asset's SHA-256 and `qemu_sha256`.

## The store of tagged builds

Every tag's build is kept on this machine in `$ZLKTR_BUILD_DIR/emulator/TAG/`, the
checkout's layout with its environment made: `build/qemu/qemu-system-arm`,
`build/qemu/build.json`, `src/`, `pyproject.toml`, `uv.lock`, `.venv/`, and `manifest.json`
(`tag`, `commit`, `qemu_sha256`). A caller that pins a tag starts that entry's own command,
`$ZLKTR_BUILD_DIR/emulator/TAG/.venv/bin/zlktr-emu` (for an older tag, the names above),
and is then independent of what the main checkout holds. An entry is never changed once made: a new build is a new tag. With each tag go
its release asset's SHA-256 and its build.json's `commit`, which a caller pins. The main
checkout's build is the work in hand.

## Jog MCU probes

Use `./jog` from a source checkout. This offline harness is separate from
the tagged board binary. It provisions Python 3.13 and, for RT runs,
Unicorn 2.1.4 with uv. Exit zero means all requested checks passed.
Errors return nonzero. Private inputs remain local. Use trusted inputs
only. Callers pass paths relative to their own working directory.

| Arguments | Inputs and result |
| --- | --- |
| demo DEMO RECOVERY | Two Cortex-M7 ELFs, Arm GNU objcopy and a host C compiler (CC or zig cc). Run trial cases, stream the event log and compare the board SPI core at transfer N+2. |
| rt-stock DEMO RECOVERY | Also compare reset, input, replies and graphics with JOG_RT_IMAGE. Optional JOG_PREVIEW names a new host PNG. |
| trial DEMO RECOVERY | Use the trusted flat binary in JOG_TRIAL_BIN in place of DEMO and stream log words. |
| smoke ELF | Run the AN500 guest with qemu-system-arm. |
| verify-firmware ELF | Add the isolated AN500 comparisons. Requires JOG_RT_IMAGE, Arm GNU as, ld, nm and GDB. |
| fixture | Read the 842623-byte reference SDRAM region on stdin. Return only the replacement slot [0x6088,0x6898) on binary stdout. |
| verify-stream | Read a trusted 742372-byte compressed region on stdin and substitute it at [0x2278c,0xd7b70) in a private in-memory copy of JOG_RT_IMAGE. Compare stock and candidate boot, allowing only the expected fixture, then check original placement, decoding and PxP. |

Both binary inputs require exact EOF. JOG_RT_IMAGE names the hash-pinned
8 MiB LCD_RT.bin from firmware 1.26. No check requires a controller or
creates a deployment image. See [RT limits and hooks](spec/jog-rt.md).

## Surface monitor

From a source checkout with Python 3.13 and a host compiler (CC or zig cc),
run `./surface > surface.html`. Open the file locally. Add `--json` for
the same snapshots without the UI. Exit zero means replay succeeded.
Diagnostics go to stderr and failures exit nonzero. Treat all actual run
outputs as private. The [model and plan](spec/surface.md) define coverage.

* No arguments runs 84 generated observations. The controls select samples,
  step and play. The first three cover full, dim and a bad CRC on all links.
* `--frames` reads 1–600 JSON lines from stdin, up to 2048 bytes per line.
  One object per 50 ms tick. Values are wire-order hex including checks.
  Keys and byte lengths are erp 116, panel 20, mixer 96, jog-l 148, jog-r
  148. Optional mocks are lamps (24 post-check PNL data bytes) and gpio
  (two big-endian bytes, bits 0–11 for GPIO 158–165,112,114,115,116).
  An omitted source contributes no new data. An empty object advances
  time. Bad lengths and unknown keys fail. Refused checks hold the last
  commands. GPIO and lamps bypass SPI and do not affect link counters.
* `--run DIR` occupies **all five** MCU sockets of a running direct or
  boot --deck guest for 80 nominal 50 ms host intervals. Only use it on
  your own guest with those sockets free. It cannot share them with an
  input driver. It sends nothing. A late connection can miss ERP and
  panel requests, which QEMU emits only on change. Read at most 4096 bytes
  per ready socket per poll, retain a partial suffix, slide one byte
  after a failed check and keep the last aligned request per interval.
  CRC alignment can falsely lock. This intentionally loses intermediate
  events. No valid requests at all, a disconnect or a failed connection
  fails the command. Close sockets before compiling and rendering.

JSON contains mode, frames and a components inventory. Each component
names the part (null if unconfirmed), its logical parent, its replay mode
and optionally a bus or receiver. Stub means only an explicit mock can supply a value. Only interpret the
mixer level after at least one accepted mixer request. Each frame gives cumulative ok and bad
counts in the five-link order above, state and level for the mixer,
dsp reset state, the two decks (RGB intensities 0–255 plus dim, keys and
USB), keysDuty, wake, two jog triples (key mask, ring, backlight), panel
lamp fields and gpio. Missing deck, jog, panel and GPIO observations are
null. The panel field means CS2 lamps. Counts describe the replay only.

System state and link counts flank the controller at widths of 1100 px
and above. On narrower screens they move below playback, stacking at
650 px. Counts are cumulative for the replay. QEMU observations appear
separately in System when present.

The standalone SVG follows the same snapshots. Select a section to zoom,
**Full unit** to return, or **Section outlines** to hide the boundaries.
Hover a light to see its path, bit and state. **Signal detail** keeps the
original grouped readout. See the [faceplate mapping](spec/surface.md#vector-faceplate)
for provisional assignments and the distinction between location and source.

### Virtual time

Use `./surface --timeline --cold --json` with one JSON object per line.
Drop `--json` to scrub the same run in the browser. For example, save
these lines as input and check the jog ready transition and a 1 ns pulse.

```jsonl
{"at_ns":5999999999,"gpio":"0001","mock":{"adc":17}}
{"at_ns":6000000000,"gpio":"0000"}
{"at_ns":6000000000,"mock":{"adc":null}}
{"at_ns":7000000000}
```

* Same limits and wire fields as `--frames`. Every row needs an exact
  integer `at_ns` in 0…9007199254740991. Times are absolute, nondecreasing
  and local to one run. Ties keep input order. A timestamp alone advances
  deadlines. Legacy modes have a nominal `step_ns` of 50000000, explicit
  modes report null. Playback can skip painting intermediate rows.
  Step or inspect JSON for every transition.
* Default warm. Only timelines take `--cold`, starting at reset release.
  Optional `cont` drives ERP_CONT (boolean, initially false, held).
  Optional `inputs` maps erp, mixer, jog-l and jog-r to the input fields
  of replies in hex (32, 52, 20 and 20 bytes respectively, before checks).
  These enter the same core setters as the sockets. ERP includes the power
  switch at byte 27 bit 0. Panel echo is generated internally.
* A `mock` object drives any inventory stub or reset endpoint with a
  test-defined uint32 probe value. Omit to hold, send null to release.
  Read it back in `mock`. These signals are independent of physical
  outputs and never override DSP reset. Use `inputs`, `lamps` or `gpio`
  for functional stimuli. The inventory describes coverage of this replay,
  even where the full machine has a separate device model.
* Frames include ERP `power`, ERP_WRITE (`write`), logical `ready` after
  the row, and a `gated` mask (4 mixer, 8 left, 16 right) of attempts
  while busy. `reply` maps exchanges to model reply hex, up to 36 bytes
  on ERP. Gated attempts generate no reply or CRC count.

### Completed transfers

Use `./surface --events DIR --json` on your own machine with a free QMP
socket. It reads one window, then disconnects. An existing QMP owner can
instead read the same property directly. No MCU socket is used. The
read-only string `/machine` property `mcu-events` holds the latest 600
completed requests oldest first, one line per record, space separated.

```
ordinal virtual_ns supply_generation mcu-NAME accepted refused mosi_hex
```

Ordinal starts at zero per process. The first retained ordinal counts
overwritten events. Readers keep their own next ordinal, skip older
records and report a gap if the first exceeds it. Never join different
runs. Counts are per device immediately after processing. ERP retains
up to 256 bytes per nonempty period. Partial DMA frames enter history
only upon completion. Missed selects and bytes lost before ready have
separate machine counters.
`observed` carries seq, generation, link, ok, bad and hex from QEMU.
The other fields are a fresh warm replay at the observed timestamps.
A late window lacks initial state, pending inputs, side lines and prior
requests. Replay replies are predictions. Empty windows, internal gaps,
time reversals and supply changes within the window fail the command.

### Jog LCD timing experiment

Run `./surface --turns > turns.html`. The two gold markers compare a
slow forward/reverse gesture with normal playback. Step one simulated
display frame at a time. Browser playback may skip paints. Add
`--lcd-hz 30` to change the 60 Hz trial rate. This option also works
with `--timeline` and `--events DIR`, which otherwise retain event steps.
Use an integer from 1 through 240. At most 3600 display samples fit.

JSON retains all input `frames` and adds `lcd_hz` and `lcd`. Each display
sample has a virtual `at_ns`, a zero-based `source` (the latest event
through this deadline) and two `jogs` in left/right order. A local
status supplies `ms`, `degrees`, `seq` and `age_ns`. Null indicates no
position. The side panels show the source event's machine state, including
ready lines as of that event. Only LCD age advances between events.
A marker is hidden when the backlight is off. See the
[timing experiment](spec/surface.md#jog-lcd-timing) for assumptions.
