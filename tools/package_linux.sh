#!/bin/bash
# package_linux.sh <deb|rpm|both> <distro-label>
#
# Packages build/bin/OceanTerm as a native installer with real dependency
# declarations. Two build flavors:
#   - distro build (system libs): dpkg-shlibdeps / rpmbuild auto-Requires
#     emit the full dynamic dependency set
#   - universal build (OTERM_STATIC_LINUX): the binary only NEEDs the
#     desktop stack; the .deb additionally emits "<pkg> | <pkg>t64"
#     alternatives so the same package installs on Ubuntu 22.04 and
#     24.04+ (t64 renames), and the .rpm's soname Requires work on both
#     Fedora and openSUSE.
#
# Runtime resources resolve relative to the executable, so the payload goes
# to /opt/oceanterm/ (binary + locales/ + manual/ together) and /usr/bin gets
# an oceanterm symlink — /proc/self/exe follows the symlink to the real dir.
set -euo pipefail

FMT="${1:?usage: package_linux.sh <deb|rpm|both> <distro-label>}"
DISTRO="${2:?usage: package_linux.sh <deb|rpm|both> <distro-label>}"

PKG=oceanterm
VER="$(cat VERSION)"
ROOT="$(pwd)"

case "$(uname -m)" in
    x86_64)  RPMARCH=x86_64; DEBARCH=amd64; OUTARCH=x86_64 ;;
    aarch64) RPMARCH=aarch64; DEBARCH=arm64; OUTARCH=arm64 ;;
    *) echo "unsupported arch: $(uname -m)" >&2; exit 1 ;;
esac

OUTBASE="OceanTerm-linux-${DISTRO}-${OUTARCH}-${VER}"

# ---------- shared payload staging ----------
PAYLOAD="$ROOT/.pkg-payload"
rm -rf "$PAYLOAD"
mkdir -p "$PAYLOAD/opt/$PKG" "$PAYLOAD/usr/bin" \
         "$PAYLOAD/usr/share/applications" \
         "$PAYLOAD/usr/share/icons/hicolor/scalable/apps"

cp "build/bin/OceanTerm" "$PAYLOAD/opt/$PKG/"
[ -d locales ] && cp -R locales "$PAYLOAD/opt/$PKG/"
[ -d docs/manual ] && cp -R docs/manual "$PAYLOAD/opt/$PKG/manual"
ln -sf "/opt/$PKG/OceanTerm" "$PAYLOAD/usr/bin/$PKG"
cp OceanTerm.svg "$PAYLOAD/usr/share/icons/hicolor/scalable/apps/$PKG.svg"
cat > "$PAYLOAD/usr/share/applications/$PKG.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=OceanTerm
Comment=Modern SSH/SFTP terminal
Exec=/usr/bin/$PKG
Icon=$PKG
Terminal=false
Categories=System;TerminalEmulator;
EOF

build_deb() {
    local ST="$ROOT/.pkg-deb"
    rm -rf "$ST"
    mkdir -p "$ST/DEBIAN"
    cp -a "$PAYLOAD/." "$ST/"

    # Resolved from the binary's DT_NEEDED against the installed distro
    # packages — tracks whatever the image ships. dpkg-shlibdeps insists
    # on a debian source tree, so give it a minimal debian/control.
    local SHLIB="$ROOT/.pkg-shlibdeps"
    rm -rf "$SHLIB" && mkdir -p "$SHLIB/debian"
    printf 'Source: %s\nPackage: %s\nArchitecture: %s\nMaintainer: bo yang <yangbo_889@163.com>\nDescription: x\n' \
        "$PKG" "$PKG" "$DEBARCH" > "$SHLIB/debian/control"
    # --ignore-missing-info: the static build can NEEDED a vcpkg-built .so
    # (dbus builds shared-only) which maps to no dpkg package — declared
    # explicitly below instead.
    local RAW
    RAW="$(cd "$SHLIB" && dpkg-shlibdeps -O --ignore-missing-info "$ROOT/build/bin/OceanTerm" | sed 's/^shlibs:Depends=//')"
    rm -rf "$SHLIB"

    # Universal packages must also install where Ubuntu 24.04+ renamed
    # libraries to <name>t64. Emitting "name | nameT64" for every entry is
    # harmless — either alternative satisfies the dependency.
    local DEPS=""
    local IFS=','
    for d in $RAW; do
        d="${d# }"; d="${d% }"
        local base="${d%% (*}"
        case "$base" in
            *t64) DEPS+="$d, " ;;
            *)    DEPS+="$d | ${base}t64, " ;;
        esac
    done
    unset IFS
    DEPS="${DEPS%, }"

    # dpkg-shlibdeps skips libs it cannot map — declare them explicitly.
    if objdump -p "build/bin/OceanTerm" | grep -q 'NEEDED.*libdbus-1'; then
        DEPS="libdbus-1-3 | libdbus-1-3t64, $DEPS"
    fi

    local INSTALLED_SIZE
    INSTALLED_SIZE="$(du -sk "$ST" | cut -f1)"
    cat > "$ST/DEBIAN/control" <<EOF
Package: $PKG
Version: $VER
Section: utils
Priority: optional
Architecture: $DEBARCH
Installed-Size: $INSTALLED_SIZE
Maintainer: bo yang <yangbo_889@163.com>
Homepage: https://www.freedomsalmon.com
Depends: $DEPS
Description: Modern SSH/SFTP terminal
 OceanTerm is a modern cross-platform terminal with GPU-accelerated
 rendering, tabs and split panes, local and remote SSH sessions, and
 built-in SFTP file transfer.
EOF
    dpkg-deb --root-owner-group --build "$ST" "${OUTBASE}.deb"
}

build_rpm() {
    local TOP="$ROOT/.rpmbuild"
    rm -rf "$TOP"
    mkdir -p "$TOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}

    cat > "$TOP/SPECS/$PKG.spec" <<EOF
Name:           $PKG
Version:        $VER
Release:        1%{?dist}
Summary:        Modern SSH/SFTP terminal
License:        Proprietary
URL:            https://www.freedomsalmon.com

%description
OceanTerm is a modern cross-platform terminal with GPU-accelerated
rendering, tabs and split panes, local and remote SSH sessions, and
built-in SFTP file transfer.

%install
mkdir -p %{buildroot}
cp -a %{getenv:OTERM_PAYLOAD}/. %{buildroot}/

%files
%defattr(-,root,root,-)
/opt/$PKG
/usr/bin/$PKG
/usr/share/applications/$PKG.desktop
/usr/share/icons/hicolor/scalable/apps/$PKG.svg
EOF
    OTERM_PAYLOAD="$PAYLOAD" rpmbuild -bb --define "_topdir $TOP" "$TOP/SPECS/$PKG.spec"
    cp "$TOP/RPMS/$RPMARCH/$PKG-$VER-1"*.rpm "${OUTBASE}.rpm"
}

case "$FMT" in
    deb)  build_deb ;;
    rpm)  build_rpm ;;
    both) build_deb; build_rpm ;;
    *)    echo "unknown format: $FMT" >&2; exit 1 ;;
esac

rm -rf "$PAYLOAD"
ls -la "${OUTBASE}".*
