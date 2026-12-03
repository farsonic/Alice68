#!/bin/bash
# Build the AmigaOS side of Alice68's Pi 4 USB pass-through with a plain
# m68k ELF gcc (Ubuntu: apt install gcc-m68k-linux-gnu) - no Amiga NDK.
set -e
cd "$(dirname "$0")"
CC=${M68K_CC:-m68k-linux-gnu-gcc}
LD=${M68K_LD:-m68k-linux-gnu-ld}
CFLAGS="-m68020 -O2 -fomit-frame-pointer -fno-pic -fno-pie -ffreestanding -fno-builtin -nostdlib -fno-asynchronous-unwind-tables -fno-stack-protector -Wall -Wextra -Werror -std=gnu11"
mkdir -p out
build() {   # name, sources...
    local name=$1; shift
    local objs=()
    for s in "$@"; do
        o=out/$(basename "$s").o
        $CC $CFLAGS -c "$s" -o "$o"
        objs+=("$o")
    done
    $LD -T link.ld --emit-relocs -o "out/$name.elf" "${objs[@]}"
    python3 -I elf2hunk.py "out/$name.elf" "out/$name"
}
build alice68-usb.device device_start.S alice68-usb.c lvo.S
python3 -I folder/mkdiskicons.py out            # the volumes' Disk.info, for alice68hdf.device
build alice68hdf.device hdf/hdf_start.S hdf/alice68hdf.c hdf/folders.c hdf/isos.c hdf/hdf_core.c hdf/fatfs.c hdf/iso9660.c hdf/exfat.c hdf/uaem.c hdf/cmdedit.c hdf/cardsvc.c out/disk_icons.c lvo.S
build alice68net.device device_start.S net/alice68net.c wifi/lvox.S lvo.S
build alice68scsi.device device_start.S scsi/alice68scsi.c wifi/lvox.S lvo.S   # the SE board's SCSI card: the SE's disks, read-only
build videocoreiv.buffer hdmi/hdmi_start.S hdmi/videocoreiv.c lvo.S     # the SE board's HDMI card, for PrismRTG
build HDMILog hdmi/hdmilog_start.S hdmi/hdmilog.c lvo.S                  # C:HDMILog: the HDMI card's state and the kernel's log
# C:Alice68: the Shell command, one program with subcommands (alice68.c). Each subcommand is the
# tool it was (Alice68-Status, Alice68-USBLog, ...): compiled alone, then all its symbols made
# local but its main, so their own memcpy, dos, out ... do not meet.
sub() {   # source, main
    local o=out/sub_$(basename "$1").o
    $CC $CFLAGS -c "$1" -o "$o"
    m68k-linux-gnu-objcopy --keep-global-symbol="$2" "$o"
    subs+=("$o")
}
subs=()
for s in alice68_start.S alice68.c lvo.S wifi/lvox.S; do $CC $CFLAGS -c "$s" -o "out/a68_$(basename "$s").o"; subs+=("out/a68_$(basename "$s").o"); done
sub status.c status_main
sub usblog.c usblog_main
sub joytest.c joytest_main
sub wifi/wifitool.c wifitool_main
sub hdf/hdfinfo.c hdfinfo_main
sub netcheck.c netcheck_main
sub showconfig.c showconfig_main
sub monitor.c monitor_main
sub wheel.c wheel_main
sub scsi/scsilist.c scsi_main
# CARD and BT: cardcmd.c on cardcore.c (also in Alice68Prefs), cmdedit.c and the options table
for s in cardcmd.c cardcore.c hdf/cmdedit.c ../third_party/Emu68/src/raspi/alice_opts.c; do $CC $CFLAGS -c "$s" -o "out/cc_$(basename "$s").o"; done
$LD -r -o out/sub_card.o out/cc_cardcmd.c.o out/cc_cardcore.c.o out/cc_cmdedit.c.o out/cc_alice_opts.c.o
m68k-linux-gnu-objcopy --keep-global-symbol=card_main --keep-global-symbol=bt_main out/sub_card.o
subs+=(out/sub_card.o)
$LD -T link.ld --emit-relocs -o out/Alice68.elf "${subs[@]}"
python3 -I elf2hunk.py out/Alice68.elf out/Alice68
# Alice68Prefs: the MUI editor, built as Riptide's RiptidePrefs is (amiga/prefs/Makefile), with
# cardcore.c and the Shell command's STATUS, LOG, JOYTEST and MONITOR in one object whose own
# symbols are local (their memcpy, dos, out ... never meet Riptide's). Their dos_write is
# capture.c's, which can keep what they print for the pages (lvo.S's renamed dos_write_real).
$CC $CFLAGS -c capture.c -o out/cap_capture.c.o
cp out/a68_lvo.S.o out/cap_lvo.o
m68k-linux-gnu-objcopy --redefine-sym dos_write=dos_write_real out/cap_lvo.o
$LD -r -o out/a68prefs.o out/cap_capture.c.o out/cap_lvo.o out/a68_lvox.S.o out/cc_cardcore.c.o out/cc_cmdedit.c.o \
    out/cc_alice_opts.c.o out/sub_status.c.o out/sub_usblog.c.o out/sub_joytest.c.o out/sub_monitor.c.o
m68k-linux-gnu-objcopy --wildcard --keep-global-symbol='cc_*' --keep-global-symbol='opt_*' --keep-global-symbol=a68_capture \
    --keep-global-symbol=status_main --keep-global-symbol=usblog_main --keep-global-symbol=joytest_main \
    --keep-global-symbol=monitor_main out/a68prefs.o
make -s -C prefs OUT="$(pwd)/out"
# the ALICE68 folder for the SD card: the files above, a ReadMe, Install and Uninstall
python3 -I folder/mkfolder.py out
# alice68hdf.device runs from Emu68's ROM board, which is mapped read-only:
# it must not have writable static data
python3 -I - out/alice68hdf.c.o out/folders.c.o out/isos.c.o out/hdf_core.c.o out/fatfs.c.o out/iso9660.c.o out/exfat.c.o out/uaem.c.o out/cmdedit.c.o out/cardsvc.c.o out/disk_icons.c.o out/hdf_start.S.o <<'PY'
import subprocess, sys
bad = 0
for o in sys.argv[1:]:
    for l in subprocess.run(["m68k-linux-gnu-objdump", "-h", o], capture_output=True, text=True).stdout.splitlines():
        f = l.split()
        if len(f) > 2 and (f[1].startswith(".data") or f[1].startswith(".bss")) and int(f[2], 16):
            print("%s: %s has %d bytes: writable static data is not allowed in a ROM module" % (o, f[1], int(f[2], 16)))
            bad = 1
sys.exit(bad)
PY

# the kernel embeds alice68hdf.device in Emu68's ROM board: regenerate its header
python3 -I - out/alice68hdf.device ../third_party/Emu68/src/boards/alice68hdf.device.h <<'PY'
import sys
b = open(sys.argv[1], "rb").read()
with open(sys.argv[2], "w", newline="\n") as f:
    f.write("/* SPDX-License-Identifier: GPL-2.0-only\n   alice68hdf.device (amiga/hdf), made by amiga/build.sh - do not edit. */\n")
    f.write("__attribute__((aligned(16))) unsigned char alice68hdf_device[] = {\n")
    for i in range(0, len(b), 12):
        f.write("  " + ", ".join("0x%02x" % x for x in b[i:i + 12]) + ",\n")
    f.write("};\nunsigned int alice68hdf_device_len = %d;\n" % len(b))
print("%s: %d bytes" % (sys.argv[2].split("/")[-1], len(b)))
PY
