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
   the rows that change are sent. Done on the bench (step 6); the SE's own bus is next.
3. **The SE's bus.** The PiStorm protocol is enabled for this board only. One core owns the bus
   and writes the screen rows into the SE's RAM: at the top of RAM, 0x5900 bytes below the end
   (`$3FA700` with 4 MB), as Aurora68's `psmac_board_se.c` does.
4. **Input.** USB and Bluetooth keyboards and mice, as on the Pi 4. Then the SE's ADB keyboard and
   mouse through its VIA (Aurora68's `psmac_adb.c`), fed into the virtual CIA and the mouse
   counters.
5. **Sound.** Paula's output through the SE's sound buffer and speaker (Aurora68's ASC path).
6. **HDMI** beside the SE's screen: the Pi's own output, already in Alice68.
7. **SCSI.** An Amiga device for the SE's 5380, so the SE's own disks become Amiga drives.
8. **Every Pi used so far:** 3B, 3B+, 3A+, Zero 2 W (the Pi 3 kernel), Pi 4 and CM4 (the Pi 4
   kernel).

## The bench

- Build the bench kernel with `BENCH=1 bash tools/build-alice68-se.sh`.
- Run it with `ROM=kick.rom DTB=bcm2710-rpi-3-b.dtb tools/run-qemu-pi3.sh SECONDS`. The kernel
  log goes to `/tmp/alice68-bench/alice68.log`. A screenshot is saved every minute.
- The bench kernel (`ALICE68_BENCH`) differs from the Pi's in three ways:
  - Its log goes to the PL011, which is QEMU's serial port. On a Pi that UART is Bluetooth's.
  - Its log is not bit-banged on the GPIO.
  - It takes `bench.nosd`.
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

**Next:** the SE's bus.

- The PiStorm protocol on for `alice68.board=se` only. Today FRF's standalone build stubs every bus
  access (`arm/frf_ps_stub.h`) and keeps CPU2 off the bus.
- The changed rows written to the SE's screen buffer.
- Alice68's bit-banged log moved off GPIO 14 on this board, since on a PiStorm that line belongs
  to the bus.

First on Aurora68's MAME bench (`macse_ps`), then on the SE.
