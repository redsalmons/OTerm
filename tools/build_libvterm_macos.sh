#!/bin/bash
# Build libvterm as a dylib for arm64-osx and x64-osx into vcpkg_installed/.
# vcpkg has no libvterm port and Homebrew bottles require macOS 26, so we
# build from source here with a macOS 11.0 deployment target.
#
# Usage: tools/build_libvterm_macos.sh [libvterm-source-dir]
#   The source dir defaults to third_party/libvterm (a neovim/libvterm clone;
#   CI pins commit 934bc2fbf21800ac3458a499df8820ca5fb45fd3).
set -euo pipefail

SRC="${1:-third_party/libvterm}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$SRC"

# Generate encoding tables once (normally done by the libtool Makefile).
for t in src/encoding/*.tbl; do
    inc="${t%.tbl}.inc"
    [ -f "$inc" ] || perl -CSD tbl2inc_c.pl "$t" > "$inc"
done

for spec in "arm64:arm64-osx" "x86_64:x64-osx"; do
    arch="${spec%%:*}"
    triplet="${spec##*:}"
    dest="${ROOT}/vcpkg_installed/${triplet}"
    bld="build-${arch}"

    rm -rf "$bld"
    mkdir -p "$bld" "$dest/lib" "$dest/include" "$dest/lib/pkgconfig"

    objs=()
    for f in src/*.c; do
        o="${bld}/$(basename "$f" .c).o"
        clang -arch "$arch" -mmacosx-version-min=11.0 -Iinclude -Isrc -std=c99 -fPIC -O2 -c "$f" -o "$o"
        objs+=("$o")
    done
    clang -dynamiclib -arch "$arch" -mmacosx-version-min=11.0 \
        -install_name @rpath/libvterm.dylib -o "${bld}/libvterm.dylib" "${objs[@]}"
    install_name_tool -id "@rpath/libvterm.dylib" "${bld}/libvterm.dylib"

    cp "${bld}/libvterm.dylib" "${dest}/lib/"
    cp include/*.h "${dest}/include/"
    cat > "${dest}/lib/pkgconfig/vterm.pc" <<'EOF'
prefix=${pcfiledir}/../..
libdir=${prefix}/lib
includedir=${prefix}/include

Name: vterm
Description: Abstract VT220/Xterm/ECMA-48 emulation library
Version: 0.3.3
Libs: -L${libdir} -lvterm
Cflags: -I${includedir}
EOF
    echo "built libvterm ${arch} -> ${dest}/lib"
done
