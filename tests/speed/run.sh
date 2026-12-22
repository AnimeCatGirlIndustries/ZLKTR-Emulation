#!/bin/sh
# SPDX-License-Identifier: MIT
# The machine's own speed: boots KERNEL_DIR's utility kernel with an initramfs holding only
# tests/speed/init.c, under the lease, and says the kernel's time to `Run /init` and the
# probe's loop times, for each emulator given (its zlktr-emu command and any options after it).
#   sh tests/speed/run.sh KERNEL_DIR "XZ_EMU [OPTION...]" ...
# Needs zig (for the probe), uv, and the lease (ZLKTR_SERVICES_DIR, and XS_STORE for its store).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
K=$1; shift
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
zig cc -target arm-linux-musleabihf -mcpu=cortex_a9 -static -O2 "$HERE/init.c" -o "$WORK/init"
uv run --no-project python -I "$HERE/cpio.py" "$WORK/init" "$WORK/speed.cpio"
failed=0
for emu in "$@"; do
  run="$WORK/run"
  rm -rf "$run"; mkdir -p "$run"
  # shellcheck disable=SC2086
  set -- $emu
  xz=$1; shift
  "$xz" direct --run "$run" --wait 900 "$@" --kernel "$K/zImage" --dtb "$K/imx6q-xdj-xz-emu.dtb" \
    --initrd "$WORK/speed.cpio" > "$run/out.log" 2>&1 &
  pid=$!
  n=0
  # Until the probe is done, the machine's command has ended, or 600 s.
  until grep -q "speed: done" "$run/console.log" 2>/dev/null || ! kill -0 "$pid" 2>/dev/null || [ $n -ge 600 ]; do sleep 1; n=$((n + 1)); done
  init=$(grep -a "Run /init" "$run/console.log" 2>/dev/null | sed 's/^\[ *\([0-9.]*\)\].*/\1/')
  loops=$(grep -a "speed: loop" "$run/console.log" 2>/dev/null | sed 's/.*loop \([0-9]*\) ms/\1/' | tr '\n' ' ')
  if [ -z "$init" ] || [ -z "$loops" ]; then
    # No measurement is a failure, said with what the machine's command said.
    echo "speed: $emu: no measurement after $n s; the command said:"
    cat "$run/out.log" 2>/dev/null || true
    failed=1
  else
    echo "speed: $emu: Run /init at $init s; loops ${loops}ms"
  fi
  "$xz" stop --run "$run" > /dev/null || true
  wait || true
done
[ "$failed" = 0 ]
