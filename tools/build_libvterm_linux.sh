#!/bin/bash
# Build libvterm as a static archive for Linux into
# third_party/libvterm/build-linux/libvterm.a. vcpkg has no libvterm port,
# so we compile it straight from the neovim/libvterm sources.
#
# Usage: tools/build_libvterm_linux.sh [libvterm-source-dir]
#   The source dir defaults to third_party/libvterm (CI pins commit
#   934bc2fbf21800ac3458a499df8820ca5fb45fd3).
set -euo pipefail

SRC="${1:-third_party/libvterm}"
cd "$SRC"

# Generate encoding tables once (normally done by the libtool Makefile).
for t in src/encoding/*.tbl; do
    inc="${t%.tbl}.inc"
    [ -f "$inc" ] || perl -CSD tbl2inc_c.pl "$t" > "$inc"
done

rm -rf build-linux
mkdir -p build-linux
objs=()
for f in src/*.c; do
    o="build-linux/$(basename "$f" .c).o"
    cc -Iinclude -Isrc -std=c99 -fPIC -O2 -c "$f" -o "$o"
    objs+=("$o")
done
ar rcs build-linux/libvterm.a "${objs[@]}"
echo "built libvterm -> $SRC/build-linux/libvterm.a"
