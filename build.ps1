# Builds the plugin folder "GeorgeRain - VST - Lyrics" into build/ with Zig
# (https://ziglang.org; put zig on PATH or set ZIG). Same targets and flags as the
# MPC Plugin SDK's tools/build.py (glibc 2.31, cortex-a17 / cortex-a55).
#
#   .\build.ps1

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$fw   = Join-Path $root 'framework'
$src  = @(Get-ChildItem (Join-Path $root 'src') -Filter *.cpp | ForEach-Object FullName)
$manifest = Get-Content (Join-Path $root 'plugin.json') -Raw | ConvertFrom-Json
$out = Join-Path $root "build\$($manifest.manufacturer) - VST - $($manifest.name)"

$zig = $env:ZIG
if (-not $zig) { $c = Get-Command zig -ErrorAction SilentlyContinue; if ($c) { $zig = $c.Source } }
if (-not $zig) { throw 'Zig not found: put zig on PATH or set ZIG' }

if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $out 'VST'), (Join-Path $out 'Plugin Skins') | Out-Null
Copy-Item (Join-Path $root 'plugin.json') $out
Copy-Item (Join-Path $root 'skins\*') (Join-Path $out 'Plugin Skins')
Copy-Item (Join-Path $root 'Content') $out -Recurse
$v = $manifest.version; while (($v.Split('.')).Count -lt 4) { $v += '.0' }
$xml = "<?xml version=`"1.0`" encoding=`"utf-8`"?>`n<plugincontent version=`"1.0`">`n    <version>$v</version>`n    <uiversion>0.1.0.0</uiversion>`n</plugincontent>`n"
[IO.File]::WriteAllText((Join-Path $out 'version.xml'), $xml, (New-Object Text.UTF8Encoding($false)))

$common = @('-std=c++17', '-O2', '-fPIC', '-shared', '-fvisibility=hidden', '-fvisibility-inlines-hidden',
            '-ffunction-sections', '-fdata-sections', '-Wall', '-Wextra', "-I$fw", "-I$(Join-Path $root 'src')",
            '-Wl,--gc-sections', '-Wl,-s', "-Wl,--version-script=$(Join-Path $root 'tools\exports.map')")
foreach ($t in @(@{ T = 'arm-linux-gnueabihf.2.31'; Cpu = 'cortex_a17'; File = $manifest.file32 },
                 @{ T = 'aarch64-linux-gnu.2.31';   Cpu = 'cortex_a55'; File = $manifest.file64 })) {
    & $zig c++ -target $t.T "-mcpu=$($t.Cpu)" @common -o (Join-Path $out $t.File) @src
    if ($LASTEXITCODE) { throw "build failed for $($t.T)" }
    Write-Host "built $($t.File)"
}
Write-Host "Plugin folder: $out"
