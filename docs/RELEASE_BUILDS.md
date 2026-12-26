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

### Windows follow-ups / TODOs

- **Installer i18n (安装包国际化)**: `package_windows.nsi` 目前仅配置了英语 (English) 与简体中文 (SimpChinese)。后续需扩展支持应用现有的完整语言列表 (`de`, `fr`, `it`, `ja`, `ru`, `zh_TW`, `fi`)，补全 NSIS `MUI_LANGUAGE` 与组件描述文本 (`LangString`)。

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
