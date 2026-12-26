#!/bin/zsh
# App Store submission build. Usage: ./package_macos_store.sh <build-number>
# Build number must be a fresh CFBundleVersion for every App Store Connect upload.
set -euo pipefail
cd "${0:A:h}"

if [ $# -ne 1 ] || ! [[ "$1" =~ ^[0-9]+$ ]]; then
    echo "Usage: $0 <build-number>" >&2
    exit 1
fi

OTERM_STORE_SIGN_IDENTITY="Apple Distribution: bo yang (327627V6NR)" \
OTERM_STORE_INSTALLER_IDENTITY="3rd Party Mac Developer Installer: bo yang (327627V6NR)" \
OTERM_STORE_PROFILE="$PWD/cmake/OceanTerm_Mac_App_Store.provisionprofile" \
OTERM_STORE_BUILD_NUMBER="$1" \
./package_macos_appstore.sh store
