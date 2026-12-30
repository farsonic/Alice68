# Alice68 release notes

## Unreleased

- **Kernel on Emu68 26.0 (test branch `emu68-26`, not yet in `next`).** Emu68 26.0
  (`3428f78`) under AGA-PiStorm 1.120's chipset layer, with FRF's and Alice68's changes
  carried over. 26.0 brings Emu68's new interpreter and trace modes, chained jumps between
  translated blocks, a reworked MMU mapping, options from the device tree, and the
  data-cache range opcodes Alice68 already had. Emu68's own options now come only from
  `config.txt` overlays (`dtoverlay=...`), no longer from `cmdline.txt`; Alice68's own
  options (`aga.*`, `hdf.*`, `wifi.*`, `bt.*` and the rest) are read as before. Both kernels
  build, and every PC and 68k-emulator test passes. Nothing of it has run on a Pi yet.
  AGA-PiStorm (now AGA-Storm) 1.128 is not taken in yet: its download is needed.
- **Kernel: the compiler no longer borrows the 68k's registers.** Emu68 keeps part of the
  68k's state in the ARM vector registers v19-v26 and tells the compiler to leave them alone,
  but GCC 14 and later (Alice68 builds with 15.2) have a new register allocation pass that
  ignores this in vector code. In the 0.6.0 kernel, 21 functions used them as scratch, among
  them the MMU's page mapping (`put_4k_page`, run while Kickstart sets up the expansion
  boards and when the ROM overlay is switched) and the FPU's argument reduction for
  FSIN/FCOS/FTAN of very large angles. Those two run on the 68k's own core, so they could
  change 68k state under a running program. The kernel is now built with `-mearly-ra=none`
  (found by FRF for their Emu68 26.0 merge); after it, only Emu68's own context code touches
  v19-v26. Checked in the disassembly of both kernels; not yet seen fixing a fault on a Pi.

- **Two programs instead of twelve, named Riptide's way.** The Amiga side is now
  **Alice68Prefs** (`SYS:Prefs`), one MUI settings window built on Riptide's MUI layer like
  RiptidePrefs, and **`C:Alice68`**, one Shell command with subcommands. The arguments and
  the output of each old tool are the same.

  | Was | Now |
  |---|---|
  | `Alice68-Status` | `Alice68 STATUS`; Alice68Prefs's System > Status |
  | `Alice68-USBLog` | `Alice68 LOG`; Diagnostics > Logs |
  | `Alice68-JoyTest` | `Alice68 JOYTEST`; Input > Joystick |
  | `Alice68-WiFi` | `Alice68 WIFI` |
  | `Alice68-HDF` | `Alice68 HDF` |
  | `Alice68-NetCheck` | `Alice68 NETCHECK` |
  | `Alice68-ShowConfig` | `Alice68 SHOWCONFIG` |
  | `Alice68-Monitor` | `Alice68 MONITOR`; Diagnostics > Monitor (DUMP's text) |
  | `Alice68-Wheel` (and `WBStartup/Alice68-Wheel`) | `Alice68 WHEEL`; `WBStartup/Alice68Wheel` starts it |
  | `Alice68-Card` | Alice68Prefs's Card, Files, Settings, Text files and Bluetooth pages; `Alice68 CARD` and `Alice68 BT` |
  | `Alice68-Network` | Alice68Prefs's Network pages (Apply is now Use) |
  | `Alice68-NetworkGT` | gone: without MUI, `Alice68 WIFI JOIN` / `RECONNECT` |

  Alice68Prefs: the pages under System, Storage, Network, Input and Diagnostics headings,
  Save / Use / Restart Pi / Cancel, every command in the menus, P / Shift-P and the cursor
  keys for the pages, Esc, help bubbles, `PUBSCREEN=` `PAGE=` `THEME=DARK|LIGHT` (also as tool
  types), and a second start brings the window to the front. It needs MUI 3.8; without it
  it says so. `cmdline.txt` and `config.txt` are written only on Save (with `.bak`), the WiFi
  password is never shown, Restart Pi goes through the network board.
  New in the Shell: `Alice68 CARD` (partitions, files, OPTIONS, SET, BOOT, KICKSTART, CONFIG,
  CMDLINE, RESTART) and `Alice68 BT` (LIST, SCAN, PAIR, CONNECT, FORGET, KEEP): the same code
  as the window's pages (`amiga/cardcore.c`).
  **Install** puts in `C:Alice68`, `SYS:Prefs/Alice68Prefs` and `WBStartup/Alice68Wheel`, and
  takes the old programs away; Uninstall puts back what they had replaced.
  Tested on the 68k emulator: every subcommand's harness against `C:Alice68`, the dispatcher
  (`harness_alice68.py`), CARD and BT against a fake card service and network board
  (`harness_cardcmd.py`, which takes over Alice68-Card's harness), Alice68Prefs's start
  without MUI (`harness_prefs.py`). The MUI window itself needs a real Amiga (or an emulator
  with MUI) to try.
- **`Alice68-JoyTest`:** the joystick port as games read it (JOY1DAT, CIA-A, POTGOR), live in
  a Shell: directions, fire, fire 2 and fire 3, a line per change; `ONCE` for just now,
  `MOUSEPORT` for the mouse port as well (only then: a moving mouse there reads as random
  directions and flooded the Shell in its first version).
  For trying a Bluetooth or USB pad without a game. Tested on the 68k emulator
  (`amiga/test/harness_joytest.py`).
- **Bluetooth: a device asking for an L2CAP mode other than basic** (enhanced retransmission:
  older Xbox One controllers over Classic Bluetooth do) is now answered "unacceptable,
  basic mode", as the specification says, instead of being accepted and then not spoken.
  Seen on a Pi: an Xbox Wireless Controller paired and connected, then dropped while its
  descriptor was asked for; this is the likely cause (to confirm on the Pi).
- **Alice68-Card's Bluetooth page:** both lists have column headings and real columns: name,
  kind, Classic or LE, status (paired) or signal (found), address. The columns fit the
  window's width; the least important go first when it is narrow.
- **Bluetooth game pads as Amiga joysticks** (tested on the PC only so far). A paired pad
  plays in the joystick port (a second one in the mouse port): D-pad and left stick as the
  directions, the bottom face button as fire, the right and left ones as fire 2 and 3.
  Classic pads have no boot protocol, so the kernel asks the pad for its HID descriptor
  over SDP (a new SDP client, the answer may come in parts) and decodes its reports from
  it; LE pads give theirs in the Report Map. One parser (`alice_pad.c`) reads sticks of
  any size, signed or not, hats of any range and up to 16 buttons, so a D-pad works sent
  as a hat or as X/Y. Button layouts known by name: Xbox (A B X), PlayStation (Cross
  Circle Square); others buttons 1 2 3. `bt.pad.buttons=F,F2,F3` and `bt.pad.jump=N` in
  `cmdline.txt` change them. Pads are kept in `bt.dev=` with kind 8 (older kernels ignore
  it); Alice68-Card lists them as "game pad". The log names the layout found once per
  connection, to tell a pad's mode. Tests: `tools/hid-test` (standard pad, Xbox BLE,
  DualShock 4, Switch Pro / D-input report 0x3F, a joystick, a D-pad-only pad sending axes
  or a hat, a receiver with a pad behind a keyboard and mouse), `tools/bt-test` (a Classic
  pad over SDP with a continuation, an LE pad, two pads on two ports, letting go).
  Needs a Pi: real pads, the joystick in games.

## 0.6.0 — Bluetooth, the SD card from AmigaOS, exFAT, a setup screen

Download: `Alice68-0.6.0-Pi4.zip` from the
[v0.6.0 release](https://github.com/farsonic/Alice68/releases). Unzip it and copy
everything in it to the root of the SD card's FAT partition: the card must already have
the Raspberry Pi firmware (`start4.elf`, `fixup4.dat`, `bcm2711-rpi-4-b.dtb`) and your
Kickstart (`Alice68-READ-ME-FIRST.txt` in the zip lists them). The source is
`Alice68-0.6.0-src.zip`. Riptide 0.38 is in `ALICE68/Riptide`, as in 0.5.0.

**Upgrading from 0.5.0:** keep your own `config.txt`, `cmdline.txt` and `floppy.txt` (copy the
rest), then run `ALICE68:Install` again for the new tools. **WiFi users: replace
`WIFI/cyfmac43455-sdio-standard.bin` with version 7.45.241** (637,406 bytes; README, WiFi,
has a one-line download). The newer 7.45.265 can't join WPA networks with Alice68.
**Bluetooth:** add `BCM4345C0.hcd` to the `WIFI` folder (the same download line).

### Highlights

- **Bluetooth keyboards and mice**, Classic and Bluetooth LE, paired from AmigaOS with
  `Alice68-Card`'s Bluetooth page, remembered in `cmdline.txt`, reconnecting by themselves.
  Tested on a Pi with a Microsoft Bluetooth Ergonomic Mouse (LE); an LE keyboard paired, and
  a fix for keyboards that ignore boot mode (Keychron V6 Max) is in this release.
- **`Alice68-Card`**: the SD card from AmigaOS: partitions, files, `cmdline.txt` settings,
  `config.txt`, Kickstart choice, Bluetooth, and Restart Pi. Resizable, passwords hidden.
- **exFAT partitions**: hardfiles and CD images with no 4 GB limit, the partition as an Amiga
  volume (read-only, or read-write with `alice68.exfat=rw`), booting from it, and a
  validator that repairs a volume left dirty by a power cut.
- **Folders keep Amiga attributes** in FS-UAE/Amiberry-compatible `.uaem` sidecars.
- **A setup screen** before AmigaOS starts (Del or F2) to change `cmdline.txt`'s options,
  and a quieter, tidier splash.
- **Ctrl-Amiga-Amiga** resets the Amiga (the Pi restarts if AmigaOS has hung).
- **A status page for monitors** (`Alice68-Status`): build, cores, temperature, JIT and
  network counters, read-only, through `devicetree.resource`.
- **Fixes:** boot hung with long hardfile names; the kernel's mailbox calls failed on Pis with
  more than 1 GB (WiFi restart and Bluetooth never worked); `Alice68-USBLog` could lock up
  the Shell; `Alice68-Network`'s list of networks (columns, all networks shown) and its
  WiFi symbol.

**Tested where:** everything was built and tested on a PC and a 68k emulator (the test
suites in the repository, listed in CLAUDE.md). On a Pi so far: boot, hardfiles,
Ctrl-Amiga-Amiga, the setup screen's reboot, Bluetooth start-up, scanning, and an LE mouse.
Still to confirm on a Pi: WiFi joining with the 7.45.241 firmware, LE keyboards after the fix,
Classic Bluetooth devices, the status page, exFAT booting.

### All changes

- **WiFi firmware: 7.45.241, not 7.45.265.** The firmware Raspberry Pi ships now (7.45.265,
  their `bookworm` files) has no WPA handshake of its own, which Alice68 needs: WiFi stopped at
  "this firmware has no WPA supplicant". The README's download takes 7.45.241 (their
  `bullseye` files), which has it; the message now points there. A CM4's firmware has none
  on any branch: open networks only, until Alice68 does the handshake itself.
- **Alice68-Network:** the WiFi symbol is drawn as arcs (it was three bent lines); the list of
  networks in range lines its columns up (each row was a name line plus cells shifted one
  column), shows every network (it scrolls: the wheel, or click "N more" / "N above"; it
  stopped at what fitted), and says "No networks yet" instead of Riptide's "No TCP
  connections".
- **A status page for monitors, and `Alice68-Status`.** The kernel keeps a read-only page
  any 68k program can read (found in `devicetree.resource` as `/alice68` `status`): the
  kernel's build, uptime, each ARM core's job and, for CPU1, how busy it is; the SoC's
  temperature (from its own sensor, no mailbox); Emu68's translation cache; both network
  units' counters. Values the kernel can't measure honestly are marked as such. The ARM
  clock, core voltage and throttling come from the VideoCore mailbox, so only with
  `status.sensors=mbox` in `cmdline.txt`. `Alice68-Status` prints it (`LOOP`: every second).
  The layout is in README, "Status page for monitors".
- **Bluetooth LE keyboards that ignore boot mode** (seen with a Keychron V6 Max: paired and
  connected, but no keys). Many keyboards keep sending on their report characteristics after
  Protocol Mode = Boot. The Report Map is now always read; report mode is used whenever it
  shows a keyboard or mouse, boot mode only otherwise, and notifications are switched on for
  both kinds. Key bitmaps (n-key rollover) are understood as well as key arrays, the Report
  Map may be 1 KB, and the first reports of each link are logged as they came.
- **Bluetooth LE keyboards and mice** (HID over GATT; tested on the PC only so far). Scan
  lists LE devices marked "(LE)" and **Pair** now pairs them: legacy LE pairing, Just Works
  for mice, and for keyboards a six-digit passkey to type on the keyboard. The controller does
  the AES. The device's key (LTK, and its IRK if it has one) is kept in `cmdline.txt`
  (`bt.dev=ADDRESS:LTK:KIND:EDIV:RAND:TYPE[:IRK]`, KIND + 4 for LE; older kernels skip
  such entries). Bonded LE devices reconnect by themselves: the controller's filter accept
  list connects whichever of them advertises. Boot protocol where the device has it, else
  report mode from its Report Map (keyboard and mouse reports, the wheel too). Not yet: LE
  Secure Connections pairing (a device that insists on it is named in the log and on the
  Bluetooth page), devices whose reports are neither boot nor plain keyboard/mouse.
- **Bluetooth works on a Pi** with the right firmware file: the Pi 4's chip is a BCM4345C0 and
  needs `BCM4345C0.hcd` (63,806 bytes); `BCM4345C5.hcd` is for another chip and leaves it dead.
- **Bluetooth scan: what it hears.** A scan now also listens for Bluetooth LE devices. LE
  keyboards and mice are listed, marked "(LE)" (most current Microsoft mice and many newer
  keyboards are LE only). The log names the first devices it heard that are no keyboard or
  mouse, and the scan's end says how many. It also
  counts every inquiry result and LE report the chip passed up, before any filter, says when
  the inquiry is running, and logs a refused LE scan command, so an empty list shows whether
  the radio heard anything at all.
- **Bluetooth: which chip, which file.** Before loading the firmware the kernel asks the chip's
  ROM what it is (version, LMP subversion, name: the name is the `.hcd` it wants) and logs
  the file it found, its size, record count and last record. A file that does not end with
  Launch_RAM (cut short, or not an `.hcd`) is not loaded. The log follows the chip's CTS
  line: off and on around power, and every change after the launch with its time. An
  unanswered reset after the launch is now tried five times.
- **Alice68-Card: resizing the window crashed the machine.** The rebuild freed the page's
  gadgets twice (they were still linked behind the top row's). The test harness now models
  Intuition's gadget chain and catches it.
- **Bluetooth after its firmware:** on a Pi the firmware went in (all records answered), then
  the chip did not answer the reset after starting it, and the retry without the file stopped
  after one answer. Now: a 100 ms pause after every reset (as Linux's btbcm), the UART's FIFO
  emptied before each start (bytes held there behind CTS reached the chip later as stale
  commands), the chip kept off for 300 ms on a retry, and an unanswered reset after the
  firmware is sent up to three times: with the FIFO emptied, then without CTS flow control.
  The log says each time whether CTS was on and the FIFO empty, in lines short enough for
  Alice68-Card's list.
- **Alice68-USBLog no longer locks up the Shell.** It printed its whole log (tens of KB, minutes
  through the console) without heeding Ctrl-C, and turned FOLLOW on for any word with an "f"
  in it. Now it prints the last 40 lines of each log; `LINES=n`, `ALL`, `MATCH=text` (e.g.
  `MATCH=[BT]`), `FOLLOW`; Ctrl-C at any line.
- **Bluetooth:** what goes to the chip waits in a ring and leaves as the chip's flow control
  allows (it was cut off after 250 ms, losing the command: a suspect for "the chip stopped
  answering"). The error names the command that went unanswered; on a failure the log has the
  UART's counts and state. Alice68-Card's Bluetooth page shows the last `[BT]` log lines.
- **Alice68-Card 1.1:** the window can be resized; lists grow with it, and buttons and tabs
  are sized to their labels, so none is cut off. The WiFi password is never shown: the
  Settings page and the cmdline.txt line show `********`, a password typed in turns into
  `********` at once, and the status line doesn't repeat it.
- **Fixed: the network driver's firmware (mailbox) calls never worked on a Pi with more than
  1 GB.** Its request buffer came from the kernel's heap, which lives at the top of RAM, out
  of the VideoCore's reach: every call failed (`mailbox tag ... error -4`), so the WiFi and
  Bluetooth halves of the chip could not be switched on (WiFi only worked because it is on
  at boot) and Bluetooth never started. The buffer is now in the low page Emu68's own
  mailbox buffer uses. Bluetooth also no longer retries the mailbox on every turn of CPU1's
  loop, which flooded the log. When loading `BCM4345C0.hcd` fails, Bluetooth starts again
  once with the chip's own firmware, and the log says which firmware record went unanswered.
- **Bluetooth keyboards and mice** (Classic Bluetooth; not yet tested on a Pi). The kernel
  drives the Pi 4 chip's Bluetooth half on UART0 and loads its firmware
  (`BCM4345C0.hcd` in the WIFI folder, handed over by AmigaOS like the WiFi's). It pairs
  devices from Alice68-Card's new Bluetooth page (a passkey to type for keyboards, Just
  Works for mice, PIN 0000 for old ones) and keeps them in `cmdline.txt` (`bt.dev=`).
  Keyboards and mice then work like USB ones (Ctrl-Amiga-Amiga, the wheel), from early
  in AmigaOS's start. The splash has a BLUETOOTH cell; `bt=off` turns it off. Written
  from the Bluetooth specifications; `tools/bt-test` checks the host against a scripted
  controller. Not yet: Bluetooth Low Energy, the setup screen, and the USB-less kernel.
- **Alice68-Card: the SD card from AmigaOS.** A GadTools window (`ALICE68:C/Alice68-Card`)
  with four pages:
  - **Card:** the partitions, with sizes and free space, and what is mounted from the card.
  - **Files:** browse the FAT and exFAT partitions; delete, rename, new folder; boot from a
    hardfile; pick a Kickstart ROM.
  - **Settings:** cmdline.txt's options, the same as the setup screen's.
  - **Text files:** config.txt line by line, and cmdline.txt as it will be saved.

  Save keeps the old files as `.bak`, and **Restart Pi** asks the kernel to restart.
  Everything goes through a new card service unit in `alice68hdf.device`. It writes with
  the device's own FAT/exFAT code, one request at a time alongside the folder volumes, and
  refuses to touch mounted hardfiles, CD images, open files and folder volumes.

  Tested on the 68k emulator: the service against FAT and exFAT cards (fsck.fat and
  fsck.exfat clean, a read-only card refused), and the window against fake libraries
  (every page, the files it writes, memory given back). The window on a real Workbench,
  and the restart, only on a Pi.
- **Shorter choice names** in the setup screen and Alice68-Card, so they fit a GadTools
  gadget: "Read-only", "As config.txt", "Read-write, boot", "When opened", "Commodore
  OUI", "AmigaOS". The help text still explains each.
- **A setup screen.** For two seconds before AmigaOS starts, the footer shows `DEL Setup`:
  Del or F2 opens Alice68's settings, the options of `cmdline.txt` in five sections
  (display, storage, network, USB, and a read-only system page). F10 saves: the kernel hands
  the changes to `alice68hdf.device`, which rewrites `cmdline.txt` on the card as AmigaOS
  starts, and the Pi restarts with them. Options it doesn't know stay as they were; the
  line itself is never logged (it may hold the WiFi password). `alice68.exfat=` is now read
  from `cmdline.txt` too, where it wins over `config.txt`. Tested on the PC (keys to edit
  list to the new `cmdline.txt` and back) and on the 68k emulator (the file rewritten,
  fsck.fat clean; a read-only card refused untouched); the keyboard, the screen on HDMI and
  the restart only on a Pi.
- **A quieter splash.** The emblem sits on the background instead of a gradient box; the
  versions are a small table at the right; the status bar is a row of cells with a coloured
  edge for each part's state; the SYSTEM log shows each line's source in a column of its
  own; the footer carries the credits and the setup key. WiFi lines that will be tried
  again ("again") are amber, not red. The animation is gone.
- **Fixed: boot hung with long hardfile names.** `alice68hdf.device` stopped for good, before
  its summary line, when one of its log lines came out longer than 159 characters: the
  formatter cut the line but went on looping. The "volume ... is mounted already ... boot
  this one with hdf.boot=NAME" line reaches that with a duplicate volume in a hardfile with
  a long name (`PrismDesktop-0.2.22-Alice68-Workbench.hdf`), so AmigaOS never started and
  the splash stayed up. In every release with hardfiles until now. Lines may now be 239
  characters, and longer ones are cut. Reproduced and tested on the 68k emulator with a
  card like the one it was reported on; the formatter has a PC test.
- **Ctrl-Amiga-Amiga resets the Amiga.** The USB keyboard's Ctrl + both Windows (or Cmd)
  keys were only passed to AmigaOS as keys, so nothing happened: a real Amiga's keyboard
  pulls the reset line for it, and Alice68 has no such line. Now the kernel asks the 68k
  on the USB card, and `alice68hdf.device`'s vertical blank server answers with Exec's
  `ColdReboot()`: AmigaOS restarts, the Pi and Alice68's logs stay. If nothing takes the
  request in 2 seconds (AmigaOS hung), the whole Pi restarts. Tested on the 68k emulator
  (the server installed, idle without a request, a request taken with ColdReboot); the
  keyboard chord itself only on a Pi.
- **exFAT partitions: hardfiles and CD images with no 4 GB limit.** A card can now have a
  small FAT32 partition for the Pi and an exFAT partition after it, the format Windows and
  macOS give any size of card. `alice68hdf.device` finds the first exFAT partition and
  mounts its hardfiles (root and `HDF`) and CD images (root and `ISO`), so 20 GB hardfiles
  and DVD images work. Written from Microsoft's published exFAT specification
  (`amiga/hdf/exfat.c`): the boot checksum, FAT chains and contiguous files, entry set
  checksums, Latin-1 names. README has Mac and Windows recipes for the card.
- **Booting AmigaOS from the exFAT partition** (`alice68.exfat=boot` in `config.txt`):
  the partition's volume becomes the boot drive, ahead of every other drive, and its
  files stay editable from a PC or Mac. Files in a folder named `S` count as scripts
  unless their `.uaem` sidecar says otherwise, so a Workbench copied from a PC still
  runs its Startup-Sequence. `hdf.boot=` wins if both are set. Tested on the 68k emulator
  (the boot node and its priority, the S rule, `hdf.boot=` over it); booting itself only
  on a Pi.
- **An exFAT validator on the Amiga.** A volume left marked dirty (a power cut while
  writing) is checked and repaired at boot by `alice68hdf.device`, as AmigaOS validates its
  disks, before it is written: no PC needed. Two passes: the first only looks; the second
  runs only if every problem is one it can fix (leaked or unmarked clusters, chains longer
  than their file, sizes their chain can't cover, a set whose checksum alone is wrong, a
  broken set, a duplicate left by a move). Anything else leaves the volume read-only and
  untouched, with the reason logged. Tested on the PC: the 41 power-cut images all repaired
  by it to fsck.exfat's satisfaction, hand-made damage of each kind fixed with every file
  unchanged, and two files sharing a cluster refused without a byte changed; on the 68k
  emulator, a dirty card checked at boot and then written.
- **The exFAT partition as an Amiga volume, and writing it.** The partition itself is now
  a volume (named by its label), next to any folders on it. `alice68.exfat=rw` in
  `config.txt` lets Alice68 write it (`ro`, the default, mounts it read-only; `off` not at
  all). Writing keeps exFAT's order for safety (data, then bitmap and FAT, then the
  checksummed entry; deletes the other way round) and marks the volume dirty while changes
  are on their way.
  Files stay contiguous where they can and become FAT chains when they can't; directories
  grow; names are hashed with the volume's own up-case table. Tested on the PC: a long
  sequence of changes checked by fsck.exfat and read back by exfat-fuse, and 41 power cuts
  at points spread over it, every one repairable by fsck.exfat (40 clean, one file left
  holding extra space); on the 68k emulator through the DOS packets on a folder and on
  the partition volume. Not yet on a Pi.
- **Amiga attributes in folders, as FS-UAE and Amiberry keep them.** Comments, the script,
  pure and hidden bits, delete protection and exact dates go into a `NAME.uaem` sidecar
  when FAT can't hold them, and names with characters FAT forbids are stored as `%xx`.
  Sidecars follow renames and deletes, a write to the file brings the sidecar's date up
  to date, and sidecars, `._*`, `.DS_Store` and `_UAEFSDB.___` are hidden. A folder can
  now go back and forth between the card and FS-UAE or Amiberry on a PC with its
  attributes. Tested on the PC (`uaem.c`) and on the 68k emulator (sidecars made on a PC
  read, ones made on the Amiga checked with mtools and fsck.fat).
- **Folders on the exFAT partition.** `alice68.folder=NAME` looks on the FAT32 partition
  first, then on the exFAT one. The folder handler now works through the engine of its own partition
  (`fatfs.c` hands every call on exFAT to `exfat.c`). Tested on the PC (`tools/hdf-test/exfat.sh`: cards made by
  mkfs.exfat and filled through exfat-fuse, a fragmented file, a 4.5 GB file, checked with
  fsck.exfat) and on the 68k emulator (CD images on an exFAT partition, through the
  driver); not yet on a Pi.

## 0.5.0 — CD images, mouse wheel, ShowConfig

Download: `Alice68-0.5.0-Pi4.zip` from the
[v0.5.0 release](https://github.com/farsonic/Alice68/releases). Unzip it and copy
everything in it to the root of the SD card's FAT partition: the card must already have
the Raspberry Pi firmware (`start4.elf`, `fixup4.dat`, `bcm2711-rpi-4-b.dtb`) and your
Kickstart (`Alice68-READ-ME-FIRST.txt` in the zip lists them). The source is
`Alice68-0.5.0-src.zip`. Riptide 0.38 is in `ALICE68/Riptide`, as in 0.4.0.

- **USB mouse scroll wheels.** The kernel reads a mouse's HID report descriptor and, when it
  has a wheel, takes its reports in report protocol (before, every mouse ran in boot
  protocol, which has no wheel). The wheel's steps, the horizontal wheel's and the 4th
  button go onto the USB card, and the new **`Alice68-Wheel`** turns them into NewMouse
  events (raw keys `$7A`-`$7E`). Install puts it in `C:` and `WBStartup`. Mice without a
  wheel, or with a layout the kernel cannot read, stay in boot protocol as before. Tested on
  the PC (the parser, `tools/hid-test`, against several mice's descriptor layouts) and on a
  68k emulator (`amiga/test/harness_wheel.py`); real mice on a Pi still to confirm.

- **The kernel calls itself Alice68.** Its version string is now
  `Alice68 0.5.0 (date) git:<commit>, based on Emu68 1.1.0-beta.1` (shown by `version`
  tools and in the device tree's `idstring`); the splash's second line reads "based on
  Emu68 1.1.0-beta.1 - AGA core 1.120". The `/emu68` device-tree node and its numeric
  `version` stay as they were, because Amiga drivers written for Emu68 (the `-rangeops`
  archives among them) look for them. The build script is now
  `tools/build-alice68-pi4.sh` (build directory `/tmp/alice68-pi4-build`). README says
  plainly that Alice68 is independent of Emu68 and that its problems are reported here.

- **`alice68net.device` 2.9: a unit the kernel does not serve is refused cleanly.** With
  `eth=off` (or no network card), opening unit 1 fails at once with `IOERR_OPENFAIL`, leaves
  `io_Unit` NULL, keeps nothing and starts nothing, and logs one line saying why. A
  `CloseDevice` after a refused open now changes nothing: before, the driver trusted
  whatever `io_Unit` the caller had left and decremented a counter there. Found from a
  Riptide report (a machine that stopped responding after unit 1 was refused). The device
  starts no task for a refused unit, so that hang is not confirmed to be this; tested on a
  68k emulator (`amiga/test/harness_alice68net.py`), not yet on a Pi.

- **Icons for mounted volumes.** Folders and CD images without a `Disk.info` of their own
  now show Alice68's icons on Workbench: an SD folder and a CD (`alice68hdf.device` 0.7
  supplies the `Disk.info`; a real one on the volume wins, and Workbench's Snapshot on a
  folder writes one). A CD image's window shows all files, as most images are not Amiga
  discs and have few `.info` files. Hardfile partitions are run by their own filesystem, so
  `ALICE68:Icons` has `Hardfile.icon` (and `CD.icon`, `Folder.icon`) to copy on as
  `Disk.info`. Tested on a 68k emulator.
- **Confirmed on a Pi:** a CD image (`.iso`) mounted and readable.

- **CD images (`.iso`) on the SD card as read-only volumes.** Every `*.iso` in the FAT
  partition's root or in an `ISO` folder is mounted at boot, the way `.hdf` files and
  folders are: volume name from the disc's label, DOS devices `CD0:`, `CD1:` and so on,
  never bootable, up to 8. `alice68hdf.device` 0.6 reads ISO 9660 itself, with Rock
  Ridge and Joliet long names, so no CD filesystem has to be installed. Writes are
  refused; a mounted image can't be changed through a folder either. `iso=off` in
  `cmdline.txt` turns them off. `Alice68-ShowConfig` lists them. Tested on a PC (images
  made by genisoimage) and on a 68k emulator. Images up to 4 GB (FAT32's limit for one
  file): DVD images under 4 GB work; UDF-only discs don't.

- **On/off switches for Ethernet and WiFi that work while a stack is attached.**
  `Alice68-Network` 2.3 has a slider switch at the top of the Ethernet and WiFi settings
  pages, in place of the two buttons, with a line beside it saying what it means now.
  Off now really is off: before, `alice68net.device` refused to switch off a unit a TCP/IP
  stack had open, and a stack attaching started the Ethernet again. Now the kernel keeps a
  per-unit "switched off" flag (`AN_CMD_ENABLE`): the hardware goes off, the stack is told
  the link is down, frames to send are dropped, and nothing switches the unit on but the
  switch - not a stack attaching, not the WiFi's restart timer, not new firmware. On again,
  the WiFi rejoins its network and the Ethernet starts if a stack uses it. Save keeps the
  positions (`UNIT0=OFF` / `UNIT1=OFF` in `alice68net.prefs`), which `alice68net.device`
  2.8 applies when it starts; a stack can attach to a switched-off unit (link down), since
  the kernel now knows the Ethernet's MAC address from boot. `Alice68-WiFi OFF` now works
  under a stack too. With `eth=off`, commands for unit 1 are answered (with an error)
  instead of waiting for ever.
- **Confirmed on a Pi:** the SD-card folders (mounting and writing) and the splash's
  animation.

- **`C:Alice68-ShowConfig` (new): ShowConfig, and much more.** The processor, Kickstart,
  chipset, clocks and every memory region; each expansion board's Zorro type, address,
  size, serial, flags and driver, with names for Emu68's and Alice68's boards; and what is
  live on Alice68's cards: the USB devices passed through and the request slots, both
  network units (state, link, MAC addresses, WiFi network and signal, chip and firmware,
  Ethernet duplex and what each side offers, counters, queues) and `alice68hdf.device`'s
  hardfiles and folders. `ALL` adds the libraries, devices and resources in memory and the
  end of the kernel's log. Installed by `ALICE68:Install`. Tested on a 68k emulator.

## 0.4.0 — network card, SD-card folders

Download: `Alice68-0.4.0-Pi4.zip` from the
[v0.4.0 release](https://github.com/farsonic/Alice68/releases). Unzip it and copy
everything in it to the root of the SD card's FAT partition: the card must already have
the Raspberry Pi firmware (`start4.elf`, `fixup4.dat`, `bcm2711-rpi-4-b.dtb`) and your
Kickstart (`Alice68-READ-ME-FIRST.txt` in the zip lists them). The source is
`Alice68-0.4.0-src.zip`.

- **The release is laid out as the card.** What was in `boot/` is now the top of the zip,
  and the Amiga files, the read-mes and the licences are in the `ALICE68` folder (the
  volume `ALICE68:`), so the whole zip goes onto the card as it is.
- **Riptide 0.38 comes with it,** in `ALICE68/Riptide` (`ALICE68:Riptide` on the Amiga):
  the TCP/IP stack that speaks `alice68net.device`'s netdev interface. Double-click
  `Install_Riptide` there. Riptide is GPL-2.0; its source is
  [github.com/farsonic/riptide](https://github.com/farsonic/riptide).
- **`Alice68-Network` 2.2** no longer names a MAC address prefix's owner, on the About
  page or next to the addresses.

- **Folders of the SD card as Amiga volumes (new, not yet tested on a Pi).**
  `alice68.folder=Games` in `config.txt` mounts the FAT partition's folder `Games` as the
  volume `Games:` (`alice68.folder=Amiga/Work:Work` for a path and a volume name of your
  own). Folders are read and written with long names, and are never bootable; the DOS
  devices are `SDF0:`, `SDF1:` and so on. A folder `ALICE68` in the root is always mounted,
  and the release puts Alice68's Amiga files there, with
  an Installer script, **Install** (icons for it, `Uninstall`, the ReadMe and the volume,
  drawn for Alice68), which copies them into `SYS:` and keeps what it replaces in
  `SYS:Alice68-Backup` for `Uninstall`; `Install-Shell` does the same without the Installer. `alice68.folders=off` turns them all off.
  `alice68hdf.device` 0.5 has the DOS handler (from the ROM, like the rest of it) and a
  FAT16/FAT32 read-write engine. Hardfiles that are mounted stay read-only through a folder.
  Tested on a PC (`mkfs.fat` images checked with `fsck.fat` and mtools) and on a 68k
  emulator (DOS packets), not yet on AmigaOS on a Pi.
- **WiFi in the kernel (new, not yet tested on a Pi): a network card for AmigaOS.** The
  kernel runs the Pi 4's built-in WiFi on CPU1, beside USB (a coroutine that hands CPU1
  back at every wait, so keyboards and mice are never held up; without USB it has CPU1 to
  itself), and AmigaOS sees a 128 KB Zorro II network board. `DEVS:alice68net.device`
  (unit 0) passes frames between the board and rondoval's lwip-amiga stack through its
  `netdev` interface, the faster one (direct calls, no IORequest per frame); unit 1 is
  kept for the kernel's own Ethernet driver. The firmware goes in a `WIFI` folder on the
  SD card's FAT partition: `alice68hdf.device` hands it to the kernel at boot, and the
  chip starts then. `wifi.ssid=`/`wifi.psk=`/`wifi.country=` in `cmdline.txt` join at
  boot; `Alice68-WiFi JOIN "name" "password"` from AmigaOS. The WiFi code (SD host,
  chip bring-up, FullMAC protocol, joining with the firmware's WPA2/WPA3 supplicant) was
  written for Alice68 from Linux brcmfmac and OpenBSD bwfm (ISC). This replaces the
  68k `alice68wifi.device`, which hung AmigaOS while it read the firmware through DOS.
  The kernel marks the WiFi's SD host disabled in the device tree for AmigaOS, notices when
  another driver (WiFiPi.device on a first test) resets it anyway and says so, and starts a
  lost chip again after 5 s (5 times in a row at most).
- **Gigabit Ethernet in the kernel, unit 1 of the network card.** The kernel drives the
  Pi 4's Ethernet port (GENET v5 and its BCM54213PE PHY, 10/100/1000 Mbit/s) on CPU1;
  `alice68net.device` unit 1 is the port for the TCP/IP stack. It starts when a stack opens
  unit 1, or at boot with `eth=on`; `eth=off` leaves the port to rondoval's `genet.device`.
  The splash shows a LAN field.
- **`C:Alice68-Network` (new): the network settings window, in MUI.** It looks like
  Riptide's preferences (its MUI layer is reused, `amiga/netgui/rt`). Pages: About,
  Status; **Networks** - Ethernet (link, rate and duplex, autonegotiation, what each side
  offers, flow control, link downs, time up, MAC addresses) and WiFi (the connection and
  the networks in range); **Settings** - Ethernet (autonegotiation and the speeds and
  duplexes offered, or a fixed speed; flow control; on/off) and WiFi (network, password
  shown as dots unless Show is ticked, country, power saving); **Traffic** - per unit,
  after MikroTik's RouterOS: rates, bytes, packets, drops and errors in and out and a
  graph of the last minute. Save, Apply, Close. It needs MUI 3.8 or later;
  `C:Alice68-NetworkGT` is the earlier GadTools window, for machines without MUI.
- **Ethernet and WiFi settings in the kernel (new).** The Ethernet's PHY offers the speeds
  and duplexes asked for, or takes a fixed speed; flow control (pause frames) when both
  sides offer it; WiFi power saving. `alice68net.device` 2.7 takes them
  (`NET_CMD_ETHCFG`, `NET_CMD_WIFICFG`) and applies the saved ones
  (`ENVARC:alice68net.prefs`: `ETH=`, `WIFI=`) when it starts.
- **The splash has an animation (new).** Between the emblem and the header's text, a
  desktop computer is opened, a USB card and a network card go into its expansion slots,
  the lid closes and a monitor comes down onto it. The cards' LEDs show the real state
  (green ready, amber waiting, red failed), and the monitor lights up once both are ready.
  Original drawing, made by the kernel's code (`al_anim` in `alice_splash.c`), about 20
  frames a second from CPU1 while the splash is up; `tools/splash-preview/build.sh W H MS`
  renders any moment of it on a PC.
- **Commodore's OUI for the MAC addresses (new).** Both units' addresses start with
  Commodore International's `00:80:10`; the last three bytes stay the Pi's.
  `net.oui=off` in `cmdline.txt` keeps the Pi's own. Stacks can still set an address with
  netdev's `NETDEV_CMD_SET_MAC`.
- **The WiFi gives the firmware the WPA key itself** (PBKDF2 of the password and the
  network name, as Linux does), which its supplicant needs; the first test on a Pi
  associated but never finished the handshake.
- Riptide now speaks netdev, so it can use `alice68net.device` as well as lwip-amiga.
  **Use Riptide 0.38 or later:** 0.37 and before reused a transmit buffer's link before
  taking it off the free list, and `alice68net.device` completes frames fast enough to hit
  that: ping stopped after one reply, then every socket and Workbench hung.
- `net.trace=1` in `cmdline.txt` logs every ICMP frame (ping) and the first dropped frames,
  in the kernel and in `alice68net.device` (2.4), to the network log.
- **The splash shows the hardfiles again, and the WiFi.** It keeps drawing after the 68k
  starts and stops at AmigaOS's first picture (or 30 s later at most); stopping at the
  68k's start had hidden `alice68hdf.device`'s HARDFILES summary. The status strip has a
  WIFI field (connected, joining, no firmware, ...), shorter texts on screens narrower
  than 1600 pixels.
- **`C:Alice68-Monitor` (new): a window that keeps working while something hangs.** It
  shows what the WiFi is doing, every task with its state, signals and a backtrace, and
  the kernel, network and USB logs live. `Alice68-Monitor DUMP` prints the same, also
  after a 68k reset. The kernel now puts every log line (not only USB's) in the
  pass-through board's log ring.
- **Emu68's data-cache range opcodes** (Emu68 `582253e` by Lukasz Winczura, from Emu68's
  development branch `1_1_wip`; not in an Emu68 release yet). The kernel advertises
  `dcache-range-ops`, so the faster **`-rangeops`** archives of rondoval's driver stack
  run: `genet.device` (SANA-II 3.x or netdev 4.x), `xhci.device`, NVMe and VideoCore
  parts do their DMA cache work in one native loop with one barrier, instead of one
  barrier-wrapped operation per 32-byte line.
  The built-in `68040.library` is 2.0, which uses them too. `Alice68-NetCheck` 1.6 no
  longer calls genet.device 4.x wrong for Alice68: it is the driver for lwip-amiga.
- **`C:Alice68-NetCheck`** (new): what a SANA-II network driver reports, as text in a
  Shell, on any AmigaOS (rondoval's `genet-stats` needs 3.2's ReAction classes). For
  the Pi's own Ethernet (`genet.device` 3.x) it shows link rate, MAC address, packet and
  interrupt counters, and says whether interrupts reach AmigaOS. `WATCH` repeats the
  counters every second; `TEST` brings an unconfigured interface up with its factory
  address, sends three broadcast test frames and checks link, hardware and interrupts
  without a TCP/IP stack.

## 0.3.0 — hardfiles on the status strip

Download: `Alice68-0.3.0-Pi4.zip` from the
[v0.3.0 release](https://github.com/farsonic/Alice68/releases).

Upgrading from 0.2.0: replace `kernel8.img` (and `C:Alice68-HDF` if you use it).
Nothing else on the card changes.

- **Hardfiles on the boot splash's status strip**, after INPUT: `HARDFILES 1 bootable 4
  non-bootable`, plus `n left out` in amber when any were skipped (the SYSTEM panel says
  why), or `none`. The hardfile driver sends a summary line; the kernel reads it.
- **macOS metadata files ignored:** the `._Name.hdf` files a Mac writes next to each
  file on a FAT card are no longer taken for hardfiles (they showed up as "left out").

## 0.2.0 — hardfiles on the SD card

Download: `Alice68-0.2.0-Pi4.zip` from the
[v0.2.0 release](https://github.com/farsonic/Alice68/releases). The kernel reports
`git:3038fb3`.

### New: Amiga hardfiles (`.hdf`) on the SD card

Copy WinUAE-style hardfiles onto the card's FAT boot partition, in the root folder or in
a folder called `HDF`. Alice68 mounts them at start, with nothing to install in AmigaOS.
The new driver, `alice68hdf.device`, is built into the kernel's Emu68 ROM board.

- **Both kinds of hardfile:** full-disk images (with a Rigid Disk Block, any number of
  partitions) and single-partition images (a filesystem from block 0). FAT32 and FAT16
  cards, including fragmented files.
- **Every hardfile is mounted, none boots:** your SD card boots as before.
- **Boot from one with a single line** in `cmdline.txt`: `hdf.boot=Workbench`. That
  hardfile boots and the others stay mounted. Name matching ignores case, `.hdf` is
  optional, and `_` stands for a space.
- **No drive twice:**
  - Where a hardfile's partition name is already taken (the SD card's `DH0`, say), it
    is mounted as `HF<unit><partition>`.
  - A partition holding a volume that's already mounted is left out, because AmigaOS
    mixes up two volumes of the same name.
  - The hardfile chosen with `hdf.boot=` wins instead, and the other drive isn't
    mounted that boot.
- **Writable:** writes go into the file's own space on the card and nowhere else, with
  every request checked against the file's bounds. The FAT itself is never changed.
  `hdf.readonly` in `cmdline.txt`, or `dtoverlay=emmc,unit0=ro` in `config.txt`, makes
  hardfiles read-only.
- **Filesystems from the hardfile:** PFS3, SFS or any other filesystem stored in a
  hardfile's partition table is loaded from it, unless a newer one is already loaded,
  and offered to other drives too. FFS comes from Kickstart.
- **Visible while booting:** the driver's messages appear on the boot splash's SYSTEM
  panel and the serial log: cyan for what was mounted, amber for what was left out and
  why.
- **`C:Alice68-HDF`** (new, in `amiga/C`) lists the hardfiles and the driver's log in a
  Shell.
- **`hdf=off`** turns hardfiles off.

### Other changes

- README: a full setup guide for `config.txt`, `floppy.txt` and `cmdline.txt`, with
  examples.
- README: corrected the USB table. By default the kernel drives the USB-A ports and the
  USB-C port is not used; `frf_usb=neptune` swaps that.
- Alice68's 68k drivers can now write to the kernel log, through the serial port.

### Upgrading from 0.1.0

1. Replace `kernel8.img` on the card.
2. Copy `amiga/C/Alice68-HDF` to `C:` if you want the hardfile tool.
3. Check your `config.txt` has `dtoverlay=emmc,unit0=rw` (the default does). Without
   `unit0`, the hardfile driver can't read the card.
4. **Any `.hdf` files already on the FAT partition will now be mounted.** Add `hdf=off`
   to `cmdline.txt` if you don't want that. Back up hardfiles before writing to them
   from Alice68.

### Known limits

- FAT32 holds files of up to 4 GB.
- Only cards with an MBR partition table; GPT isn't supported.
- Change hardfiles from a PC only while the Pi is off.
- Duplicate volume names are only detected for FFS partitions, not PFS3 or SFS.
- Hardfiles can't be mounted or swapped without a reboot yet.

### Testing

- **On a Raspberry Pi 4:** mounting a hardfile, choosing what boots, and writing to a
  hardfile (`Relabel`).
- **On a PC and in a 68k emulator only:**
  - filesystems loaded from a hardfile's partition table;
  - the duplicate-volume rule;
  - the hardfile messages on the splash;
  - the full test suite (`tools/hdf-test/run.sh`: 9 test cards, 17 driver scenarios).

Reports are welcome in [Issues](https://github.com/farsonic/Alice68/issues).

## 0.1.0 — first release

- Standalone AGA on a Raspberry Pi 4, built from Emu68 1.1.0-beta.1, AGA-PiStorm 1.120
  and the EMU68AGA Bare Metal layer.
- **Kernel USB driver for the USB-A ports:** keyboard and mouse from power-on, also in
  WHDLoad. Other USB devices pass through to the Neptune USB stack in AmigaOS with
  `alice68-usb.device`, which handles storage and network adapters (about 108 Mbit/s
  with an RTL8156).
- **"Virtual eject"** for Realtek network dongles that start in driver-CD mode.
- **The Alice68 boot splash,** with live SYSTEM and USB logs.
- **Licensing cleaned up:** USPi (GPL-3) removed; full notices and source.

---

If Alice68 is useful to you, you can [buy me a coffee](https://buymeacoffee.com/farsonic).
