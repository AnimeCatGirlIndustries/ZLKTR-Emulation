#!/bin/sh
# SPDX-License-Identifier: MIT
# Host tests of the machine's device models that are written as cores with no QEMU in them
# (machine/nand.c, apbh.c, gpmi.c, bch.c, gc3d.c, ...): each is compiled with its test and run.
#   sh tests/models/run.sh [model]
# Uses $CC if set, otherwise zig cc.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
D="$HERE/machine"
if [ "$#" -gt 1 ] || [ "${1-all}" = "" ]; then
  echo "usage: $0 [model]" >&2
  exit 2
fi
model=${1-all}
matched=false
mkdir -p "$HERE/build"
OUT=$(mktemp -d "$HERE/build/models.XXXXXXXX")
trap 'rm "$OUT"/*_test 2>/dev/null || true; rmdir "$OUT"' EXIT
trap 'exit 1' HUP INT TERM
CC=${CC:-zig cc}
# one test per line: its name, then the cores it is built with. Built from the models'
# directory with relative names: the checkout's path may hold a space.
T=../tests/models
cd "$D"
run() {
  name=$1; shift
  if [ "$model" != all ] && [ "$model" != "$name" ]; then return; fi
  matched=true
  sources=""
  for core in "$@"; do sources="$sources $core.c"; done
  $CC -std=c11 -Wall -Wextra -Werror -Wshadow -Wmissing-prototypes -Wstrict-prototypes -O1 \
    -fsanitize=undefined -fno-sanitize-recover=undefined -DXZ_HOST_TEST -I . \
    $sources "$T/${name}_test.c" -o "$OUT/${name}_test"
  "$OUT/${name}_test"
}
run events
run nand nand
run apbh apbh
run bch bch
run gpmi gpmi bch apbh nand
run ocotp ocotp
run tempmon tempmon
run gpc gpc
run iomuxc iomuxc
run mmdc mmdc
run gc3d gc3d
run rtl8309 rtl8309
run erp erp mcu_check
run pnl pnl mcu_check
run mxr mxr mcu_check
run jog jog mcu_check
run ipu ipu
run pwm pwm
run sound sound
run usb_midi usb_midi
run tsc2007 tsc2007
run wire wire
run boothost boothost
run mcu_check mcu_check
run tusb4020 tusb4020
run ack ack
if ! "$matched"; then
  echo "unknown model: $model" >&2
  exit 2
fi
