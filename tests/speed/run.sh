#!/bin/sh
# SPDX-License-Identifier: MIT
# The emulator's own speed: boots KERNEL_DIR's utility kernel with an initramfs holding only
# tests/speed/init.c, under the lease, and says the host's time for a fixed amount of the
# guest's work, for each emulator given (its zlktr-emu command and any options after it).
# What the figures mean is in probe.py. They are reported, never judged.
#   sh tests/speed/run.sh KERNEL_DIR "ZLKTR_EMU [OPTION...]" ...
# Needs zig (for the program), uv, and the lease (ZLKTR_SERVICES_DIR, and XS_STORE for its store).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
K=$1; shift
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
zig cc -target arm-linux-musleabihf -mcpu=cortex_a9 -static -O2 "$HERE/init.c" -o "$WORK/init"
uv run --no-project python -I "$HERE/cpio.py" "$WORK/init" "$WORK/speed.cpio"
uv run --no-project python -I "$HERE/probe.py" "$K" "$WORK/speed.cpio" "$@"
