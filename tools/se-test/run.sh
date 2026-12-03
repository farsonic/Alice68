#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# The SE board's screen conversion on the PC (expect "ALL OK"); with a file
# name, also writes that frame's SE picture as a PBM: run.sh out.pbm
set -e
cd "$(dirname "$0")"
X=../../third_party/Emu68/src/alice/se
out=${TMPDIR:-/tmp}/alice68-se-test
cc -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -I$X -o "$out" se_test.c $X/se_screen.c
"$out" "$@"
cc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-variable -fsanitize=address,undefined -I$X -o "$out-adb" adb_test.c $X/se_adb.c
"$out-adb"
cc -std=gnu11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -I$X -I$X/.. -o "$out-scsi" scsi_test.c $X/se_scsi.c
"$out-scsi"
