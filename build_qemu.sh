#!/bin/sh
# SPDX-License-Identifier: MIT
# qemu-system-arm with this checkout's machine (machine/) and patches (patches/), into
# build/qemu/. QEMU's release is fetched once into the main checkout's .cache/qemu/; each
# checkout (a worktree included) gets its own tree there. docs/interface.md, "Building QEMU", says why.
set -eu
# the count of compilers a caller names, refused here, before anything is fetched or made
case ${ZLKTR_BUILD_JOBS:-} in
  *[!0-9]*|0*) echo "ZLKTR_BUILD_JOBS names $ZLKTR_BUILD_JOBS, which is not a count of jobs" >&2; exit 2 ;;
esac
VERSION=10.2.1
HERE=$(cd "$(dirname "$0")" && pwd)
# the trees live in the project, under the main checkout's .cache/qemu/, which its worktrees
# share. The main checkout is the working tree of git's common directory: its parent, or, for a
# submodule (whose common directory is in the superproject's .git/modules/), the tree its
# core.worktree names. QEMU's configure refuses a path with a space or a colon in it
COMMON=$(git -C "$HERE" rev-parse --path-format=absolute --git-common-dir)
TREE=$(git --git-dir="$COMMON" config core.worktree || true)
if [ -n "$TREE" ]; then
  MAIN=$(cd "$COMMON" && cd "$TREE" && pwd)
else
  MAIN=$(dirname "$COMMON")
fi
ROOT="$MAIN/.cache/qemu"
case "$ROOT" in *" "*|*:*) echo "the checkout's path ($MAIN) must not contain spaces or colons: QEMU's configure refuses them"; exit 2 ;; esac
# one tree per checkout, named by the checkout's path, so checkouts never share one
ID=$(basename "$HERE" | tr -c 'A-Za-z0-9_.\n-' '_')-$(printf '%s' "$HERE" | shasum | cut -c1-8)
PRISTINE="$ROOT/pristine/qemu-$VERSION"
WORK="$ROOT/checkouts/$ID"
SRC="$WORK/src"
OUT="$HERE/build/qemu"
mkdir -p "$ROOT/pristine" "$WORK" "$OUT"
if [ ! -d "$PRISTINE" ]; then
  [ -f "$ROOT/qemu-$VERSION.tar.xz" ] ||
    curl -fsSL -o "$ROOT/qemu-$VERSION.tar.xz" "https://download.qemu.org/qemu-$VERSION.tar.xz"
  tar -C "$ROOT/pristine" -xf "$ROOT/qemu-$VERSION.tar.xz"
fi
# The tree is QEMU's release with the machine hooked in and patches/ applied, the series
# recorded in the tree (.xz-patches: each patch's SHA-256, in order). A tree whose series is
# not the checkout's is made again from the release: a patch may change what an earlier one
# changed, so a series is applied whole to a fresh tree, never patch by patch over an old one.
SERIES=$(for p in "$HERE"/patches/*.patch; do [ -f "$p" ] && shasum -a 256 "$p" | cut -d' ' -f1; done)
if [ -d "$SRC" ] && [ "$(cat "$SRC/.xz-patches" 2>/dev/null)" != "$SERIES" ]; then
  rm -rf "$SRC"
fi
if [ ! -d "$SRC" ]; then
  # a copy-on-write clone where the file system has them (APFS), a plain copy elsewhere
  cp -cR "$PRISTINE" "$SRC" 2>/dev/null || cp -R "$PRISTINE" "$SRC"
  # hook the machine's directory into hw/arm once; the board uses virtio-mmio, which the
  # sabrelite Kconfig entry does not select
  printf "subdir('xdj-xz')\n" >> "$SRC/hw/arm/meson.build"
  awk '{print} /^config SABRELITE$/ {print "    select VIRTIO_MMIO"}' "$SRC/hw/arm/Kconfig" > "$SRC/hw/arm/Kconfig.new"
  mv -f "$SRC/hw/arm/Kconfig.new" "$SRC/hw/arm/Kconfig"
  # Correct upstream device behavior through tracked patches, before compiling. git apply,
  # not patch: BSD and GNU patch disagree on these files, git apply reads them the same
  # everywhere. The ceiling keeps git from taking the tree for part of this checkout
  for p in "$HERE"/patches/*.patch; do
    [ -f "$p" ] || continue
    if ! GIT_CEILING_DIRECTORIES="$WORK" git -C "$SRC" apply -p1 "$p"; then
      echo "QEMU patch does not match source: $p" >&2
      rm -rf "$SRC"
      exit 1
    fi
  done
  printf '%s\n' "$SERIES" > "$SRC/.xz-patches"
fi
# the machine: the board and one file per device model, with a meson.build listing every .c
# file, so a new model is a new file and nothing else
# (a file is copied only when its contents differ, and the list rewritten only when it
# changes, so a rebuild compiles only what was edited. The copy takes the time of the copying,
# not the file's own: an edit made while an earlier build was still compiling is older than
# that build's object, and ninja, which goes by times, would never compile it)
M="$SRC/hw/arm/xdj-xz"
mkdir -p "$M"
for f in "$M"/*.c "$M"/*.h; do
  [ -e "$f" ] && [ ! -e "$HERE/machine/$(basename "$f")" ] && rm -f "$f"
done
for f in "$HERE"/machine/*.c "$HERE"/machine/*.h; do
  cmp -s "$f" "$M/$(basename "$f")" || cp "$f" "$M/"
done
{
  printf "arm_common_ss.add(when: 'CONFIG_SABRELITE', if_true: files(\n"
  for f in "$M"/*.c; do printf "  '%s',\n" "$(basename "$f")"; done
  printf "))\n"
} > "$M/meson.build.new"
if cmp -s "$M/meson.build.new" "$M/meson.build"; then rm -f "$M/meson.build.new"; else mv -f "$M/meson.build.new" "$M/meson.build"; fi
mkdir -p "$WORK/obj"
cd "$WORK/obj"
# configure would take the first python3 on the path, which on a bare shell is the system's,
# too old for it. It is given the project's interpreter (.python-version, uv's own) instead
[ -f build.ninja ] || "$SRC/configure" --python="$(cd "$HERE" && uv python find)" \
  --target-list=arm-softmmu --disable-docs --disable-werror \
  --disable-guest-agent --disable-tools --enable-slirp
# as many compilers as the host has processors, or the cap a caller names: the umbrella's
# tools/wide gives ZLKTR_BUILD_JOBS to a build that is to leave the host room
if [ -n "${ZLKTR_BUILD_JOBS:-}" ]; then ninja -j "$ZLKTR_BUILD_JOBS" qemu-system-arm; else ninja qemu-system-arm; fi
# replace, not overwrite: macOS kills a signed binary whose file was rewritten in place. The
# linker's ad-hoc signature travels with the copy
rm -f "$OUT/qemu-system-arm"
cp qemu-system-arm "$OUT/qemu-system-arm"
"$OUT/qemu-system-arm" -M help | grep xdj-xz
