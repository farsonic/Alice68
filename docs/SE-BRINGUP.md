# The Macintosh SE board: the bring-up

**Experimental** (branch `experimental-se`). How Alice68 is being brought up on a Macintosh SE.
A Raspberry Pi on a classic PiStorm sits in the SE's 68000 socket. The Amiga lives in the Pi:
Emu68's JIT, chip RAM and the AGA chipset. The SE's own screen, keyboard, mouse, speaker and SCSI
become the Amiga's. It is chosen in `cmdline.txt` with `alice68.board=se`; without it, or with
`alice68.board=solo`, Alice68 is the Pi alone, as before. Each step below records what was tried,
what it showed and what was concluded. The newest step is at the end.

The SE's side comes from **Aurora68** (github.com/farsonic/Aurora68), which runs the Mac's own
ROMs on the same hardware. Its kernel already drives the SE's bus, the SE's screen buffer, ADB
through the SE's VIA, the speaker and SCSI. Those pieces are reused here as they are needed.

## The plan

1. **The bench.** The Pi 3 kernel runs on QEMU's Raspberry Pi 3, which shows its log and its
   screen. Done (step 5).
2. **The SE's screen.** The AGA picture is converted to 512 x 342 with one bit per pixel. Only
   the rows that change are sent. Done on the bench (step 6). Workbench boots from a floppy image
   (step 7) and fills the SE's screen line for line (step 8). The SE's own bus is next.
3. **The SE's bus.** The PiStorm protocol is enabled for this board only. One core owns the bus
   and writes the screen rows into the SE's RAM: at the top of RAM, 0x5900 bytes below the end
   (`$3FA700` with 4 MB), as Aurora68's `psmac_board_se.c` does.
4. **Input.** USB and Bluetooth keyboards and mice, as on the Pi 4. USB keyboards work on the
   Pi 3 kernel through FRF's TinyUSB host (step 9). Then the SE's ADB keyboard and mouse through
   its VIA (Aurora68's `psmac_adb.c`), fed into the virtual CIA and the mouse counters.
5. **Sound.** Paula's output through the SE's sound buffer and speaker (Aurora68's ASC path).
6. **HDMI** beside the SE's screen: a second screen for an RTG system. Alice68's HDMI card, a
   Zorro II board, and `videocoreiv.buffer` for PrismRTG (step 18). Bench-tested; not yet on the SE.
7. **SCSI.** An Amiga device for the SE's 5380, so the SE's own disks become Amiga drives.
   Read-only first: `alice68scsi.device` and `Alice68 SCSI` (step 23). Tested on the PC; not yet on the SE.
8. **Every Pi used so far:** 3B, 3B+, 3A+, Zero 2 W (the Pi 3 kernel), Pi 4 and CM4 (the Pi 4
   kernel).

## The bench

- Build the bench kernel with `BENCH=1 bash tools/build-alice68-se.sh` (add `USB=1` for the
  USB host).
- Make the bench's Workbench from your own disks with `tools/se-bench-disk.sh KICKSTART
  Workbench3_1_4.adf ModulesA1200_3.1.4.adf OUT.rom` (step 7). Use `OUT.rom` as `ROM=`.
- With `USBIN=1`, QEMU adds a USB keyboard and mouse. QEMU's monitor (`sendkey`, `mouse_move`
  on `LOGDIR/monitor.sock`) drives them.
- Run it with `ROM=kick.rom DTB=bcm2710-rpi-3-b.dtb tools/run-qemu-pi3.sh SECONDS`. The kernel
  log goes to `/tmp/alice68-bench/alice68.log`. A screenshot is saved every minute.
- The bench kernel (`ALICE68_BENCH`) differs from the Pi's in three ways:
  - Its log goes to the PL011, which is QEMU's serial port. On a Pi that UART is Bluetooth's.
  - Its log is not bit-banged on the GPIO.
  - It takes `bench.nosd`.
  - Its floppy drive turns eight times faster (step 7).
  - It logs the SE screen's and the floppy's counters every 10 seconds.
- The Kickstart and the device tree are your own, kept outside the repository. Kickstart is
  Hyperion's or Commodore's; the device tree is the Raspberry Pi firmware's.
- The PC test of the screen conversion is `tools/se-test/run.sh`.

## 1. Earlier work: a virtual A1200 of its own (2 December 2026)

Before this branch, the same aim was tried in a separate tree. That tree was Aurora68's Emu68,
built as upstream Emu68's PiStorm variant. Its PiStorm bus functions (`ps_read_8` ...
`ps_write_128`) were replaced by a small virtual A1200:

- chip RAM;
- the custom chips' register file;
- the two CIAs;
- Gayle's identity ($D0 at $DE1000).

What it showed, and what still holds for Alice68:

- **Chip RAM has to be mapped, not trapped.** With every access a data abort, Kickstart's 2 MB
  clear and test ran for minutes.
- **The reset overlay has to be in the map.** While CIA-A's OVL bit is set, the first 512 KB must
  show the Kickstart, read-only; when Kickstart clears the bit, they must show chip RAM. Without
  this, the CPU took its reset vectors from empty RAM.
- **The expansion-board list has to be reset at each reset** (`board = &__boards_start`).
  Otherwise autoconfig follows a null pointer.

With those three fixes, Kickstart 3.1.4 reached its display set-up: COP1LC $4020, BPLCON0 $0302,
DMACON $02D0. Nothing drew, though: there was no chipset behind the registers. The owner pointed
out that Alice68 already has a complete, tested chipset: AGA-PiStorm's core with FRF's
standalone machine. They asked for the SE to be an Alice68 board (`alice68.board=se`) on an
experimental branch instead, so the separate tree was retired.

## 2. Alice68's kernels with the bench's toolchain (2 December 2026)

Both kernels build from `next` (`5471311`) with the Arm GNU Toolchain 15.2 (big-endian):

| Kernel | Size | How it is built |
|---|---|---|
| Pi 4 | 5,132,320 bytes | `tools/build-alice68-pi4.sh`, with the PowerPC ROM left out (`EMU68_SKIP_PPC_ROM`): there is no PowerPC compiler here, and `ppc_enable` is off on Alice68 |
| Pi 3 | 4,972,576 bytes | `AGA_PI3=ON` (the VideoCore IV display lists), without USB |

## 3. The first run on QEMU's Pi 3: nothing (2 December 2026)

The Pi 3 kernel was run with the owner's Kickstart 3.1.4 (46.143) as the initramfs. It produced
no serial output and a blank screen. Alice68 writes its log by bit-banging a GPIO line, which
QEMU does not show.

## 4. A log on the PL011, and the first fault (2 December 2026)

A bench option was added: `ALICE68_BENCH` copies each log character to the PL011. Still nothing.
QEMU's monitor showed CPU 0 stuck at vector 0x200, with X0 = 0xF2201000. QEMU's exception log
(`-d int`) then showed the cause:

- the fault was a synchronous external abort at FAR 0xF2200028 (GPCLR0);
- it came from `bitbang_putByte`, writing the first log character;
- this happens before the peripherals are mapped.

A Pi ignores that write; QEMU faults. On the bench kernel the PL011 copy now waits for
`setup_serial()`, and the bit-banging is skipped.

## 5. The bench runs Kickstart (2 December 2026)

With the log visible, the whole boot could be followed:

- the splash came up;
- the chipset loop started on core 3;
- Kickstart started at $F800D2;
- Emu68's ROM board was configured, with its modules (68040.library, `alice68hdf.device`,
  brcm-sdhc.device);
- the screenshot showed Alice68's splash.

Two differences from a Pi come from the bench itself. The header says "Raspberry Pi 4", because
QEMU's timer runs at 62.5 MHz and the kernel tells the Pis apart by that frequency. Bluetooth
fails, because QEMU has no Bluetooth chip.

## 6. The SE's screen, on the bench (2 December 2026)

`src/alice/se/` holds the SE board:

- **`se_screen.c`** is host-independent; `tools/se-test` tests it on a PC.
  - It converts the AGA frame (0x00RRGGBB, 800 x 286, or 572 rows when woven from an interlaced
    screen's fields) to the SE's layout: 512 x 342, 64 bytes a row, 1 is black.
  - The picture is the Amiga's window (default 640 x 256 at 98,18: a PAL Workbench), scaled
    (`se.fit=scale`, the default) or pixel for pixel (`se.fit=crop`, `se.pan=X,Y`).
  - An 8 x 8 ordered dither keeps a still picture's bits the same from frame to frame.
  - It compares each frame with a copy of what the SE has and marks the rows that differ.
- **`alice_se.c`** holds the board option and the hand-over between cores.
  - Core 3 (the chipset loop) only publishes each finished frame (`aliceSeFrame`, next to
    `aga_video_present`).
  - Core 2, which serves the HVS and HDMI, converts the frame and sends the changed rows
    (`aliceSeService`).
  - This keeps the work off the chipset loop's timing. On the bench, the rows go to the Pi's frame
    buffer, in the middle, so the bench shows what the SE would show.

First run with `alice68.board=se`:

- Core 2 converted 12 to 13 frames a second under QEMU's emulation.
- The frame stayed Kickstart's first colour, $111: Kickstart was waiting in `brcm-sdhc.device`,
  which polls QEMU's SD controller for ever, with or without a card image.

Bench kernels now take `bench.nosd`, which leaves the SD drivers out of the ROM board.

Kickstart then went on:

- `alice68hdf.device` started and reported that the SD card is not available;
- the chipset showed its first frame;
- Kickstart drew its insert-disk screen.

On the SE's screen it is the boing ball, the copyright lines and the disk animation (only the
changed rows were sent, about 450 a second). Squeezed from 640 to 512 pixels, the small text is
soft; `se.fit=crop` shows it pixel for pixel.

**Then:** the SE's bus.

- The PiStorm protocol on for `alice68.board=se` only. Today FRF's standalone build stubs every bus
  access (`arm/frf_ps_stub.h`) and keeps CPU2 off the bus.
- The changed rows written to the SE's screen buffer.
- Alice68's bit-banged log moved off GPIO 14 on this board, since on a PiStorm that line belongs
  to the bus.

First on Aurora68's MAME bench (`macse_ps`), then on the SE.

## 7. Workbench from a floppy image (2 December 2026)

Alice68 boots a floppy image joined to the Kickstart (`cat kick.rom disk.adf`, README
"floppy.txt"). On the bench Alice68 inserted the Workbench 3.1.4 disk as DF0. After 400 s
Kickstart still showed its insert-disk screen.

Counters added to the bench kernel showed why:

- Kickstart armed disk DMA 45 times (DSKLEN). The motor ran and the sync word was found.
- No transfer ever finished. Each stopped with about 3,000 words still to go, when Kickstart
  wrote DSKLEN $4000 (DMA off).

Under QEMU the chipset runs about four times slower than real time; the disk turns with it.
Kickstart's disk timeouts run in real time, so trackdisk gave up before a track arrived. A Pi
keeps the chipset in real time. The bench kernel's drive now turns eight times faster
(`core/src/disk.c`, under `ALICE68_BENCH`). With that, 48 transfers finished and AmigaDOS ran
the disk's Startup-Sequence.

It stopped at "Please insert a volume containing LIBS:icon.library". On a 3.1.4 A1200 ROM,
`icon.library` and `workbench.library` are not in the ROM. An installed system has them in
LIBS: from the Modules disk; the Workbench floppy expects them there, and has 38 KB free.

`tools/adf.py` (standard library only, written from the documented AmigaDOS disk layout) lists,
reads, adds and deletes files on an ADF. `tools/se-bench-disk.sh` uses it to make the bench's
Workbench from the owner's disks, kept outside the repository:

- it removes the DataTypes classes, `printer.device` with its PostScript file, `bullet.library`
  and MultiView;
- it adds the two libraries from the Modules disk.

**Workbench 3.1.4 booted to its desktop.**

## 8. Fitting the SE's screen (2 December 2026)

Workbench cannot be narrower than 640 pixels, so 640 across must become 512. The first
conversion stretched a 640 x 256 screen to 512 x 342, averaged and dithered, and the small text
came out soft. `se_screen.c` now does three things:

- **`se.fit=scale`** (the default). Across, an SE pixel that covers two Amiga pixels takes the
  dark one if either is dark, so one-pixel strokes stay solid. Down, lines are taken 1:1 when
  there are 342 or fewer, centred; more are reduced the same way. The old fill is
  `se.fit=stretch`.
- **`se.tone=mac`** (the default). Luminance 48 and below is black, 160 and above white, and
  what lies between is dithered. Workbench's grey desktop comes out white, its blue a light grey,
  and black text stands out as on a Mac. `se.tone=linear` is the plain dither.
- **The window follows the screen.** It is the screen's own display window, taken once it has
  held for 25 frames: a requester does not move it, a new screen mode does. `se.window=` fixes
  it instead. The real Workbench window starts at x 114; the default guessed 98.

The SE's 342 lines are the last part. Workbench's screen mode is set to PAL High Res Laced
at 640 x 342 (ENVARC:Sys/screenmode.prefs, written by `tools/se-bench-disk.sh`). Its 342
interlaced lines are the SE's 342 rows, and the interlace flicker never reaches the SE.

The first try showed only one field (171 lines). The core weaves the two fields into one frame
only with its flicker fixer on (`aga_set_weave`), so on the SE board core 3 turns it on.
**Workbench now fills the SE's screen line for line**, with its text sharp. `tools/se-test`
checks each rule.

## 9. USB keyboards on the Pi 3 kernel (2 December 2026)

FRF's EMU68AGA layer has a TinyUSB host for the Pi 3's own USB controller (DWC2), which was its
first target. `USB=1 tools/build-alice68-se.sh` builds it into the Pi 3 kernel. QEMU's Pi 3
emulates the same controller, so the bench can carry a USB keyboard and mouse (`USBIN=1`).

TinyUSB found both and the kernel reported "USB input ready". Through QEMU's monitor:

- Right-Amiga+E opened Execute Command;
- `newshell` opened an AmigaShell;
- `dir sys:` listed the disk.

Each key goes through the DWC2, TinyUSB and FRF's keyboard code into the virtual CIA, as on a
real Pi 3. One screenshot caught a Shell scroll half-done: QEMU is slow enough to catch the
blitter mid-way, and the next frame put it right.

**Next:** the mouse on the bench, then the SE's bus (the screen into the SE's memory, then ADB).

## 10. The SE's bus: the screen into the SE's memory (2 December 2026)

On a Pi, `alice68.board=se` now sends the changed rows over the PiStorm into the SE's screen
buffer. Core 2 is the only core on the bus. It takes the bus when the first picture is ready,
after the boot's own use of the pins (`seBusStart` in `alice_se.c`):

1. The log stops being bit-banged on GPIO 14, one of the PiStorm's data lines
   (`alice_gpio_log_off`, read by `support_rpi.c`). The log still goes to the splash and to the
   USB card's log ring.
2. Emu68's own set-up of the classic PiStorm runs: `ps_setup_protocol`, the state machine reset,
   a reset pulse. FRF's standalone start leaves these out.
3. One read at $400000 moves the SE's ROM overlay away and puts its RAM back at 0, as Aurora68's
   `se_overlay_off` does.
4. A test word is written to the screen buffer and read back. The log says whether the SE
   answered.
5. Each changed row is 32 word writes to the screen buffer, 0x5900 bytes below the top of the
   SE's RAM (`se.ram=1024|2048|2560|4096`, default 4096, as Aurora68's `mac.seram`).

Bench kernels keep drawing into the Pi's frame buffer instead. **None of this has run on an SE
yet**; the steps are Aurora68's, which do.

### Trying it on the SE

The SD card (FAT):

- **The Raspberry Pi 3's firmware:** `bootcode.bin`, `start.elf`, `fixup.dat` and
  `bcm2710-rpi-3-b.dtb` (or `-b-plus`, `-3a-plus`, `bcm2710-rpi-zero-2-w.dtb`).
- **`kernel8.img`:** from `USB=1 bash tools/build-alice68-se.sh` (`dist/se/kernel8.img`).
- **`config.txt`:**

  ```ini
  kernel=kernel8.img
  arm_64bit=1
  disable_splash=1
  initramfs kickwb.rom followkernel
  ```

- **`cmdline.txt`:** `alice68.board=se` (and `se.ram=2560` for a 2.5 MB SE).
- **`kickwb.rom`:** your Kickstart and the Workbench floppy joined. Use
  `tools/se-bench-disk.sh` for a Workbench that fits the SE's screen. Plain
  `cat kick.rom Workbench.adf` works too, at 640 x 256 with a black band above and below.

What should happen:

- The SE's screen shows Kickstart's insert-disk picture, then Workbench.
- HDMI, if a screen is attached, shows the same.
- A USB keyboard and mouse on the Pi drive it.

What might not:

- **The compiler.** Aurora68's notes record that a kernel built with a newer GCC failed on an SE
  while the GCC 13 build worked (27 November 2026, cause unknown). Alice68 needs GCC 15, because
  GCC 14 miscompiles its vector code. If the Pi starts but the SE shows nothing, this is one
  suspect.
- **The test word.** If its read-back fails, the bus or the memory size is wrong.

## 11. The first boot on the SE, and a log on the card (2 December 2026)

The owner's first card had only Alice68's files, without the Pi's firmware (`bootcode.bin`,
`start.elf`, `fixup.dat`, the device tree). The Pi 3B did not start: its green light never
flashed. With the firmware added, the Pi 3B in the SE booted Alice68. A photograph of the HDMI
screen shows the splash:

- video ready, Kickstart loaded, 68K running, USB ready;
- `alice68hdf.device` reading the card through `brcm-sdhc.device`.

So the kernel built with GCC 15 runs on this hardware. But the splash never handed over to the
Amiga's picture, and the SE's screen stayed dark.

There is no serial line on the SE: GPIO 14/15 are the PiStorm's data lines. The splash shows
only the start. So, as in Aurora68 (`mac.logsave`), the kernel now saves its log on the boot
card. `src/alice/se/se_card.c` is ported from Aurora68's `psmac_card.c`:

- the BCM2835 sdhost driver and a small FAT16/FAT32 writer;
- `alice68.log` in the card's root, made once and rewritten in place every 10 seconds
  (`alice68.logsave=S`);
- in the file, the boot's first 48 KB, then the latest 80 KB, with secrets (`wifi.psk`, keys,
  tokens, Bluetooth link keys) as `***`.

It runs on CPU1, a sector at a time. CPU2's PiStorm calls have no time limit, and if the SE's bus
hangs, CPU2 waits for ever. CPU1 also writes a heartbeat every 5 seconds: chipset frames, frames
converted, rows sent, the window, and which step of the bus set-up CPU2 has reached. While the
log is written the card is the kernel's: on the SE board AmigaOS's SD drivers are left out of
Emu68's ROM board (`se.sd=amiga` keeps them, and then nothing is written).

On the bench (QEMU's Pi 3 with a 64 MB FAT16 card image), `alice68.log` appeared after the first
10 seconds and grew with each save. It held the boot from Alice68's option line on, and 31
heartbeats over 150 seconds.

### The first alice68.log from the SE (2 December 2026)

The owner's run wrote a 200-line `alice68.log`:

- **The SE's bus works.** The bus set-up passed every step. The first cycle read $B2E3 at
  $400000, the start of the SE ROM's checksum (B2E362A8); a Macintosh ROM begins with its
  checksum. The test word in the screen buffer read back as written.
- **The first frame went to the SE.** All 342 rows were sent.
- **Then nothing changed.** For the next 80 seconds the chipset made 50 frames a second and core 2
  converted most of them, but no row changed and HDMI never left the splash.
- **Kickstart stopped drawing.** After `alice68hdf.device` started, the bench went on to "first AGA
  frame on HDMI". The SE never did: Kickstart got no further than that, or did not turn a display
  on.

The heartbeat now has a second line, `[SE] amiga:`, with the Amiga's side:

- DMACON, BPLCON0, the copper's position and COLOR00;
- the floppy's counters (DSKLEN writes, transfers done, motor lines, drive line changes, drive
  status reads), now kept on every standalone kernel, not only the bench.

**Next:** the owner's run with this kernel.

**What the kernel does to the SE, for the record** (the owner asked that nothing be put at risk):

- one read of the ROM's space at $400000;
- writes to the screen buffer, which is plain RAM;
- one reset pulse at start-up, as the 68000's RESET instruction gives.

The VIA, the IWM (no motor or head movement), the 5380, the sound buffer and the clock chip are
not touched, and the PiStorm's CPLD is never programmed (FRF's standalone start leaves
`ps_cpld_load` out). Anything that will touch the SE's chips (ADB through the VIA, the speaker,
SCSI) is to be said first and to follow what Aurora68 already does on this SE.

## 12. The test card on the SE, and a floppy that boots at real speed (2 December 2026)

The second `alice68.log` from the SE answers the question of the first:

- **The floppy is being read.** Track transfers went 3, 19, 37 ... 225 over a minute, about four a
  second, a real drive's speed, with the head stepping and the drive's status polled.
- **The display stays off meanwhile.** DMACON has no bitplane DMA, BPLCON0 0 planes, COLOR00 $111.
  AmigaOS shows nothing while a floppy boots until a screen opens, so the SE showed black and HDMI
  kept the splash.
- **The bench hid it.** Its drive turned eight times faster, and a Workbench 3.1.4 floppy boot at
  real speed takes minutes.

With the next kernel the SE showed the test card for 5 seconds, then black: **the SE's screen and
the writes to it work on the hardware.**

`floppy.speed=N` (1-8, `core/src/disk.c`) now makes the virtual drive N times faster on any
kernel. trackdisk only waits for its tracks, so faster is safe for AmigaOS; custom game loaders may
mind, so it stays off unless asked for. Bench kernels default to 8.

## 13. Workbench on the SE (2 December 2026)

With `floppy.speed=8` the owner's SE booted Workbench 3.1.4 from the floppy image. It showed on
the SE's own screen at 640 x 342 interlaced, fitted to 512 x 342, and a **USB mouse on the Pi 3B
moved the pointer**. The owner found it slow; the floppy is the likely part, since every program
loads from it.

So the owner's disks now also make a hardfile. `tools/mkhdf.py` (standard library only) writes a
single-partition FFS image in WinUAE's geometry, the one `alice68hdf.device`'s `hdf_single`
expects:

- 1 surface, 32 sectors, 2 reserved blocks, the root at (2 + blocks - 1) / 2;
- the floppies' trees copied with their protection bits and dates, files added from the PC;
- with `--check`, every file read back and compared, and the bitmap counted.

The 32 MB `Workbench.hdf` holds Workbench, the A1200 modules, Fonts, Locale, Extras and the
640 x 342 screen: 430 files, all read back as written. It boots with `hdf.boot=Workbench` and
Kickstart alone as the initramfs. With `se.sd=amiga` the card goes to AmigaOS (read-only on the
Pi 3), and that boot writes no `alice68.log`.

The SE's ADB mouse does not move the Amiga's pointer: nothing in the kernel talks to the SE's ADB
yet. **Next:** an ADB host in the kernel. It will poll the SE's mouse and keyboard through the
SE's VIA, as the SE's ROM does, and feed the Amiga's mouse port and keyboard. What it touches on
the SE:

- VIA port B bits 4-5 (the ADB state lines; the other bits keep their direction and value);
- the VIA's shift register, ACR's shift mode, and the shift register's interrupt flag.

It is to be written and tested first against Aurora68's model of the SE's transceiver
(`tools/adb_test.c`) and its record of how the ROM drives it (docs/08 item 151).

## 14. The SE's ADB keyboard and mouse (2 December 2026)

The hardfile boots Workbench in seconds on the SE (the owner: "that boots fast").

`src/alice/se/se_adb.c` is an ADB host for the SE's own keyboard and mouse. It drives the SE's
transceiver through the VIA the way the Mac ROM does (Aurora68's docs/08 item 151):

- Talk register 0 to the mouse (3) and the keyboard (2) in turn, every 6 ms, from core 2;
- the data states read until the transceiver's line ends them;
- an answer the transceiver autopolled while idle read as the last device's.

The mouse's 7-bit deltas and button go to the Amiga's mouse port (`aga_virtual_mouse_update`).
The keyboard's ADB codes become HID usages (the inverse of Aurora68's tested table) and boot
reports, the path Bluetooth keyboards take; Caps Lock's lock is a press and release each way.

It touches VIA port B bits 4-5 (made outputs, the other bits kept), the shift register, ACR's
shift bits (the timer bits kept) and IFR bit 2. `se.adb=off` turns it off. After ten polls in a
row the transceiver does not clock, it polls once a second and says so. The heartbeat has an
`[SE] adb:` line with its counts.

`tools/se-test/run.sh` now also runs `adb_test.c`: the host against Aurora68's model of the VIA
and transceiver, with a real keyboard and mouse behind it, in three variants (plain, MAME's
model, a real transceiver's idle event). The scenes cover nothing to say, mouse movement and
button, keys and modifiers, the autopoll's answer while idle and a service request. All 34
checks pass.

## 15. The pointer jumped down; the hardfile was write-protected (2 December 2026)

With the ADB kernel the owner found the pointer moving up but jumping down by itself, with the
SE's ADB mouse and with the USB mouse alike. The USB mouse had been right before the ADB host
existed, and both feed the same counters, so the ADB host was the likely source. It went back
to the transceiver's idle state after every poll. In the idle state the transceiver repeats the
last Talk by itself (the autopoll), every 11 ms against the host's 6. A real transceiver's
autopoll answer begins with the command itself, which crossed the host's next command; read as
mouse data, the mouse's command $3C is "button down, 60 down".

The Mac ROM never returns to idle after data: it sends the next command from the data state.
The host now does the same after its first command, so there is no autopoll and nothing to
cross. The model test checks it: no autopoll event, no crossed command (37 checks). The first
80 answers are logged raw (`[SE] adb raw:`) for a run with the log on the card. `se.adb=off`
leaves the SE's ADB alone, should it still misbehave.

Workbench complained that its disk was write-protected. On the Pi 3, `brcm-sdhc.device` gives
the whole card read-only by default. `dtoverlay=sdhc,unit0=rw` in `config.txt`, with
`overlays/sdhc.dtbo` on the card (built with the kernel), makes the hardfile writable.
`alice68hdf.device` writes only inside the hardfile's own clusters, never the FAT.

## 16. The ADB trace from the SE: the command read back as data (2 December 2026)

The owner photographed the trace on the HDMI splash (a hardfile boot, so not on the card). Every
transaction looked the same:

    cmd 3c:  c0h07  d1h3c  d2Lff  d1Lff

The command went out (its flag, line high). Then the first "data" byte was $3C, the command
itself, with the line high, followed by the transceiver's real time-out: line low, $FF. The
host had not cleared the shift register's flag after the command. The first data state found
that flag at once and read the command, still in the shift register, as the first byte. For
the mouse, $3C is "button down, 60 down" on every poll: the clicking, the pointer dropping to
the bottom even under the USB mouse, and no real ADB mouse at all. For the keyboard, $2C is the
/ key.

Aurora68's model sets the flag and the data byte at the same moment as the state change, so it
could not show this. The host now clears the flag after the command and before each data state.
The test's copy of the model counts a data state entered with the flag still set: it fails the
old host in all three variants and passes the new one (40 checks).

## 17. The second trace: no byte after the command (2 December 2026)

With step 16's fix the USB mouse was right again, but the ADB mouse still did nothing. The trace:

    cmd 3c:  c0h07  t1L00

The command went out, then the first data state never got a flag. The fix had cleared the flag
by writing the IFR. On the 6522 that clears the flag but does not restart the shift register's
bit counter: only reading or writing the shift register does. The counter had already finished
its eight bits on the command, so in the data state it never counted another byte.

The host now does what Linux's via-macii does after a command: the ACR to shift-in, one read of
the shift register (which clears the flag and restarts the counter), then the data state. It does
the same after the idle state's own byte and after SendReset, and no longer writes the IFR between
data bytes (each byte's read of the shift register already re-arms it). The only IFR write left
is the one at start-up. What the next trace should show: with nothing touched, `c0h07 d1L..`
(the transceiver's time-out); with the mouse moved, `d1h.. d2h..` with its two bytes.

## 18. HDMI as a second screen: Alice68's HDMI card and videocoreiv.buffer (2 December 2026)

The owner wants PrismRTG's Workbench on HDMI and the chipset's picture on the SE. With
`se.hdmi=rtg` (step 15) HDMI only showed the splash: PrismRTG never took it. Its
`videocore.buffer` says why in its own strings: "not a VideoCore VI (Pi 4): leaving it to
VideoCore.card". The SE's Pi is a 3B, a VideoCore IV.

**The card.** HDMI is now a graphics card on the Amiga's bus, as the owner asked: a 64 KB
Zorro II I/O board, manufacturer `0x6d73`, product `0x6c`, serial "HDMI" (`alice_hdmi.h`,
`se/se_hdmi.c`). Kickstart configures it like the USB and network cards. The picture memory is
not on the board: it is the VideoCore memory Emu68 already reserves (`vc4.mem=`, 32 MB by default
on the SE board), at the same address for the 68k and the ARM. The board tells the driver where
that memory is, how big the display is and which formats it shows. The driver writes which
surface to show and the pointer: a request with a sequence number, odd while it is being
written. Once a chipset frame, core 3 reads it (`aliceHdmiFrame`, called first thing in
`aga_video_present`). While a surface is asked for, `aga_video_card` (arm/aga_hvs.c) builds the
VideoCore IV display list in place of the AGA picture's. It uses the same two lists and the same
switch as the AGA picture, so the two hand HDMI to each other like one owner. The list is one
plane, unity or scaled to the display (whole display, its shape kept, or whole multiples), with
the pointer as a second plane with its own alpha. Core 3 never waits for the HVS: when the last
list has not been taken yet, the change waits for the next frame. The kernel scans out only the
card's own memory: a request outside it is refused and logged.

Formats: A8R8G8B8 (memory bytes A,R,G,B, the order the AGA picture already uses on the Pi 3,
measured), plus B8G8R8A8 and R5G6B5PC with Linux vc4's pixel orders (not yet seen on a screen).
No 256-colour mode: PrismRTG puts the Workbench in true colour.

**The driver.** `amiga/hdmi/videocoreiv.c`, `videocoreiv.buffer`: PrismRTG's framebuffer-driver
interface (its SDK's `framebuffer.h`, version 3). FBOpen finds the board with FindConfigDev and
offers the display's own mode first, then the usual sizes that fit, scaled. FBShow,
FBSetCursor/FBMoveCursor (64 x 64), FBWaitVBlank (the board's frame counter) and FBGetDisplay
are implemented. Drawing is left to PrismRTG. The driver touches no VideoCore register and makes
no mailbox call. PrismRTG finds it through `ENVARC:PrismRTG/CardDriver`
(`LIBS:VideoBuffers/videocoreiv.buffer`).

**Two screens.** By default the driver does not offer FBCAP_PASSTHRU. When a chipset screen comes
to the front, HDMI keeps the card's screen and the SE shows the chipset's: two monitors.
`hdmi.mirror` in `cmdline.txt` gives HDMI back to the chipset's picture instead, as on a
one-monitor Amiga. `hdmi.cursor=off` drops the pointer plane (PrismRTG then draws the pointer
itself). `hdmi.cache=off` maps the card's memory write-through, as before step 21.
`hdmi.card=off` takes the board off the bus.

**On the bench.** QEMU's Pi has no HVS, and its timer says VideoCore VI. Bench kernels build the
list anyway, into nothing. The proof is the card's memory instead: dumped with QEMU's `pmemsave`,
it held PrismRTG's Workbench at 640 x 480 in true colour. The floppy has room for PrismRTG once
ARexx, Ed, Clock, More, DiskCopy and Format are taken off. `floppy.rw` (new, any kernel) makes the
floppy from the card writable, with the writes kept in memory. Without it PrismRTG stopped at
"Workbench3.1.4 is write protected" (its first-boot mode check writes ENVARC).

The first runs ended in a "Program failed (#8000000B)" alert from PrismRTG right after FBOpen. A
control run with PrismRTG's own `memory.buffer` worked, so the cause was in this driver.
Disassembled, PrismRTG 0.3.1 formats "framebuffer %s (%s), interface %ld, caps %lx, ..." into a
160-byte buffer on its stack. The device name "VideoCore IV (Raspberry Pi 3), Alice68 HDMI card"
made the line longer than that and overwrote the return address. The name is now "VideoCore IV
(Pi 3)". The overflow itself is PrismRTG's, worth fixing there. Calling the host's `FBT_Log`
function was dropped too: called from the driver, PrismRTG's code would run with the driver's
registers.

What only the SE can show: the display list on a real VideoCore IV (the plane, the scaled path,
the pointer plane), the colours of the 16-bit and B8G8R8A8 formats, and the speed.

## 19. Both screens at once: the SE as the HDMI card's second display (2 December 2026)

With step 18 the owner had Workbench on HDMI and a black SE. That is how an Amiga with a graphics
card behaves: the Workbench screen is on the card, and the chipset has nothing to show. The owner
expected both screens to be live. The owner also found that ScreenMode was missing from the
hardfile: it was the Workbench floppy with the other disks in drawers, not a hard-disk install.

**One Workbench over two screens.** PrismRTG can span one screen over two displays. Its strings
and code show how. `ENV:PrismRTG/SecondDisplay` (or a list in `PrismRTG/Displays`) names a
driver as `path,unit`, optionally followed by `left`, `above`, `below` or `at X Y` (right is the
default). PrismRTG opens that unit with FBOpen. It accepts the unit when it can show memory outside
its own (FBCAP_ANYMEMORY), or when its fd_Memory is the first display's. It then adds a mode named
"WxH 2 displays" (ID `0x503F1000` plus the format class, `0x503F1303` for true colour). It also
adds the second display's own modes (`0x5040xxxx`). The extra display is shown with
**FBShowPlanes**, one plane: the screen's bitmap, its fs_OffsetX set to where that display's part
begins.

So the SE's screen is now **unit 1** of `videocoreiv.buffer`: "Macintosh SE", 512 x 342, A8R8G8B8
only, the same memory as HDMI (unit 0), with FBCAP_PASSTHRU and a pointer. Its request is a second
block on the HDMI card (`AH_OFF_REQ_SE`, pointer image at `AH_OFF_CURSOR_SE`). Core 2, which makes
the SE's picture, takes that part of the card's memory in place of the chipset's frame (`aliceHdmiSeView`). A8R8G8B8
words are the 0x..RRGGBB words the converter already reads (the alpha byte is ignored), so the
same tone mapping and dither apply. The pointer is drawn in afterwards: its pixels with more than
half alpha, black or white by brightness. When PrismRTG shows nothing there (FBShow(NULL)), the SE
shows the chipset's picture again, so a game's screen still comes up on the SE.

On the bench (HDMI 640 x 480): with `SecondDisplay` set to `LIBS:videocoreiv.buffer,1` and the
Workbench in mode `0x503F1303` at 1152 x 480, PrismRTG showed 640 x 480 on HDMI from a 4608-byte
row. It then called FBShowPlanes on unit 1: surface 1152 wide, fs_OffsetX 640. The SE's screen
showed the right end of the Workbench title bar, the depth gadgets and the window's scroll bar, in
black and white. Not yet tried, because the bench has no mouse: the pointer crossing to the SE.

**A real install.** `tools/mkhdf.py` now merges trees: folders merge, and a file that is already
there stays (logged), so items given first win. The hardfile is now built like the Installer's
result:
- Workbench and Extras merged in the root, which brings ScreenMode and the other preferences
  editors, Tools, `L:` handlers and Ed;
- the Storage disk as `SYS:Storage`;
- the PAL and NTSC monitors in `DEVS:Monitors`;
- the A1200 modules' icon.library and workbench.library;
- Fonts and Locale;
- the Install disk's `Startup-HardDrive` as `S:Startup-Sequence`;
- PrismRTG, with `CardDriver` and `SecondDisplay` set in `ENVARC:PrismRTG`.

After PrismRTG's first boot (Workbench on HDMI at the display's own size), the "WxH 2 displays"
mode in ScreenMode spreads the Workbench over both screens.

The owner's ScreenMode showed no 2432 x 1080 mode, and it was not supposed to. The HDMI screen
had come up at 1824 x 984: `config.txt` lacked `disable_overscan=1`, so the firmware kept an
overscan border. The two-display mode was therefore 1824 + 512 = 2336 x 984. PrismRTG names it
"2336x 984 32bit BGRA", like its other modes, not "2 displays". Its only 32-bit format on the
list is called BGRA, so the SE's unit now takes B8G8R8A8 surfaces as well. The converter
byte-swaps them to 0x..RRGGBB (`SeSource.bgra`, with a test that a B8G8R8A8 picture gives the
same bits as the A8R8G8B8 one).

The owner's next try ended with HDMI garbled and the SE dark. The bench at the owner's size (QEMU's
framebuffer at 1920 x 1080, `QEMUARGS` in `tools/run-qemu-pi3.sh`) asked for the right things: HDMI
1920 x 1080 unscaled from a 2432-wide screen (9728 bytes a row), the SE 512 x 342 from x = 1920. So
the fault is the real Pi's, and its log is needed, which a hardfile boot does not write to the card.
The kernel's log now also goes into a 28 KB ring on the HDMI card (`AH_OFF_LOG`), which a 68k reset
does not clear. `C:HDMILog` (`amiga/hdmi/hdmilog.c`) prints it with the card's state and both
requests. After a bad screen: Ctrl-Amiga-Amiga, Shift held while booting, `HDMILog TAIL`. Checked on
the bench, run from the boot Shell. The kernel also no longer shrinks a surface larger than the
display: the VideoCore IV's scaler takes a source only as wide as its line buffer, so such a
surface is shown 1:1 from its corner instead.

## 20. PrismOS on the SE's hard disk (2 December 2026)

The owner sent PrismOS 0.3.2, PrismRTG's larger sibling: its own intuition.library (NewIntuition,
put into memory by PrismLoadModule and a reboot), PrismDesktop, PrismPrefs and Prefs/Screens. Its
framebuffer interface is PrismRTG 0.3.1's (`framebuffer.h`, version 4), so `videocoreiv.buffer`
(version 3: HDMI as unit 0, the SE as unit 1) works with it unchanged. Its settings moved from
`ENV:PrismRTG/` to `ENV:PrismOS/` (`CardDriver`, `SecondDisplay`, `Displays`). Its videocore.buffer
is for the Pi 4 and steps aside on a Pi 3.

`tools/se-workbench-hdf.sh AMIGAOS-DIR OUT.hdf [PrismOS.zip]` now makes the SE's hard disk in one
step: AmigaOS 3.1.4 laid out as its Installer would, Alice68's `C:HDMILog` and
`LIBS:VideoBuffers/videocoreiv.buffer`, and PrismOS installed as its own PrismOS-Install installs
it (the same files in the same places, the User-Startup block, NewIntuition, PrismDesktop and the
exec accelerator switched on), with `ENVARC:PrismOS/CardDriver` naming `videocoreiv.buffer` and
`SecondDisplay` its unit 1. The package is also kept as `SYS:PrismOS-Package` (to update or remove
PrismOS from the Amiga). The disks and PrismOS are the owner's and stay out of the repository.
`tools/adf.py` gained `mkdir` for the bench floppy.

On the bench (a cut-down floppy: NewIntuition, PrismLoadModule, videocoreiv.buffer, the spanning
mode 2432 x 1080 saved, QEMU at 1920 x 1080), the first boot loaded NewIntuition and the machine
reset once, as PrismLoadModule does. In the new session NewIntuition opened the HDMI card and its
unit 1, showed 1920 x 1080 on HDMI from the 2432-wide screen, and called FBShowPlanes on the SE:
512 x 342 from x = 1920, with the pointer set on HDMI. The SE showed the right end of the
Workbench. Not tried on the bench: the whole hard disk (the bench boots floppies only), and the
SE itself.

## 21. Where the SE lies, a faster screen, Macintosh windows (3 December 2026)

The owner's run of PrismOS with the pointer patch (newintuition-se-pointer.patch, now in PrismOS
0.3.3): the pointer reaches the SE and screens can be dragged between the displays. Four requests
followed: the pointer to land at the same height in percent on the other display, as on the Mac; the
SE's place from the Displays settings to be honoured; a window look that suits the SE's black and
white; and window redraws on HDMI, which were very slow.

**The SE's place and the pointer** are NewIntuition's (a patch for PrismOS, sent to its author).
The spanning mode had the second display always to the right, top-aligned. It now follows the
Displays line (right, left, above, below, or `at X Y`, touching the first display): the screen is the
rectangle around both displays, each display shows its own part (`fs_OffsetX`/`fs_OffsetY` on both),
and the pointer crosses the edge between them at the same proportion along it. Displays settings
apply at the next start. With the SE above HDMI, the bench showed the SE's part at the start of the
screen and HDMI's 342 rows further down.

`videocoreiv.buffer`'s guess for callers that give no offset (the SE beside HDMI's part) is made
only when `fs_Screen` is NULL as well: NewIntuition and PrismRTG set it with the offsets, and with the
SE above HDMI the SE's offset is 0,0.

**Macintosh windows on the SE.** `framebuffer.h` gains `FBCAP_MONO` (bit 17): a display that shows
black and white only. The SE's unit says it. NewIntuition draws windows that are mostly on such a
display as a Macintosh does (a striped title bar, square close and zoom boxes, the grow box, hollow
scroll arrows), in black and white, and switches when a window is dragged across.

**The slow redraws.** Emu68 maps the card's memory write-through. The Pi 3's Cortex-A53 treats
write-through memory as not cacheable, so every read the RTG system makes of its screen (copying a
window, blending, an XOR frame) went to memory, one bus transaction at a time. The memory is now
mapped write-back cached for the 68k, and core 3 cleans the part HDMI shows out of the caches once
a chipset frame (`dc cvac` by address, which reaches every core's cache), before the HVS reads
it. Core 2 reads the SE's part through the same mapping and sees the caches. `hdmi.cache=off` in
cmdline.txt goes back to write-through. The board reports how long the clean takes
(`clean_us`, `clean_max_us`); `C:HDMILog` prints it, and `HDMILog SPEED` measures the 68k reading
and writing the card's memory next to other memory, for comparing the two settings. QEMU models no
caches, so only the SE can show the speed and the clean's cost.

## 22. Sharp buttons and icons on the SE (3 December 2026)

The first look at the Macintosh windows on the SE: the title bars were right, but the buttons and text
fields inside kept their Amiga bevels. A bevel's light edge is white on a black and white display, so
each button showed only its bottom and right edges. And icons came out as checkerboards: the SE's
conversion dithers every mid tone through an 8 x 8 Bayer matrix.

**Buttons, fields, requesters, scroll bars** (NewIntuition, sent to PrismOS's author): in a window
drawn the Macintosh way, frameiclass draws a push button as a black rounded rectangle (bold while
pressed), and a recessed box, a text field and a drop box as one black rectangle, white inside; the
frame box stays the same, so layouts do not move. System requesters get a white background instead
of the light dither; scroll-bar knobs are white with a black outline on the grey track.

**Icons and text: no dither for the HDMI card's SE part.** The PrismOS desktop reaches the SE pixel for
pixel, so there is nothing to average and a dither only blurs. The SE part is now cut to black and
white at luminance 140 (`SE_TONE_CRISP`): Workbench's grey $AAA white, the dark grey $666 black, and the
blue $68B black, so a selected line's white text stays readable on it, as a Macintosh inverts a
selection. The chipset's picture (games, the boot) keeps the dithered Mac tone. `se.cardtone=dither` in
cmdline.txt gives the card's part the dither back. `tools/se-test` checks both.

**Build note:** the card's Pi 3 kernel is `USB=1 bash tools/build-alice68-se.sh`. Without `USB=1` there
is no USB host, and the SE's ADB keyboard is silent too: its key reports go through the USB keyboard
code (`frf_native_usb_keyboard_boot_report`, a weak symbol, absent then). The ADB mouse is not affected.

## 23. The SE's SCSI disks, read-only (3 December 2026)

The owner: "next up is to get the scsi chip working", reading first, writing only when the owner
says so. The SE's NCR 5380 is on the SE's bus, and core 2 is the only core on it (step 10), so the
kernel runs the chip and AmigaOS asks it through a board, as it asks the HDMI card (step 18).

**The card.** `se_scsicard.c` offers a 64 KB Zorro II I/O board (manufacturer 0x6d73, product 0x6d,
serial "SCSI", `alice_scsi.h`) on the SE board only. It carries one SCSI command at a time: the driver
writes the command and adds one to `req_seq`; core 2 sees it on its next pass, after the ADB poll,
runs the command, writes the result, the status byte and the data read (at most 8 KB a command), and
sets `done_seq`. The heartbeat has an `[SE] scsi:` line with its counts; each kind of failure
(device, command, result) is logged once.

**The chip** (`se_scsi.c`, host-independent). Arbitration as ID 7, selection without ATN, as the SE
ROM's SCSI Manager selects, a 250 ms selection timeout, then the phases by programmed I/O, one byte
at a time with REQ and ACK in the initiator command register, until bus free. What it touches on the
SE, and nothing else:

- the 5380's eight registers, read at `$5FF000 + reg * 16` and written at `$5FF001 + reg * 16`
  (Aurora68's `SE_SCSI_RD`/`SE_SCSI_WR`);
- **not** the pseudo-DMA window at `$5FF200`: the SE's BBU holds DTACK there until the 5380 raises
  DRQ, and core 2's bus calls have no time limit, so a DMA access at the wrong moment would hang the
  bus for ever;
- **not** the 5380's interrupt or VIA port B bit 6 (the SE's SCSI interrupt enable): everything is
  polled, and every wait has a deadline.

A bus reset (RST held 30 us, then the 250 ms the standard gives the devices) is made only when a
device stops in the middle of a command (no REQ within the command's timeout, 10 s by default) or
asks for a phase the command does not have (data out on a read).

**Read-only.** The kernel runs only TEST UNIT READY, REQUEST SENSE, INQUIRY, MODE SENSE (6 and 10),
READ CAPACITY, READ (6, 10 and 12), READ TOC and START UNIT without eject, with no data out
(`seScsiAllowed`). Any other command is answered "refused" without a single access to the chip;
`write_ok` in the card's header is 0. `se.scsi=off` in cmdline.txt leaves the 5380 alone altogether.

**A bus with nothing on it.** Before the first command, and again while it floats, the bus is tested
as Aurora68 tests it (its docs/08 item 70): the mode and initiator command registers cleared, so our
5380 drives nothing, then eight readings 250 us apart. BSY or SEL asserted at every one means nothing
is on the bus, or there is no terminator; the 5380 is then left alone, and the driver says so.

**AmigaOS.** `alice68scsi.device` (DEVS:, `amiga/scsi/alice68scsi.c`): units 0-6 are the SCSI IDs.
CMD_READ, TD_READ64 and NSCMD_TD_READ64 in whole blocks, split into commands of 8 KB; TD_GETGEOMETRY
from INQUIRY and READ CAPACITY; HD_SCSICMD passed on (the kernel refuses what would write);
CMD_WRITE, TD_WRITE64 and TD_FORMAT answer TDERR_WriteProt, and TD_PROTSTATUS says write-protected.
A check condition is followed by REQUEST SENSE, and a unit attention or a disk coming ready is tried
again. The device's process waits for the kernel in 2 ms timer steps after a short spin.
`Alice68 SCSI` lists the bus's state and every device (vendor, product, type, size);
`Alice68 SCSI ID n READ block` shows the first 64 bytes of a block, and names an Apple partition map
('ER') or an Amiga Rigid Disk Block ('RDSK'). Both are on the SE Workbench disk
(`tools/se-workbench-hdf.sh`).

**The SE's disks are Macintosh disks.** Their partitions are HFS, which AmigaOS cannot read by
itself: today the driver proves the bus and the reads. A disk partitioned for the Amiga, or a
Macintosh filesystem for AmigaOS, comes later.

**Tested on the PC.** `tools/se-test/scsi_test.c` runs `se_scsi.c` against a model of the 5380 and
its bus written from the data sheet (the 5380 drives the data lines only while selecting or when the
target command register matches the phase) with disks behind it: INQUIRY, READ CAPACITY, READ(6) and
READ(10) with their data checked, a missing ID (timeout after 250 ms, SEL and BSY released), check
condition and sense, a disk that stops in the middle (timeout, reset, the next command works), a disk
that asks for data on a read (phase error, reset, nothing sent), a short buffer, a floating bus, and
refused commands that never touch the chip. 30 checks, all pass. `amiga/test/harness_alice68scsi.py`
checks the device's opens and its quick commands on machine68k; machine68k was not installed where it
was written, so it has not run yet.

**Speed, by estimate.** A byte in costs about six register accesses (49,730 for an 8 KB read in the
model). At a microsecond or two an access through the PiStorm, that is some 80-160 KB/s, and 8 KB keeps
core 2 from the screen and ADB for 50-100 ms. Pseudo-DMA would be several times faster, with DRQ read
before every access; that is for later.

**Only the SE can show:** that the 5380 answers at those addresses through Alice68's PiStorm set-up,
the real speed, how the SE's own disk (or a BlueSCSI) takes selection without ATN, and whether 8 KB
commands leave the pointer and the keyboard smooth enough.
