#!/bin/bash
# se-bench-disk.sh - the SE board's bench Workbench: your Workbench 3.1.4 floppy with the A1200
# modules it needs added and its screen set to fit the SE (docs/SE-BRINGUP.md, step 7), joined
# to your Kickstart as one initramfs for tools/run-qemu-pi3.sh.
# SPDX-License-Identifier: GPL-2.0-only
#
#   tools/se-bench-disk.sh KICKSTART WORKBENCH.adf MODULESA1200.adf OUT.rom
#
# Workbench 3.1.4 on a 3.1.4 A1200 ROM takes icon.library and workbench.library from LIBS:,
# which only an installed system has (they are on the Modules disk). The floppy has 38 KB free,
# so the DataTypes classes, printer.device with its PostScript file, bullet.library and
# MultiView are left out to make room. The screen: PAL High Res Laced, 640 x 342, which the SE
# shows line for line (se.fit=scale). The disks are yours and stay outside the repository: the
# result is written where you say, never into it.
set -e
[ $# -eq 4 ] || { sed -n '6,7p' "$0"; exit 1; }
KICK=$1; WB=$2; MOD=$3; OUT=$4
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
adf="python3 $here/adf.py"
cp "$WB" "$work/wb.adf"
$adf rm "$work/wb.adf" Classes/DataTypes Devs/printer.device Devs/postscript_init.ps \
    Libs/bullet.library Utilities/MultiView Utilities/MultiView.info
for l in icon.library workbench.library; do
    $adf get "$MOD" "LIBS/$l" "$work/$l"
    $adf put "$work/wb.adf" "Libs/$l" "$work/$l"
done
# ENVARC:Sys/screenmode.prefs: FORM PREF, PRHD (version 0, type 0, flags 0), SCRM
# (struct ScreenModePrefs: 4 reserved longs, DisplayID, Width, Height, Depth, Control)
python3 - "$work/screenmode.prefs" <<'EOF'
import struct, sys
PAL_HIRESLACE = 0x00029004          # PAL_MONITOR_ID | HIRESLACE_KEY
prhd = struct.pack('>BBI', 0, 0, 0)
scrm = struct.pack('>4IIHHHH', 0, 0, 0, 0, PAL_HIRESLACE, 640, 342, 2, 0)
body = b'PREF' + b'PRHD' + struct.pack('>I', len(prhd)) + prhd + b'SCRM' + struct.pack('>I', len(scrm)) + scrm
open(sys.argv[1], 'wb').write(b'FORM' + struct.pack('>I', len(body)) + body)
EOF
$adf put "$work/wb.adf" Prefs/Env-Archive/Sys/screenmode.prefs "$work/screenmode.prefs"
$adf free "$work/wb.adf"
cat "$KICK" "$work/wb.adf" > "$OUT"
for f in "$work"/*; do rm -f "$f"; done
rmdir "$work"
echo "$OUT: Kickstart and the bench Workbench ($(wc -c < "$OUT") bytes)"
