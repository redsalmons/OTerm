# Release Builds

Cross-platform release artifacts are built by `.github/workflows/release.yml`
on GitHub Actions — **except the macOS DMG, which is built locally** (the
signing certificate and notarytool credentials live in the local keychain,
not in CI secrets). Trigger CI manually via **Actions → Release Builds → Run
workflow**, or push a `v*` tag to also create a GitHub Release with all CI
artifacts attached; upload the DMG to that release after building it locally.

The version string comes from `VERSION` in the repo root — bump it there, the
packages and the App Store build all follow.

## Artifact matrix

| Artifact | Runner / environment | Toolchain | Status |
|---|---|---|---|
| `OceanTerm-macos-universal-<ver>.dmg` | **local Mac** | vcpkg (overlay triplets, minos 11.0 deps / 12.0 app) + `package_macos_universal.sh` | local |
| `OceanTerm-linux-universal-x86_64-<ver>.deb` | `ubuntu-22.04` | vcpkg-static wx/uv/ssh2/vterm/curl/ssl + dynamic GTK stack | active |
| `OceanTerm-linux-universal-x86_64-<ver>.rpm` | same | same binary, soname Requires — Fedora + openSUSE | active |
| `OceanTerm-linux-universal-arm64-<ver>.deb` | `ubuntu-22.04-arm` | same | active |
| `OceanTerm-linux-universal-arm64-<ver>.rpm` | same | same | active |
| `OceanTerm-win-x64-v<ver>-setup.exe` | `windows-2022` + vcpkg `x64-windows` | `build_installer.ps1` + `package_windows.nsi` (NSIS) | active |
| `OceanTerm-win-arm64-v<ver>-setup.exe` | `windows-2022` cross-compile + vcpkg `arm64-windows` | same | active |
| `OceanTerm-win-x86-v<ver>-setup.exe` | `windows-2022` + vcpkg `x86-windows` | same | active |

## Signing

- **macOS DMG: signed + notarized locally.** The default run of
  `package_macos_universal.sh` signs with `Developer ID Application` and
  notarizes via the `oceanterm` notarytool keychain profile — both already
  exist on the build Mac, no secrets to upload anywhere. For an unsigned
  build pass `OTERM_SIGN_IDENTITY=- OTERM_NOTARIZE=0`. Notarization can also
  use env credentials instead of the keychain profile:
  `OTERM_NOTARY_KEY_PATH` + `OTERM_NOTARY_KEY_ID` + `OTERM_NOTARY_ISSUER_ID`
  (ASC API key) or `OTERM_NOTARY_APPLE_ID` + `OTERM_NOTARY_PASSWORD` +
  `OTERM_NOTARY_TEAM_ID`.
- Windows exe: SmartScreen warning until a code-signing cert is added.
- Linux tarballs: no signing needed.

## macOS pipeline notes (local build)

- Build each slice with the matching overlay triplet — on Apple Silicon the
  `x86_64` slice **cross-compiles**: clang produces x86_64 objects with
  `-arch x86_64`, and the `x64-osx` overlay triplet sets
  `VCPKG_OSX_ARCHITECTURES=x86_64` so vcpkg ports follow. The app's own
  deployment target is **12.0** (StoreKit 2); only the dependency floor is
  11.0.
- `libvterm` is **not a vcpkg port** (and Homebrew bottles require macOS 26,
  breaking the macOS 11 floor), so `tools/build_libvterm_macos.sh` builds it
  from a `neovim/libvterm` clone (pinned commit
  `934bc2fbf21800ac3458a499df8820ca5fb45fd3`) and installs headers +
  `libvterm.dylib` + `vterm.pc` into `vcpkg_installed/<triplet>`.
- `build_libvterm_macos.sh` builds **both** arches every run — the binary's
  only dynamic dependency is `@rpath/libvterm.dylib` (everything else is
  static per the overlay triplets), so `package_macos_universal.sh` can
  collect deps with just the vcpkg_installed trees present.

## Linux pipeline notes

- CMake takes the `else()` (non-Apple/Win32) branch of `CMakeLists.txt`:
  `pkg-config` for vterm/libuv/libssh2/gtk+-3.0/curl, `wx-config` for
  wxWidgets (core,base,gl,net,adv,html), plus Freetype + Fontconfig +
  OpenSSL + OpenGL.
- Fedora/openSUSE name their wx launcher `wx-config-3.2` / `wx-config-3_2`;
  the workflow symlinks whichever variant exists to `wx-config` before
  configuring.
- **Universal packaging** (`tools/package_linux.sh`, `OTERM_STATIC_LINUX=ON`):
  wx/libuv/libssh2/libvterm/curl/openssl link statically via vcpkg, so the
  binary only NEEDs the desktop stack (GTK3/glib/freetype/fontconfig/GL).
  Built on the oldest supported LTS, the `.deb` Depends carry
  `name | nameT64` alternatives so one package installs on Ubuntu 22.04 and
  24.04+; the `.rpm` keeps rpmbuild's soname-level `Requires:` which Fedora
  and openSUSE resolve identically. CI verifies by actually installing each
  package inside ubuntu:24.04 / fedora / opensuse containers.
  Payload lands in `/opt/oceanterm/` — the app resolves `locales/` and
  `manual/` relative to the executable — with an `/usr/bin/oceanterm`
  symlink, a `.desktop` entry and the `OceanTerm.svg` icon.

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
