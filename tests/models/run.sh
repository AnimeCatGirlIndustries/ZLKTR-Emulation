#!/bin/sh
# SPDX-License-Identifier: MIT
# Host tests of the machine's device models that are written as cores with no QEMU in them
# (machine/nand.c, apbh.c, gpmi.c, bch.c, gc3d.c, ...): each is compiled with its test and run.
#   sh tests/models/run.sh
# Uses $CC if set, else zig's C compiler, which every build host of this project has.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
D="$HERE/machine"
OUT="$HERE/build/models"
CC=${CC:-zig cc}
mkdir -p "$OUT"
# one test per line: its name, then the cores it is built with. Built from the models'
# directory with relative names: the checkout's path may hold a space.
T=../tests/models
cd "$D"
run() {
  name=$1; shift
  sources=""
  for core in "$@"; do sources="$sources $core.c"; done
  $CC -std=c11 -Wall -Wextra -Werror -Wshadow -Wmissing-prototypes -Wstrict-prototypes -O1 \
    -fsanitize=undefined -fno-sanitize-recover=undefined -DXZ_HOST_TEST -I . \
    $sources "$T/${name}_test.c" -o "$OUT/${name}_test"
  "$OUT/${name}_test"
}
run nand nand
run apbh apbh
run bch bch
run gpmi gpmi bch apbh nand
run ocotp ocotp
run tempmon tempmon
run gpc gpc
run mmdc mmdc
run gc3d gc3d
run rtl8309 rtl8309
run mcu_frames mcu_frames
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
run mcu_check mcu_check
run tusb4020 tusb4020
