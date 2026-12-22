#!/bin/zsh
# Local sandbox validation by default. "store" builds a signed submission PKG;
# neither mode uploads to App Store Connect.
set -euo pipefail
cd "${0:A:h}"

MODE="${1:-sandbox}"
case "$MODE" in
    sandbox)
        OUTPUT="build_sandbox"
        # Use the real bundle ID when sandbox-testing IAP: StoreKit only
        # returns products attached to the com.oceanterm.app record.
        BUNDLE_ID="${OTERM_SANDBOX_BUNDLE_ID:-com.oceanterm.app.sandbox-test}"
        SIGN_ID="${OTERM_SANDBOX_SIGN_IDENTITY:-Developer ID Application: bo yang (327627V6NR)}"
        ;;
    store)
        OUTPUT="build_appstore"
        BUNDLE_ID="com.oceanterm.app"
        : "${OTERM_STORE_SIGN_IDENTITY:?Set the App Store application signing identity}"
        : "${OTERM_STORE_INSTALLER_IDENTITY:?Set the Mac Installer Distribution identity}"
        : "${OTERM_STORE_PROFILE:?Set the path to the Mac App Store provisioning profile}"
        : "${OTERM_STORE_BUILD_NUMBER:?Set a new CFBundleVersion for this upload}"
        SIGN_ID="$OTERM_STORE_SIGN_IDENTITY"
        ;;
    *)
        echo "Usage: $0 [sandbox|store]" >&2
        exit 1
        ;;
esac

mkdir -p "$OUTPUT"
ENTITLEMENTS="$OUTPUT/OceanTerm.entitlements"
if [ "$MODE" = store ]; then
    python3 cmake/PrepareAppStoreProfile.py "$OTERM_STORE_PROFILE" "$SIGN_ID" \
        "$BUNDLE_ID" cmake/OceanTerm.entitlements "$ENTITLEMENTS"
else
    cp cmake/OceanTerm.entitlements "$ENTITLEMENTS"
fi

# The same sources and architecture-specific dependencies are used in both
# channels; sandbox enforcement comes from the final code signature.
# Skip the build when the caller supplies prebuilt binaries (e.g. the Ninja
# dirs, which compile the StoreKit IAP code the Makefile builds omit).
if [ -n "${OTERM_BIN_ARM64:-}" ] && [ -n "${OTERM_BIN_X86:-}" ]; then
    for f in "$OTERM_BIN_ARM64" "$OTERM_BIN_X86"; do
        [ -f "$f" ] || { echo "ERROR: binary not found: $f" >&2; exit 1; }
    done
elif [ "$MODE" = store ]; then
    # App Store submissions must carry StoreKit IAP: in-app purchases for
    # digital content are mandatory under guideline 3.1.1. Only Ninja/Xcode
    # generators compile src/StoreKitIAP.swift, so store mode always builds
    # dedicated Ninja dirs instead of the Makefile ones.
    cmake -S . -B build_store_arm64 -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
    cmake -S . -B build_store_x86 -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES=x86_64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
    cmake --build build_store_arm64 -j4
    cmake --build build_store_x86 -j4
    OTERM_BIN_ARM64="build_store_arm64/bin/OceanTerm"
    OTERM_BIN_X86="build_store_x86/bin/OceanTerm"
else
    # Sandbox builds exercise the same StoreKit path as the store build,
    # so they need the Ninja/Xcode generator for src/StoreKitIAP.swift
    # too. build_mac/build_x86 stay Makefile dirs for the no-IAP DMG.
    cmake -S . -B build_sandbox_arm64 -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
    cmake -S . -B build_sandbox_x86 -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES=x86_64 -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0
    cmake --build build_sandbox_arm64 -j4
    cmake --build build_sandbox_x86 -j4
    OTERM_BIN_ARM64="build_sandbox_arm64/bin/OceanTerm"
    OTERM_BIN_X86="build_sandbox_x86/bin/OceanTerm"
fi
# Export so universal.sh sees the override; empty falls back to its defaults.
export OTERM_BIN_ARM64 OTERM_BIN_X86
OTERM_BUNDLE_ONLY=1 OTERM_BUNDLE_DIR="$OUTPUT" ./package_macos_universal.sh

APP="$OUTPUT/OceanTerm.app"
PLIST="$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier $BUNDLE_ID" "$PLIST"
/usr/libexec/PlistBuddy -c "Add :CFBundleSupportedPlatforms array" "$PLIST"
/usr/libexec/PlistBuddy -c "Add :CFBundleSupportedPlatforms:0 string MacOSX" "$PLIST"
if [ "$MODE" = sandbox ]; then
    /usr/libexec/PlistBuddy -c "Set :CFBundleName OceanTerm" "$PLIST"
    /usr/libexec/PlistBuddy -c "Add :CFBundleDisplayName string OceanTerm" "$PLIST"
    # Managed entitlements (e.g. applesignin) need a profile even for
    # Developer-ID-signed local builds: pass a Developer ID profile for
    # the same App ID via OTERM_SANDBOX_PROFILE. Without one, AMFI kills
    # the app at launch — so strip the entitlement and let it run with
    # IAP + web sign-in only.
    if [ -n "${OTERM_SANDBOX_PROFILE:-}" ]; then
        cp -X "$OTERM_SANDBOX_PROFILE" "$APP/Contents/embedded.provisionprofile"
    else
        /usr/libexec/PlistBuddy -c \
            "Delete :com.apple.developer.applesignin" "$ENTITLEMENTS" 2>/dev/null || true
    fi
else
    /usr/libexec/PlistBuddy -c "Set :CFBundleVersion $OTERM_STORE_BUILD_NUMBER" "$PLIST"
    cp -X "$OTERM_STORE_PROFILE" "$APP/Contents/embedded.provisionprofile"
fi

# App Store bundles keep executable dependencies in the standard code directory.
mkdir -p "$APP/Contents/Frameworks"
mv "$APP"/Contents/Resources/*.dylib "$APP/Contents/Frameworks/"
install_name_tool -rpath "@executable_path/../Resources" \
    "@executable_path/../Frameworks" "$APP/Contents/MacOS/OceanTerm"

# Downloaded files (e.g. the provisioning profile) carry com.apple.quarantine,
# which App Store validation rejects. Strip xattrs from everything in the bundle.
xattr -rc "$APP"

# Sign nested code first. Dylibs have no independent sandbox entitlements.
# Sandbox test apps are local-only, so Apple's timestamp server is optional
# there; store submissions keep it (required for notarization review).
TS=(--timestamp)
[ "$MODE" = sandbox ] && TS=(--timestamp=none)
for library in "$APP"/Contents/Frameworks/*.dylib; do
    codesign --force --sign "$SIGN_ID" --options runtime "${TS[@]}" "$library"
done
codesign --force --sign "$SIGN_ID" --identifier "$BUNDLE_ID" --options runtime \
    "${TS[@]}" --entitlements "$ENTITLEMENTS" "$APP"
codesign --verify --deep --strict --verbose=2 "$APP"
python3 cmake/CheckAppStoreQuarantine.py "$APP"
codesign --display --entitlements - "$APP"

if [ "$MODE" = store ]; then
    VERSION=$(/usr/libexec/PlistBuddy -c "Print :CFBundleShortVersionString" "$PLIST")
    PKG="$OUTPUT/OceanTerm-${VERSION}-${OTERM_STORE_BUILD_NUMBER}.pkg"
    productbuild --component "$APP" /Applications \
        --sign "$OTERM_STORE_INSTALLER_IDENTITY" "$PKG"
    pkgutil --check-signature "$PKG"
    python3 cmake/CheckAppStoreQuarantine.py "$PKG"
    echo "Submission candidate: $PKG (not uploaded; see APP_STORE.md for remaining validation)"
else
    echo "Local sandbox test app: $APP"
    echo "This is not an App Store distribution build."
fi
