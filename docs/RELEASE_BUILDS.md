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
| `OceanTerm-linux-opensuse-x86_64-<ver>.tar.gz` | `opensuse/leap:16.0` container on `ubuntu-latest` | zypper deps + CMake/Ninja | active |
| `OceanTerm-linux-opensuse-arm64-<ver>.tar.gz` | `opensuse/leap:16.0` container on `ubuntu-24.04-arm` | same | active |
| `OceanTerm-win-x64-v<ver>-setup.exe` | `windows-2022` + vcpkg `x64-windows` | `build_installer.ps1` + `package_windows.nsi` (NSIS) | active |
| `OceanTerm-win-arm64-v<ver>-setup.exe` | `windows-2022` cross-compile + vcpkg `arm64-windows` | same | active |
| `OceanTerm-win-x86-v<ver>-setup.exe` | `windows-2022` + vcpkg `x86-windows` | same | active |

## Signing

The DMG is **Developer ID signed + notarized automatically when the repo
secrets are present**; without them it falls back to ad-hoc signing +
`OTERM_NOTARIZE=0` (Gatekeeper warns on first open; users right-click → Open
or `xattr -rc`).

Required secrets (Settings → Secrets and variables → Actions):

| Secret | Content |
|---|---|
| `MACOS_CERTIFICATE_P12` | `base64` of the exported **Developer ID Application** `.p12` |
| `MACOS_CERTIFICATE_P12_PASSWORD` | the `.p12` export password |
| `MACOS_SIGN_IDENTITY` | optional; defaults to `Developer ID Application: bo yang (327627V6NR)` |
| `NOTARY_KEY_P8` | App Store Connect API key contents (the `.p8` file) |
| `NOTARY_KEY_ID` | the API key's Key ID |
| `NOTARY_ISSUER_ID` | the ASC issuer ID |

Windows exe: SmartScreen warning until a code-signing cert is added.
Linux tarballs: no signing needed.

## macOS pipeline notes

- Both slices build on `macos-15` (Apple Silicon). The `x86_64` slice is a
  **cross-build**: clang produces x86_64 objects with `-arch x86_64`, and the
  `x64-osx` overlay triplet sets `VCPKG_OSX_ARCHITECTURES=x86_64` so vcpkg
  ports cross-compile the same way. If a vcpkg port ever refuses to cross,
  the alternative is an Intel runner — `macos-13` is retired, so that means a
  paid `macos-*-intel` larger runner or a self-hosted Intel Mac.
- `libvterm` is **not a vcpkg port** (and Homebrew bottles require macOS 26,
  breaking the macOS 11 floor), so CI clones `neovim/libvterm` at a pinned
  commit and runs `tools/build_libvterm_macos.sh`, which installs
  headers + `libvterm.dylib` + `vterm.pc` into `vcpkg_installed/<triplet>`.
- `build_libvterm_macos.sh` builds **both** arches every run, so the DMG merge job can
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

## Windows pipeline

The `windows-build` matrix job in `.github/workflows/release.yml` builds installers
for `x86`, `x64`, and `arm64`:

1. `build_installer.ps1` builds `libvterm/build-<arch>/Release/vterm.lib` (auto-cloning
   and patching `libvterm` if missing), installs vcpkg dependencies, configures and
   builds OceanTerm Release.
2. Stages `package_staging_<arch>/` (exe + app-local DLLs + locales + icon).
3. Invokes NSIS `makensis /DAPP_ARCH=... /DAPP_VERSION=... /DSTAGING_DIR=... package_windows.nsi`
   and produces `OceanTerm-win-<arch>-v<ver>-setup.exe`.
   - **Installer i18n**: `package_windows.nsi` 内置全套 9 种语言支持（English, SimpChinese, TradChinese, German, French, Italian, Japanese, Russian, Finnish），组件名、桌面快捷方式及卸载项均实现完整国际化。

## Local equivalents

```bash
# macOS universal DMG (this machine)
tools/build_libvterm_macos.sh
cmake -B build_x86 -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=x86_64 && cmake --build build_x86
cmake -B build_mac -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64  && cmake --build build_mac
./package_macos_universal.sh        # signed+notarized; OTERM_SIGN_IDENTITY=- OTERM_NOTARIZE=0 for unsigned

# Linux (any distro — install the deps listed in the workflow job first)
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build
```
