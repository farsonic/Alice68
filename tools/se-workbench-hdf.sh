#!/bin/bash
# se-workbench-hdf.sh - the SE board's AmigaOS hard disk: an installed AmigaOS 3.1.4 with PrismOS
# (docs/SE-BRINGUP.md, step 20), made from your own disks and your PrismOS package.
# SPDX-License-Identifier: GPL-2.0-only
#
#   tools/se-workbench-hdf.sh AMIGAOS-3.1.4-DIR OUT.hdf [PRISMOS] [SIZE_MB]
#
# AMIGAOS-3.1.4-DIR holds Workbench3_1_4.adf, Extras3_1_4.adf, Storage3_1_4.adf, Install3_1_4.adf,
# ModulesA1200_3.1.4.adf, Fonts.adf and Locale.adf. PRISMOS is the PrismOS package: its .zip or the
# unpacked drawer (the one with "PrismOS-Install" in it); without it the disk is plain AmigaOS.
# SIZE_MB: 48 (the most a hardfile without bitmap extension blocks holds, tools/mkhdf.py).
#
# The disk is laid out as the Installer would leave it: Workbench and Extras in the root, Storage
# in SYS:Storage, the A1200 modules' icon.library and workbench.library, the PAL and NTSC monitors,
# Fonts, Locale and the hard-disk Startup-Sequence (Install3_1_4.adf:Update/Startup-HardDrive).
# The screen is PAL High Res Laced 640 x 342, which the SE shows line for line.
#
# Alice68's own: C:HDMILog and LIBS:VideoBuffers/videocoreiv.buffer (amiga/build.sh), the HDMI
# card's driver: unit 0 the HDMI output, unit 1 the SE's screen; DEVS:alice68scsi.device, the SE's
# own SCSI disks (read-only), and C:Alice68, whose SCSI subcommand lists them.
#
# PrismOS is installed as its PrismOS-Install would install it (that program's steps, done here):
# the package's PrismOS drawer as SYS:PrismOS; SYS:PrismOS/newintuition, newwb and exec-accelerator
# switched on; SYS:Prefs/PrismOS and SYS:Prefs/Screens with their icons; DEVS:Monitors/PrismOS-AutoMode
# and PrismOS-WallGuard; S:User-Startup made of the package's S/UserStartup-block and the AutoMode
# block (there is no User-Startup before it, so SYS:PrismOS/no-user-startup says so). The package's
# videocore.buffer is left out (it is for the Pi 4; on the SE's Pi 3 it steps aside), and
# ENVARC:PrismOS/CardDriver and SecondDisplay name videocoreiv.buffer's two units, so the first boot
# finds the HDMI card and the SE as the second display. The whole package is also kept as
# SYS:PrismOS-Package, to install again or remove ("Remove PrismOS").
#
# EXTRA=DIR (in the environment): a drawer of your own programs, merged into the disk's root as it
# is laid out there (DIR/C/Boing becomes C:Boing, DIR/Demos/... SYS:Demos/...), before anything else,
# so its files win.
#
# Your disks and PrismOS are yours: nothing of them is in the repository, and the result is written
# where you say, never into it.
set -e
[ $# -ge 2 ] || { sed -n '6,7p' "$0"; exit 1; }
OS=$1; OUT=$2; PKG=${3:-}; SIZE=${4:-48}
here=$(cd "$(dirname "$0")/.." && pwd)
for f in Workbench3_1_4 Extras3_1_4 Storage3_1_4 Install3_1_4 ModulesA1200_3.1.4 Fonts Locale; do
    [ -f "$OS/$f.adf" ] || { echo "$OS/$f.adf is missing"; exit 1; }
done
for f in videocoreiv.buffer HDMILog alice68scsi.device Alice68; do
    [ -f "$here/amiga/out/$f" ] || { echo "amiga/out/$f is missing: run amiga/build.sh first"; exit 1; }
done
work=$(mktemp -d)
trap 'find "$work" -type f -delete; find "$work" -depth -type d -empty -delete' EXIT   # (our own temporary files only)

python3 "$here/tools/adf.py" get "$OS/Install3_1_4.adf" Update/Startup-HardDrive "$work/Startup-Sequence"
# ENVARC:Sys/screenmode.prefs: FORM PREF, PRHD (version 0, type 0, flags 0), SCRM (struct
# ScreenModePrefs: 4 reserved longs, DisplayID, Width, Height, Depth, Control): PAL High Res Laced
python3 - "$work/screenmode.prefs" <<'EOF'
import struct, sys
prhd = struct.pack('>BBI', 0, 0, 0)
scrm = struct.pack('>4IIHHHH', 0, 0, 0, 0, 0x29004, 640, 342, 2, 0)    # PAL_MONITOR_ID | HIRESLACE_KEY, 4 colours
body = b'PREF' + b'PRHD' + struct.pack('>I', len(prhd)) + prhd + b'SCRM' + struct.pack('>I', len(scrm)) + scrm
open(sys.argv[1], 'wb').write(b'FORM' + struct.pack('>I', len(body)) + body)
EOF

items=(--file "$work/Startup-Sequence:S/Startup-Sequence"
       --file "$work/screenmode.prefs:Prefs/Env-Archive/Sys/screenmode.prefs"
       --file "$here/amiga/out/HDMILog:C/HDMILog"
       --file "$here/amiga/out/Alice68:C/Alice68"
       --file "$here/amiga/out/alice68scsi.device:Devs/alice68scsi.device"
       --file "$here/amiga/out/videocoreiv.buffer:Libs/VideoBuffers/videocoreiv.buffer")
if [ -n "${EXTRA:-}" ]; then
    [ -d "$EXTRA" ] || { echo "EXTRA=$EXTRA is not a directory"; exit 1; }
    items+=(--dir "$EXTRA:")
fi

if [ -n "$PKG" ]; then
    pkgdir=$work/pkg
    mkdir -p "$pkgdir"
    if [ -f "$PKG" ]; then
        (cd "$pkgdir" && unzip -q "$PKG")
        PKG=$(dirname "$(find "$pkgdir" -name PrismOS-Install -type f | head -1)")
    fi
    P=$PKG/PrismOS
    [ -f "$PKG/PrismOS-Install" ] && [ -f "$P/S/UserStartup-block" ] && [ -f "$P/Modules/NewIntuition.library" ] ||
        { echo "$PKG doesn't look like the PrismOS package (PrismOS-Install, PrismOS/S/UserStartup-block)"; exit 1; }
    printf 'on\n' > "$work/on"
    printf 'There was no S:User-Startup before PrismOS was installed.\n' > "$work/no-user-startup"
    { cat "$P/S/UserStartup-block"
      printf '%s\n' ';BEGIN PrismOS-AutoMode' "; the screen came up in the display's own mode - keep it" \
        'IF EXISTS SYS:PrismOS/C/AutoMode' '  SYS:PrismOS/C/AutoMode CONFIRM' 'EndIF' ';END PrismOS-AutoMode'
    } > "$work/User-Startup"
    printf 'LIBS:VideoBuffers/videocoreiv.buffer' > "$work/CardDriver"
    printf 'LIBS:VideoBuffers/videocoreiv.buffer,1' > "$work/SecondDisplay"
    items+=(--file "$work/User-Startup:S/User-Startup"
            --file "$work/CardDriver:Prefs/Env-Archive/PrismOS/CardDriver"
            --file "$work/SecondDisplay:Prefs/Env-Archive/PrismOS/SecondDisplay")
fi

items+=(--adf "$OS/Workbench3_1_4.adf" --adf "$OS/Extras3_1_4.adf" --adf "$OS/Storage3_1_4.adf:Storage"
        --get "$OS/ModulesA1200_3.1.4.adf:LIBS/icon.library:Libs/icon.library"
        --get "$OS/ModulesA1200_3.1.4.adf:LIBS/workbench.library:Libs/workbench.library"
        --get "$OS/Storage3_1_4.adf:Monitors/PAL:Devs/Monitors/PAL" --get "$OS/Storage3_1_4.adf:Monitors/PAL.info:Devs/Monitors/PAL.info"
        --get "$OS/Storage3_1_4.adf:Monitors/NTSC:Devs/Monitors/NTSC" --get "$OS/Storage3_1_4.adf:Monitors/NTSC.info:Devs/Monitors/NTSC.info"
        --adf "$OS/Fonts.adf:Fonts" --adf "$OS/Locale.adf:Locale")

if [ -n "$PKG" ]; then
    # (Storage/Framebuffers stays in SYS:PrismOS: memory.buffer and network.buffer are there to try)
    items+=(--dir "$P:PrismOS"
            --file "$work/on:PrismOS/newintuition" --file "$work/on:PrismOS/newwb" --file "$work/on:PrismOS/exec-accelerator"
            --file "$work/no-user-startup:PrismOS/no-user-startup"
            --file "$P/C/PrismPrefs:Prefs/PrismOS" --file "$P/Icons/PrismOS.info:Prefs/PrismOS.info"
            --file "$P/C/Screens:Prefs/Screens" --file "$PKG/Prefs-Screens.info:Prefs/Screens.info"
            --file "$P/C/AutoMode:Devs/Monitors/PrismOS-AutoMode" --file "$P/C/WallGuard:Devs/Monitors/PrismOS-WallGuard"
            --dir "$PKG:PrismOS-Package")
    [ -f "$(dirname "$PKG")/PrismOS.info" ] && items+=(--file "$(dirname "$PKG")/PrismOS.info:PrismOS-Package.info")
fi

python3 "$here/tools/mkhdf.py" "$OUT" "$SIZE" Workbench "${items[@]}" --check
