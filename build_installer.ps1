# Build OceanTerm installers for Windows (ARM64 / x64 / x86)
#
# Usage:
#   .\build_installer.ps1                      # build arm64 + x64 installers
#   .\build_installer.ps1 -Arch x64            # only x64
#   .\build_installer.ps1 -Arch arm64,x64,x86  # all three
#   .\build_installer.ps1 -SkipBuild           # only re-run makensis from existing staging dirs
#
# Requirements: VS 2022 (with C++ tools for target archs), CMake, NSIS, vcpkg.

[CmdletBinding()]
param(
    [string[]]$Arch = @('arm64', 'x64'),
    [string]$Version = $(if (Test-Path "$PSScriptRoot\VERSION") { (Get-Content "$PSScriptRoot\VERSION" -Raw).Trim() } else { '1.1.0' }),
    [string]$Configuration = 'Release',
    [string]$VcpkgRoot = $(if ($env:VCPKG_INSTALLATION_ROOT) { $env:VCPKG_INSTALLATION_ROOT } elseif ($env:VCPKG_ROOT -and (Test-Path $env:VCPKG_ROOT)) { $env:VCPKG_ROOT } else { 'K:\vcpkg' }),
    [string]$Generator = 'Visual Studio 17 2022',
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
$RepoRoot = $PSScriptRoot
Set-Location $RepoRoot

# Architecture mapping: name -> VS platform / vcpkg triplet
$ArchMap = @{
    'arm64' = @{ Platform = 'ARM64'; Triplet = 'arm64-windows' }
    'x64'   = @{ Platform = 'x64';   Triplet = 'x64-windows'   }
    'x86'   = @{ Platform = 'Win32'; Triplet = 'x86-windows'   }
}

# Dependencies (mirrors vcpkg.json). Installed in classic mode to avoid the
# git-registry baseline fetch, which fails through this machine's proxy.
$VcpkgExe = Join-Path $VcpkgRoot 'vcpkg.exe'
$VcpkgDeps = @('nlohmann-json', 'libuv', 'libssh2', 'openssl', 'curl[ssl]', 'wxwidgets')

# Locate makensis
$Makensis = "${env:ProgramFiles(x86)}\NSIS\makensis.exe"
if (-not (Test-Path $Makensis)) { $Makensis = "$env:ProgramFiles\NSIS\makensis.exe" }
if (-not (Test-Path $Makensis)) { throw "makensis.exe not found. Install NSIS first." }

$Toolchain = Join-Path $VcpkgRoot 'scripts\buildsystems\vcpkg.cmake'
if (-not (Test-Path $Toolchain)) { throw "vcpkg toolchain not found at $Toolchain. Set -VcpkgRoot." }

if (-not $env:CI) {
    # vcpkg caches default to %LOCALAPPDATA% (C:). Redirect them to the repo drive:
    # C: is out of disk space on this machine, which makes registry fetch fail with
    # "No space left on device" and manifests report every port as "does not exist".
    $VcpkgCache = Join-Path $RepoRoot '.vcpkg-cache'
    New-Item -ItemType Directory -Path "$VcpkgCache\registries", "$VcpkgCache\downloads", "$VcpkgCache\archives", "$VcpkgCache\temp" -Force | Out-Null
    if (-not $env:X_VCPKG_REGISTRIES_CACHE) { $env:X_VCPKG_REGISTRIES_CACHE = "$VcpkgCache\registries" }
    if (-not $env:VCPKG_DOWNLOADS)          { $env:VCPKG_DOWNLOADS = "$VcpkgCache\downloads" }
    if (-not $env:VCPKG_DEFAULT_BINARY_CACHE) { $env:VCPKG_DEFAULT_BINARY_CACHE = "$VcpkgCache\archives" }

    # C: is full; MSVC/Ninja write temp files to %TEMP% which would fail builds.
    $env:TMP = "$VcpkgCache\temp"; $env:TEMP = "$VcpkgCache\temp"

    # vcpkg's own tool downloads (cmake, ninja) stall through this machine's proxy.
    # Use system tools instead; vcpkg's previously downloaded toolset (7zip, ninja)
    # is exposed on PATH so 'system' resolution finds them.
    $env:VCPKG_FORCE_SYSTEM_BINARIES = '1'
    Get-ChildItem "$VcpkgRoot\downloads\tools", "K:\DevinData\vcpkg-cache\downloads\tools" -Directory -ErrorAction SilentlyContinue |
        ForEach-Object { $env:PATH = "$($_.FullName);$env:PATH" }
    if (-not (Get-Command 7z, 7za -ErrorAction SilentlyContinue)) {
        try {
            $found7z = (& $VcpkgExe fetch 7zip 2>$null) | Select-Object -Last 1
            if ($found7z -and (Test-Path $found7z)) {
                $env:PATH = "$(Split-Path $found7z -Parent);$env:PATH"
            }
        } catch {}
    }
}

# Proxy: vcpkg/curl need the http:// scheme prefix or SSL fails (curl 35).
# Detect the Windows IE proxy when *_PROXY env vars are unset.
if (-not $env:HTTP_PROXY -or -not $env:HTTPS_PROXY) {
    $ie = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Internet Settings' -ErrorAction SilentlyContinue
    if ($ie.ProxyEnable -eq 1 -and $ie.ProxyServer) {
        $proxy = $ie.ProxyServer
        if ($proxy -notmatch '=' ) { $proxy = "http=$proxy;https=$proxy" }  # single server for all protocols
        $env:HTTP_PROXY  = "http://$(($proxy -split ';' | Where-Object { $_ -like 'http=*' } | Select-Object -First 1) -replace 'http=','')"
        $env:HTTPS_PROXY = "http://$(($proxy -split ';' | Where-Object { $_ -like 'https=*' } | Select-Object -First 1) -replace 'https=','')"
        Write-Host "Proxy: $env:HTTPS_PROXY" -ForegroundColor Cyan
    }
}
if ($env:HTTPS_PROXY) {
    if ($env:HTTPS_PROXY -notmatch '^https?://') { $env:HTTPS_PROXY = "http://$($env:HTTPS_PROXY)" }
} else {
    Remove-Item Env:\HTTPS_PROXY -ErrorAction SilentlyContinue
}
if ($env:HTTP_PROXY) {
    if ($env:HTTP_PROXY -notmatch '^https?://') { $env:HTTP_PROXY = "http://$($env:HTTP_PROXY)" }
} else {
    Remove-Item Env:\HTTP_PROXY -ErrorAction SilentlyContinue
}

# Locate the VS instance. This machine's VS is a copied install at a nonstandard path,
# which CMake cannot auto-detect; pass -DCMAKE_GENERATOR_INSTANCE explicitly.
$VsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$VsInstance = $null
$VsVersion = $null
if (Test-Path $VsWhere) {
    $VsInstance = (& $VsWhere -latest -version "[17.0,18.0)" -property installationPath) | Select-Object -First 1
    $VsVersion  = (& $VsWhere -latest -version "[17.0,18.0)" -property installationVersion) | Select-Object -First 1
    if (-not $VsInstance) {
        $VsInstance = (& $VsWhere -latest -property installationPath) | Select-Object -First 1
        $VsVersion  = (& $VsWhere -latest -property installationVersion) | Select-Object -First 1
    }
}
$InstanceArg = @()
if (-not $env:CI -and $VsInstance) {
    $instance = $VsInstance -replace '\\', '/'
    # CMake 4.x requires 'version=' for instances not registered with the VS Installer
    if ($VsVersion) { $instance = "$instance,version=$VsVersion" }
    Write-Host "VS instance: $instance" -ForegroundColor Cyan
    $InstanceArg = @("-DCMAKE_GENERATOR_INSTANCE=$instance")
}

# Swap in the Windows CMakeLists for the duration of the build.
# The tracked CMakeLists.txt targets macOS/Linux; CMakeLists.windows.txt is the Windows variant.
$CmakeLists = Join-Path $RepoRoot 'CMakeLists.txt'
$CmakeListsBak = Join-Path $RepoRoot 'CMakeLists.txt.oterm-bak'
$swapped = $false

try {
    Copy-Item $CmakeLists $CmakeListsBak -Force
    Copy-Item (Join-Path $RepoRoot 'CMakeLists.windows.txt') $CmakeLists -Force
    $swapped = $true

    foreach ($a in $Arch) {
        if (-not $ArchMap.ContainsKey($a)) { throw "Unknown arch '$a'. Valid: $($ArchMap.Keys -join ', ')" }
        $platform = $ArchMap[$a].Platform
        $triplet  = $ArchMap[$a].Triplet
        $libvtermDir = "libvterm\build-$($platform.ToLower())"
        $buildDir = "build-$a"
        $stagingDir = "package_staging_$a"

        Write-Host ""
        Write-Host "================ $a ($platform / $triplet) ================" -ForegroundColor Cyan

        if (-not $SkipBuild) {
            # 1) libvterm (static lib, built per-arch)
            Write-Host "--- libvterm ($platform) ---" -ForegroundColor Yellow
            if (-not (Test-Path "libvterm\src\vterm.c")) {
                Write-Host "Cloning neovim/libvterm..." -ForegroundColor Yellow
                git clone https://github.com/neovim/libvterm libvterm
                $vtermRef = if ($env:LIBVTERM_REF) { $env:LIBVTERM_REF } else { '934bc2fbf21800ac3458a499df8820ca5fb45fd3' }
                git -C libvterm checkout "$vtermRef"
                if (Test-Path "$RepoRoot\cmake\libvterm-windows.patch") {
                    git -C libvterm apply "$RepoRoot\cmake\libvterm-windows.patch"
                }
            }
            if (-not (Test-Path "libvterm\CMakeLists.txt") -and (Test-Path "$RepoRoot\cmake\CMakeLists.libvterm.txt")) {
                Copy-Item "$RepoRoot\cmake\CMakeLists.libvterm.txt" "libvterm\CMakeLists.txt" -Force
            }
            if (Test-Path "$RepoRoot\cmake\libvterm-inc") {
                Copy-Item "$RepoRoot\cmake\libvterm-inc\*.inc" "libvterm\src\encoding\" -Force
            }
            cmake -S libvterm -B $libvtermDir -G $Generator -A $platform @InstanceArg
            if ($LASTEXITCODE) { throw "libvterm configure failed ($a)" }
            cmake --build $libvtermDir --config $Configuration
            if ($LASTEXITCODE) { throw "libvterm build failed ($a)" }
            $tpVterm = "third_party\libvterm\build-$($platform.ToLower())\Release"
            New-Item -ItemType Directory -Path $tpVterm -Force | Out-Null
            Copy-Item "$libvtermDir\Release\vterm.lib" "$tpVterm\vterm.lib" -Force

            # 2) Dependencies: vcpkg classic install (reads local K:\vcpkg\ports, no
            #    registry fetch). No-op when the triplet already has everything.
            Write-Host "--- vcpkg install ($triplet) ---" -ForegroundColor Yellow
            & $VcpkgExe install @VcpkgDeps --triplet $triplet --classic --clean-after-build --recurse
            if ($LASTEXITCODE) { throw "vcpkg install failed ($a)" }

            # 3) OceanTerm configure/build (manifest mode off -> uses K:\vcpkg\installed)
            # vcpkg.cmake refuses to toggle manifest mode in an existing build dir; wipe it.
            $cache = Join-Path $buildDir 'CMakeCache.txt'
            if ((Test-Path $cache) -and (Select-String -Path $cache -Pattern 'Z_VCPKG_CHECK_MANIFEST_MODE:INTERNAL=ON' -Quiet)) {
                Write-Host "Wiping $buildDir (was configured with manifest mode ON)" -ForegroundColor Yellow
                Remove-Item -Recurse -Force $buildDir
            }
            Write-Host "--- OceanTerm ($platform / $triplet) ---" -ForegroundColor Yellow
            cmake -S . -B $buildDir -G $Generator -A $platform `
                -DCMAKE_TOOLCHAIN_FILE="$Toolchain" `
                "-DVCPKG_TARGET_TRIPLET=$triplet" `
                "-DVCPKG_MANIFEST_MODE=OFF" @InstanceArg
            if ($LASTEXITCODE) { throw "CMake configure failed ($a)" }
            cmake --build $buildDir --config $Configuration
            if ($LASTEXITCODE) { throw "Build failed ($a)" }

            # 4) Stage payload (exe + app-local DLLs + locales + icon)
            Write-Host "--- Staging -> $stagingDir ---" -ForegroundColor Yellow
            if (Test-Path $stagingDir) { Remove-Item -Recurse -Force $stagingDir }
            New-Item -ItemType Directory -Path $stagingDir -Force | Out-Null
            Copy-Item "$buildDir\bin\$Configuration\*" $stagingDir -Recurse -Force
            Copy-Item 'src\OceanTerm.ico' $stagingDir -Force
            if (-not (Test-Path "$stagingDir\locales")) {
                Copy-Item 'locales' "$stagingDir\locales" -Recurse -Force
            }

            # Copy MSVC runtime (CRT) DLLs so users don't need VC++ Redistributable installed
            $crtDir = $null
            if ($VsInstance) {
                $crtPattern = Join-Path $VsInstance "VC\Redist\MSVC\*\$platform\Microsoft.VC*.CRT"
                $crtDir = Get-ChildItem -Path $crtPattern -Directory -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
            }
            if (-not $crtDir -and $env:VCToolsRedistDir) {
                $crtPattern = Join-Path $env:VCToolsRedistDir "$platform\Microsoft.VC*.CRT"
                $crtDir = Get-ChildItem -Path $crtPattern -Directory -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
            }
            if ($crtDir -and (Test-Path $crtDir.FullName)) {
                Write-Host "Copying MSVC CRT runtime DLLs from $($crtDir.FullName)..." -ForegroundColor Cyan
                Copy-Item (Join-Path $crtDir.FullName "*.dll") $stagingDir -Force
            } else {
                Write-Warning "Could not find MSVC CRT runtime directory for $platform"
            }
        } else {
            # Ensure MSVC runtime DLLs are present in staging dir even when repackaging with -SkipBuild
            $crtDir = $null
            if ($VsInstance) {
                $crtPattern = Join-Path $VsInstance "VC\Redist\MSVC\*\$platform\Microsoft.VC*.CRT"
                $crtDir = Get-ChildItem -Path $crtPattern -Directory -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
            }
            if (-not $crtDir -and $env:VCToolsRedistDir) {
                $crtPattern = Join-Path $env:VCToolsRedistDir "$platform\Microsoft.VC*.CRT"
                $crtDir = Get-ChildItem -Path $crtPattern -Directory -ErrorAction SilentlyContinue | Sort-Object FullName -Descending | Select-Object -First 1
            }
            if ($crtDir -and (Test-Path $crtDir.FullName) -and (Test-Path $stagingDir)) {
                Write-Host "Copying MSVC CRT runtime DLLs from $($crtDir.FullName)..." -ForegroundColor Cyan
                Copy-Item (Join-Path $crtDir.FullName "*.dll") $stagingDir -Force
            }
        }

        # 5) NSIS installer
        Write-Host "--- makensis ($a) ---" -ForegroundColor Yellow
        & $Makensis /DAPP_ARCH=$a /DAPP_VERSION=$Version /DSTAGING_DIR=$stagingDir package_windows.nsi
        if ($LASTEXITCODE) { throw "makensis failed ($a)" }
    }
}
finally {
    if ($swapped) {
        Copy-Item $CmakeListsBak $CmakeLists -Force
        Remove-Item $CmakeListsBak -Force
    }
}

Write-Host ""
Write-Host "=== Done ===" -ForegroundColor Green
Get-ChildItem "OceanTerm-win-*-v$Version-setup.exe" -ErrorAction SilentlyContinue |
    ForEach-Object { Write-Host "  $($_.Name)" -ForegroundColor Cyan }
