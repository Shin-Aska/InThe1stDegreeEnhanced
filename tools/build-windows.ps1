# SPDX-License-Identifier: GPL-3.0-only
# Build in a dedicated PowerShell process. Only the selected build/cache trees are written.
[CmdletBinding()]
param(
    [string]$BuildDir = 'build',
    [string]$DependencyDir,
    [string]$CueDirectory,
    [string]$BankDirectory,
    [string]$Python = 'python',
    [ValidateSet('Release', 'RelWithDebInfo')]
    [string]$BuildType = 'Release',
    [switch]$BuildOnly
)
$ErrorActionPreference = 'Stop'
$SourceDir = (Resolve-Path "$PSScriptRoot/..").Path
$BuildDir = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($BuildDir)
if (-not $DependencyDir) { $DependencyDir = "$BuildDir/deps" }
$Root = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($DependencyDir)
$Python = (Get-Command $Python -CommandType Application | Select-Object -First 1).Source
$GitBash = Join-Path (Split-Path (Split-Path (Get-Command git.exe).Source)) 'bin/bash.exe'
if (-not (Test-Path $GitBash)) { $GitBash = "$env:ProgramFiles/Git/bin/bash.exe" }
if (-not (Test-Path $GitBash)) { throw 'Install Git for Windows with Git Bash.' }

function Invoke-BuildTool([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed (exit $LASTEXITCODE)" }
}

function Get-VerifiedArchive([string]$Name, [string]$Url, [string]$Digest) {
    $Path = Join-Path "$Root/archives" $Name
    if (-not (Test-Path -LiteralPath $Path)) {
        Write-Host "Downloading $Name"
        Invoke-BuildTool curl.exe @('--fail', '--silent', '--show-error', '--location', '--proto', '=https',
            '--connect-timeout', '30', '--retry', '3', '--output', "$Path.part", $Url)
        if ((Get-FileHash -LiteralPath "$Path.part" -Algorithm SHA256).Hash -ne $Digest) {
            throw "Checksum mismatch for downloaded $Name"
        }
        Move-Item -LiteralPath "$Path.part" -Destination $Path
    } elseif ((Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash -ne $Digest) {
        throw "Checksum mismatch for $Path. Clear that cached file before rebuilding."
    }
}

$vsRoot = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsRoot) { throw 'Install Visual Studio 2022 or newer with Desktop development with C++ and CMake tools.' }
$devCmd = "$vsRoot\Common7\Tools\VsDevCmd.bat"
& cmd.exe /d /c "call `"$devCmd`" -arch=x64 -host_arch=x64 -no_logo >nul && set" | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($Matches[1],$Matches[2],'Process') }
}
$env:PATH = "$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;$env:PATH"
$env:IN1D_VC = Split-Path (Get-Command cl.exe).Source
$env:IN1D_ROOT = $Root
$env:CHERE_INVOKING = '1'

New-Item -ItemType Directory -Force -Path "$Root/archives" | Out-Null
$sdl = 'https://github.com/libsdl-org/SDL/releases/download/release-3.4.22'
Get-VerifiedArchive 'SDL3-devel-3.4.22-VC.zip' "$sdl/SDL3-devel-3.4.22-VC.zip" `
    '8e2abf2c6a0d91593b1cc9af6da5368f916da7fc8defae1bb1921247ba30954b'
Get-VerifiedArchive 'SDL3-3.4.22.tar.gz' "$sdl/SDL3-3.4.22.tar.gz" `
    '60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbE3ec9427'
Get-VerifiedArchive 'ffmpeg-8.1.4.tar.xz' 'https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz' `
    '8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac'
Get-VerifiedArchive 'fluidsynth-2.6.3.tar.gz' 'https://codeload.github.com/FluidSynth/fluidsynth/tar.gz/refs/tags/v2.6.3' `
    'c51ebe04c8a445f4a7dd5a86e09a27b5c5af547756574edc52fc61c88ebe8427'
Get-VerifiedArchive 'make-4.4.1-3-x86_64.pkg.tar.zst' 'https://repo.msys2.org/msys/x86_64/make-4.4.1-3-x86_64.pkg.tar.zst' `
    'af0bdba17f06fe037f0194069adaa31a8fe45f1a11381501896aea1fae37bd5d'

Push-Location $Root
try {
    if (-not (Test-Path 'sdl/SDL3-3.4.22/cmake/SDL3Config.cmake')) {
        New-Item -ItemType Directory -Force -Path sdl | Out-Null
        Invoke-BuildTool tar.exe @('-xf', 'archives/SDL3-devel-3.4.22-VC.zip', '-C', 'sdl')
    }
    if (-not (Test-Path 'fluid/bin/libfluidsynth-3.dll')) {
        Invoke-BuildTool $Python @('-m', 'tarfile', '--filter', 'data', '-e', 'archives/fluidsynth-2.6.3.tar.gz', '.')
        Invoke-BuildTool cmake @('-S', 'fluidsynth-2.6.3', '-B', 'fluid-build', '-G', 'Ninja',
            '-DCMAKE_BUILD_TYPE=Release', "-DCMAKE_INSTALL_PREFIX=$Root/fluid",
            '-DBUILD_SHARED_LIBS=ON',
            '-Denable-floats=ON',
            '-Dosal=cpp11',
            '-Denable-libsndfile=OFF',
            '-Denable-network=OFF',
            '-Denable-openmp=OFF',
            '-Denable-winmidi=OFF',
            '-Denable-sdl3=OFF',
            '-Denable-wasapi=OFF',
            '-Denable-dsound=OFF',
            '-Denable-waveout=OFF',
            '-Denable-signalsmith=OFF',
            '-Denable-readline=OFF',
            '-Denable-aufile=OFF',
            '-Denable-jack=OFF',
            '-Denable-ladspa=OFF')
        Invoke-BuildTool cmake @('--build', 'fluid-build', '--target', 'install', '--parallel', '6')
    }
    Copy-Item -LiteralPath 'fluidsynth-2.6.3/LICENSE' -Destination 'fluid/LICENSE'
    if (-not (Test-Path 'ffmpeg/include/libavutil/ffversion.h')) {
        Invoke-BuildTool cmake @('-E', 'tar', 'xf', 'archives/make-4.4.1-3-x86_64.pkg.tar.zst', 'usr/bin/make.exe')
        Invoke-BuildTool $Python @('-m', 'tarfile', '--filter', 'data', '-e', 'archives/ffmpeg-8.1.4.tar.xz', '.')
        Invoke-BuildTool $GitBash @('--noprofile', '--norc', "$PSScriptRoot/build-ffmpeg.sh")
    }
    Copy-Item -Path 'ffmpeg/bin/*.lib' -Destination 'ffmpeg/lib'
    Copy-Item -LiteralPath 'ffmpeg-8.1.4/COPYING.LGPLv2.1' -Destination 'ffmpeg/COPYING.LGPLv2.1'
} finally {
    Pop-Location
}

$Options = @('-S', $SourceDir, '-B', $BuildDir, '-G', 'Ninja', "-DCMAKE_BUILD_TYPE=$BuildType",
    "-DPython3_EXECUTABLE=$Python", "-DSDL3_DIR:PATH=$Root/sdl/SDL3-3.4.22/cmake",
    "-DFFMPEG_ROOT=$Root/ffmpeg", "-DFLUIDSYNTH_ROOT=$Root/fluid", "-DDISC_INSPECT_CUE_DIR=$CueDirectory")
if ($BankDirectory) { $Options += "-DIN1D_GENERALUSER_DIR=$BankDirectory" }
if ($BuildOnly) { $Options += '-DBUILD_TESTING=ON' }
Invoke-BuildTool cmake $Options
Invoke-BuildTool cmake @('--build', $BuildDir, '--parallel', '6')
if ($BuildOnly) { return }
Invoke-BuildTool ctest @('--test-dir', $BuildDir, '--output-on-failure', '--no-tests=error')
Invoke-BuildTool cpack @('--config', "$BuildDir/CPackConfig.cmake", '-B', "$BuildDir/packages")
