#!/bin/bash
# build-alice68-se.sh - Alice68 kernels for the Macintosh SE board (alice68.board=se,
# docs/SE-BRINGUP.md): the Raspberry Pi 3 kernel (3B, 3B+, 3A+, Zero 2 W) for a PiStorm in
# the SE's 68000 socket, and the bench kernel for QEMU's Raspberry Pi 3.
# SPDX-License-Identifier: GPL-2.0-only
#
#   ARM_GNU_TOOLCHAIN=<arm-gnu-toolchain-15.x-...-aarch64_be-none-linux-gnu> \
#     bash tools/build-alice68-se.sh            -> dist/se/kernel8.img        (Pi 3)
#     BENCH=1 bash tools/build-alice68-se.sh    -> dist/se-bench/kernel8.img  (QEMU, tools/run-qemu-pi3.sh)
#     USB=1 ...                                 with FRF's TinyUSB host on the Pi 3's DWC2 (keyboards, mice,
#                                               pads, USB sticks): experimental
#
# The Pi 4 kernel needs nothing of this: tools/build-alice68-pi4.sh builds the SE board in too
# (it is chosen in cmdline.txt). The PowerPC ROM is left out (EMU68_SKIP_PPC_ROM), as ppc_enable
# is off on Alice68.
set -e
P=${AGA_PISTORM_ROOT:-$(cd "$(dirname "$0")/.." && pwd)}
SRC=$P/third_party/Emu68
if [ -n "$BENCH" ]; then
    OUT=${AGA_OUT:-$P/dist/se-bench}; B=${AGA_BUILD:-/tmp/alice68-se-bench-build}; X=-DALICE68_BENCH=ON
else
    OUT=${AGA_OUT:-$P/dist/se}; B=${AGA_BUILD:-/tmp/alice68-se-build}; X=-DALICE68_BENCH=OFF
fi
U=OFF; [ -n "$USB" ] && U=ON
[ -x "$ARM_GNU_TOOLCHAIN/bin/aarch64_be-none-linux-gnu-gcc" ] || { echo "set ARM_GNU_TOOLCHAIN"; exit 1; }
mkdir -p "$OUT"
# an earlier build is moved aside, not deleted
[ ! -e "$B" ] || mv "$B" "$B.old.$(date +%s)"
cmake -S "$SRC" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DTARGET=raspi64 -DVARIANT=pistorm-classic \
      -DCMAKE_TOOLCHAIN_FILE="$SRC/toolchains/aarch64_be-arm-gnu.cmake" \
      -DEMU68_SKIP_FIRMWARE=ON -DEMU68_SKIP_PPC_ROM=ON -DAGA_PISTORM="$P" -DAGA_PI3=ON $X \
      -DFRF_VIRTUAL_AGA=ON -DFRF_USB_HOST=$U -DFRF_USB_NATIVE_DWC2=$U -DFRF_USB_TINYUSB=$U \
      -DFRF_TINYUSB_MSC_WRITE=ON -DFRF_USB_DIAG_HOLD=OFF -DFRF_USB_PASSIVE_TEST=OFF \
      -DFRF_NET_Z2_BRIDGE=OFF -DFRF_RTG_HANDOFF=OFF -DFRF_WIFI_SD1_ENUM=OFF -DFRF_KBD_ACK_RECOVERY=ON \
      -DAGA_DIAG=OFF -DAGA_PROBES=OFF > "$OUT/cfg.log" 2>&1 || { tail -30 "$OUT/cfg.log"; exit 1; }
ninja -C "$B" > "$OUT/build.log" 2>&1 || { grep -E "error|undefined|FAILED" "$OUT/build.log" | head -40; exit 1; }
zcat "$B/Emu68.img.gz" > "$OUT/kernel8.img"
W=$(head -c 4 "$OUT/kernel8.img" | xxd -p)
[ "${W:6:2}" = "14" ] || { echo "BAD first word $W"; exit 1; }
echo "kernel8.img: $(wc -c < "$OUT/kernel8.img") bytes, first word $W"
strings -a "$OUT/kernel8.img" | grep -m1 'VER: Alice68'
sha256sum "$OUT/kernel8.img"
