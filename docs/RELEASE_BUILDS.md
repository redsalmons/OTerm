# Release Builds

Cross-platform release artifacts are built by `.github/workflows/release.yml`
on GitHub Actions. Trigger manually via **Actions → Release Builds → Run
workflow**, or push a `v*` tag to also create a GitHub Release with all
artifacts attached.

The version string comes from `VERSION` in the repo root — bump it there, the
packages and the App Store build all follow.

## Artifact matrix

| Artifact | Runner / environment | Toolchain | Status |
|---|---|---|---|
| `OceanTerm-macos-universal-<ver>.dmg` | `macos-15` × 2 jobs (arm64 + x86_64 slices) → merge job | vcpkg (overlay triplets, minos 11.0) + `package_macos_universal.sh` | active |
| `OceanTerm-linux-ubuntu-x86_64-<ver>.tar.gz` | `ubuntu-latest` | apt deps + CMake/Ninja | active |
| `OceanTerm-linux-ubuntu-arm64-<ver>.tar.gz` | `ubuntu-24.04-arm` | same | active |
| `OceanTerm-linux-fedora-x86_64-<ver>.tar.gz` | `fedora:latest` container on `ubuntu-latest` | dnf deps + CMake/Ninja | active |
| `OceanTerm-linux-fedora-arm64-<ver>.tar.gz` | `fedora:latest` container on `ubuntu-24.04-arm` | same | active |
| `OceanTerm-linux-opensuse-x86_64-<ver>.tar.gz` | `opensuse/leap:15.6` container on `ubuntu-latest` | zypper deps + CMake/Ninja | active |
| `OceanTerm-linux-opensuse-arm64-<ver>.tar.gz` | `opensuse/leap:15.6` container on `ubuntu-24.04-arm` | same | active |
| `OceanTerm-win-x64-v<ver>-setup.exe` | `windows-latest` + vcpkg `x64-windows` | `build_installer.ps1` + `package_windows.nsi` (NSIS) | **pending** |
| `OceanTerm-win-arm64-v<ver>-setup.exe` | `windows-latest` cross-compile + vcpkg `arm64-windows` | same | **pending** |

## Signing

All CI artifacts are currently **unsigned/ad-hoc** (`OTERM_SIGN_IDENTITY=-`,
`OTERM_NOTARIZE=0`). Consequences:

- macOS DMG: Gatekeeper quarantine warning on first open; users must
  right-click → Open or `xattr -rc`. To ship signed+notarized DMGs, import the
  Developer ID cert as a base64 `.p12` secret and a notarytool credential into
  repo secrets, then wire them into the `macos-dmg` job.
- Windows exe: SmartScreen warning until a code-signing cert is added.
- Linux tarballs: no signing needed.

## macOS pipeline notes

- Both slices build on `macos-15` (Apple Silicon). The `x86_64` slice is a
  **cross-build**: clang produces x86_64 objects with `-arch x86_64`, and the
  `x64-osx` overlay triplet sets `VCPKG_OSX_ARCHITECTURES=x86_64` so vcpkg
  ports cross-compile the same way. If a vcpkg port ever refuses to cross,
  the alternative is an Intel runner — `macos-13` is retired, so that means a
  paid `macos-*-intel` larger runner or a self-hosted Intel Mac.
- `libvterm` is **not a vcpkg port** (and Homebrew bottles require macOS 26,
  breaking the macOS 11 floor), so CI clones `neovim/libvterm` at a pinned
  commit and runs `third_party/libvterm/build_vterm.sh`, which installs
  headers + `libvterm.dylib` + `vterm.pc` into `vcpkg_installed/<triplet>`.
- `build_vterm.sh` builds **both** arches every run, so the DMG merge job can
  regenerate the libvterm dylibs itself instead of restoring a multi-hundred-MB
  vcpkg cache — the binary's only dynamic dependency is
  `@rpath/libvterm.dylib` (everything else is static per the overlay triplets).
- The merge job runs `package_macos_universal.sh` with
  `OTERM_SIGN_IDENTITY=- OTERM_NOTARIZE=0` and expects the two binaries at
  `build_mac/bin/OceanTerm` + `build_x86/bin/OceanTerm` (the script's
  defaults), which is exactly where the download-artifact steps place them.

## Linux pipeline notes

- CMake takes the `else()` (non-Apple/Win32) branch of `CMakeLists.txt`:
  `pkg-config` for vterm/libuv/libssh2/gtk+-3.0/curl, `wx-config` for
  wxWidgets (core,base,gl,net,adv,html), plus Freetype + Fontconfig +
  OpenSSL + OpenGL.
- Fedora/openSUSE name their wx launcher `wx-config-3.2` / `wx-config-3_2`;
  the workflow symlinks whichever variant exists to `wx-config` before
  configuring.
- The tarball ships `OceanTerm` + `locales/` + `manual/` (when present).
  `.deb`/`.rpm` packaging is a possible follow-up; the openSUSE and Fedora
  jobs could share one spec file.

## Windows pipeline (pending)

Blocked on two inputs that exist only on the Windows build machine:

1. `build_installer.ps1` — builds `libvterm/build-<arch>/Release/vterm.lib`,
   configures+builds, stages `package_staging_<arch>/` (exe + vcpkg DLLs +
   locales + ico), runs `makensis /DAPP_ARCH=... /DAPP_VERSION=...
   /DSTAGING_DIR=... package_windows.nsi`.
2. `libvterm/` source provenance — the Windows CMake branch needs a prebuilt
   `vterm.lib` per arch. Options once we have the script: replicate its
   steps in CI, or vendor `third_party/libvterm` and add a small MSVC build
   step (it is plain C99, ~10 files).

`package_windows.nsi` (repo root, untracked) already supports
`/DAPP_ARCH=x64|arm64` and emits `OceanTerm-win-<arch>-v<ver>-setup.exe`.

## Local equivalents

```bash
# macOS universal DMG (this machine)
third_party/libvterm/build_vterm.sh
cmake -B build_x86 -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=x86_64 && cmake --build build_x86
cmake -B build_mac -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64  && cmake --build build_mac
./package_macos_universal.sh        # signed+notarized; OTERM_SIGN_IDENTITY=- OTERM_NOTARIZE=0 for unsigned

# Linux (any distro — install the deps listed in the workflow job first)
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
```
