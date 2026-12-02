#!/bin/bash
# run-qemu-pi3.sh - the SE board's bench: an Alice68 bench kernel on QEMU's Raspberry Pi 3
# (docs/SE-BRINGUP.md, "The bench"). The kernel's log goes to LOGDIR/alice68.log; the
# screen (the SE's 512 x 342 picture, in the middle of the Pi's frame buffer) is
# photographed every SHOT seconds as LOGDIR/shot-N.png.
# SPDX-License-Identifier: GPL-2.0-only
#
#   ROM=your-kickstart DTB=bcm2710-rpi-3-b.dtb tools/run-qemu-pi3.sh SECONDS [kernel options...]
#
# env: ROM (your own 512 KB Kickstart, never in the repository), DTB (the Raspberry Pi
# firmware's bcm2710-rpi-3-b.dtb, from the Pi's boot partition: not ours to ship), IMG (default
# dist/se-bench/kernel8.img from BENCH=1 tools/build-alice68-se.sh), LOGDIR (default
# /tmp/alice68-bench), SHOT (default 60), SD (an SD card image, optional), LOCK (a directory
# that marks the bench as busy: one emulator at a time), USBIN=1 (a USB keyboard and mouse on the
# Pi's USB, for kernels built with USB=1; the monitor's sendkey and mouse_move drive them),
# QEMUARGS (more for QEMU, e.g. "-global bcm2835-fb.xres=1920 -global bcm2835-fb.yres=1080").
# The default options: enable_cache alice68.board=se bench.nosd (QEMU's SD controller keeps
# brcm-sdhc.device waiting for ever, so the SD drivers are left out).
set -u
SECS=${1:-120}; shift || true
here=$(cd "$(dirname "$0")/.." && pwd)
IMG=${IMG:-$here/dist/se-bench/kernel8.img}
ROM=${ROM:?set ROM to your Kickstart file}
DTB=${DTB:?set DTB to the Raspberry Pi firmware bcm2710-rpi-3-b.dtb}
LOGDIR=${LOGDIR:-/tmp/alice68-bench}
SHOT=${SHOT:-60}
LOCK=${LOCK:-/tmp/alice68-qemu.lock}
OPTS=${*:-enable_cache alice68.board=se bench.nosd}
mkdir -p "$LOGDIR"
mkdir "$LOCK" 2>/dev/null || { echo "the bench is busy ($LOCK)"; exit 9; }
trap 'rmdir "$LOCK"' EXIT
mon=$LOGDIR/monitor.sock
sd=()
[ -n "${SD:-}" ] && sd=(-drive "file=$SD,if=sd,format=raw")
[ -n "${USBIN:-}" ] && sd+=(-device usb-kbd -device usb-mouse)
qemu-system-aarch64 -M raspi3b -smp 4 -m 1G -display none \
  -kernel "$IMG" -dtb "$DTB" -initrd "$ROM" -append "$OPTS" "${sd[@]}" \
  -serial stdio -serial null -monitor "unix:$mon,server,nowait" \
  -accel tcg,tb-size=256 ${QEMUARGS:-} > "$LOGDIR/alice68.log" 2>&1 &
pid=$!
shot() {
    python3 - "$mon" "$LOGDIR/shot-$1.ppm" <<'EOF'
import socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
time.sleep(0.3)
s.send(('screendump %s\n' % sys.argv[2]).encode())
time.sleep(1.5)
s.close()
EOF
    python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])" \
        "$LOGDIR/shot-$1.ppm" "$LOGDIR/shot-$1.png" 2>/dev/null && rm -f "$LOGDIR/shot-$1.ppm"
}
t=0
while [ $t -lt "$SECS" ]; do
    step=$SHOT; [ $((t + step)) -gt "$SECS" ] && step=$((SECS - t))
    sleep "$step"; t=$((t + step))
    kill -0 $pid 2>/dev/null || break
    shot $t
done
kill $pid 2>/dev/null
wait $pid 2>/dev/null
echo "log: $LOGDIR/alice68.log ($(wc -l < "$LOGDIR/alice68.log") lines); shots: $(ls "$LOGDIR"/shot-*.png 2>/dev/null | tr '\n' ' ')"
