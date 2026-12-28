param(
    [ValidateSet("Release", "Debug")]
    [string]$Config = "Release",
    [switch]$CleanTemp,
    [switch]$SkipExternalFetch
)

$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
Write-Host "=== StrataEngine Automated Builder ($Config) ===" -ForegroundColor Cyan

# 1. Auto-fetch lightweight optional External modules if missing (skipping heavy demo assets)
if (-not $SkipExternalFetch) {
    if (-not (Test-Path "$Root\External\ozz-animation\CMakeLists.txt")) {
        Write-Host "[1/4] Fetching ozz-animation..." -ForegroundColor Yellow
        git clone --depth 1 https://github.com/guillaumeblanc/ozz-animation.git "$Root\External\ozz-animation"
    }
    if (-not (Test-Path "$Root\External\Effekseer\CMakeLists.txt")) {
        Write-Host "[1/4] Fetching Effekseer + LLGI..." -ForegroundColor Yellow
        git clone --depth 1 https://github.com/effekseer/Effekseer.git "$Root\External\Effekseer"
        git -C "$Root\External\Effekseer" submodule update --init --depth 1 Dev/Cpp/3rdParty/LLGI
    }
    if (-not (Test-Path "$Root\External\tinybvh\tiny_bvh.h")) {
        Write-Host "[1/4] Fetching tinybvh headers only (~0.8 MB)..." -ForegroundColor Yellow
        New-Item -ItemType Directory -Path "$Root\External\tinybvh" -Force | Out-Null
        $tinyHeaders = @("tiny_bvh.h", "tiny_bvh_base.h", "tiny_bvh_c.h", "tiny_bvh_x86_float.h", "tiny_bvh_x86_double.h", "tiny_bvh_arm_float.h", "tiny_bvh_arm_double.h", "LICENSE")
        foreach ($h in $tinyHeaders) {
            Invoke-WebRequest -Uri "https://raw.githubusercontent.com/jbikker/tinybvh/main/$h" -OutFile "$Root\External\tinybvh\$h"
        }
    }
}

# 2. Configure CMake (incremental — preserves build/ and vcpkg_installed/)
Write-Host "[2/4] Configuring CMake (Visual Studio 17 2022 x64)..." -ForegroundColor Yellow
$Toolchain = "$Root\External\vcpkg\scripts\buildsystems\vcpkg.cmake"
if (Test-Path $Toolchain) {
    cmake -S "$Root" -B "$Root\build" -G "Visual Studio 17 2022" -A x64 "-DCMAKE_TOOLCHAIN_FILE=$Toolchain"
} else {
    cmake -S "$Root" -B "$Root\build" -G "Visual Studio 17 2022" -A x64
}
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }

# 3. Build StrataEditor, StrataRuntime, StrataMCP (auto-syncs latest binaries + DLLs into Bin/)
Write-Host "[3/4] Building StrataEditor, StrataRuntime, StrataMCP ($Config)..." -ForegroundColor Yellow
cmake --build "$Root\build" --config $Config --target StrataEditor StrataRuntime StrataMCP --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed." }

# Ensure vcpkg applocal DLLs (copied after POST_BUILD) are also synced into Bin/
New-Item -ItemType Directory -Path "$Root\Bin" -Force | Out-Null
Get-ChildItem -Path "$Root\build\Editor\$Config" -Filter "*.dll" -ErrorAction SilentlyContinue | Copy-Item -Destination "$Root\Bin" -Force
Get-ChildItem -Path "$Root\build\Runtime\$Config" -Filter "*.dll" -ErrorAction SilentlyContinue | Copy-Item -Destination "$Root\Bin" -Force

# 4. Optional cleanup of vcpkg temp caches (keeps build/vcpkg_installed intact)
if ($CleanTemp) {
    Write-Host "[4/4] Cleaning temporary vcpkg buildtrees/downloads/packages..." -ForegroundColor Yellow
    foreach ($d in @("$Root\External\vcpkg\buildtrees", "$Root\External\vcpkg\downloads", "$Root\External\vcpkg\packages")) {
        if (Test-Path $d) { Remove-Item -Path $d -Recurse -Force -ErrorAction SilentlyContinue }
    }
}

Write-Host ""
Write-Host "BUILD SUCCEEDED ($Config)!" -ForegroundColor Green
Write-Host "Latest executables synced to: $Root\Bin\" -ForegroundColor Cyan
Write-Host "  - $Root\Bin\StrataEditor.exe"
Write-Host "  - $Root\Bin\StrataRuntime.exe"
Write-Host "  - $Root\Bin\StrataMCP.exe"
