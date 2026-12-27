<div align="center">

<table>
<tr>
<td><img src="OTerm-GitHub.png" alt="OceanTerm" width="96"></td>
<td>
<h1>OceanTerm</h1>
<strong>Simplicity is a way of life</strong><br>
<em>Small, fast software for people who live in the terminal.</em>
</td>
</tr>
</table>

[![Release](https://img.shields.io/github/v/release/redsalmons/OTerm)](https://github.com/redsalmons/OTerm/releases)
[![Platform](https://img.shields.io/badge/platform-macOS%20%7C%20Windows%20%7C%20Linux-blue)](https://github.com/redsalmons/OTerm/releases)
[![License](https://img.shields.io/badge/license-Proprietary-lightgrey)](LICENSE)

</div>

A modern terminal emulator built with wxWidgets and libvterm — efficient SSH connections, SFTP file transfer, and end-to-end encrypted multi-device sync.

## Screenshots

<div align="center">
<table>
<tr>
<td><img src="store-assets/01-ssh-split-2880x1800.png" alt="OceanTerm main window" width="440"></td>
<td><img src="store-assets/02-upgrade-pro.png" alt="Upgrade to Pro" width="440"></td>
</tr>
</table>
</div>

## Features

- **Multi-session terminals** — tabbed SSH connections with per-session scrollback files, selectable colour themes, and CJK-capable monospace fonts
- **SFTP file transfer** — built-in transfers with drag-and-drop
- **Device management** — saved connection profiles with search and filter, master-password protected credentials
- **Accounts & Pro** — sign in with Apple / Google / GitHub / Microsoft; licenses are Ed25519-signed and bound to your account
- **E2E encrypted sync** (Pro) — zero-knowledge sync of hosts and settings across devices; new devices must be approved by a trusted member; automatic 10-minute sync plus manual Sync Now
- **System proxy aware** — account and sync traffic honours OS-configured proxies with bounded timeouts
- **Native feel** — custom title bar, system appearance (dark/light) on all platforms, bilingual UI (English / 中文)
- **Built-in user manual** — under the Help menu

## Downloads

| Platform | Package | Notes |
|---|---|---|
| **macOS** (universal) | `OceanTerm-macos-universal-1.1.0.dmg` | Apple Silicon + Intel, signed & notarized, requires macOS 12+ |
| **Windows x86 / x64 / arm64** | `OceanTerm-win-*-v1.1.0-setup.exe` | NSIS installer, 9-language UI, MSVC CRT bundled |
| **Linux x86_64 / arm64** | `OceanTerm-linux-universal-*-1.1.0.deb` `.rpm` | One universal package per arch — Ubuntu 22.04/24.04, Fedora, openSUSE verified |

Get them all from [**Releases**](https://github.com/redsalmons/OTerm/releases).

## Usage

1. Launch OceanTerm
2. Set your master password on first launch (encrypts stored credentials)
3. Click **+** to add an SSH connection (host, port, user, auth)
4. Connect — the drawer menu (hamburger) holds settings and overflow tabs
5. Sign in (optional) to activate Pro and enable multi-device sync

## Building from source

Requirements: CMake 3.10+, a C++17 compiler, wxWidgets 3.2+, libvterm, libcurl — or let [vcpkg](https://vcpkg.io) provide them.

```bash
mkdir build && cd build
cmake .. -DCMAKE_TOOLCHAIN_FILE=[vcpkg-root]/scripts/buildsystems/vcpkg.cmake
cmake --build . --config Release
```

Platform details: `CMakeLists.txt` (macOS/Linux), `CMakeLists.windows.txt` + `build_installer.ps1` (Windows), `package_macos_universal.sh` (signed/notarized DMG), `package_linux.sh` (deb/rpm). See [docs/RELEASE_BUILDS.md](docs/RELEASE_BUILDS.md).

## Links

- Website: [freedomsalmon.com](https://oterm-home.freedomsalmon.com)
- Sync server (Cloudflare Worker): [`cfserver/`](cfserver/)
- Design docs: [`docs/`](docs/)
