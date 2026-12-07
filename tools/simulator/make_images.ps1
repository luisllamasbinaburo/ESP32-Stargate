# Copyright 2026 Luis Llamas. SPDX-License-Identifier: Apache-2.0
# Builds the simulator, runs the scripted demo and writes docs/images/*.
# Needs CMake, a C++17 compiler and ImageMagick (magick) on PATH.
$ErrorActionPreference = 'Stop'
$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$buildDir = Join-Path $repoRoot 'build'
$frameDir = Join-Path $PSScriptRoot 'frames'
$imageDir = Join-Path $repoRoot 'docs/images'
New-Item -ItemType Directory -Force -Path $imageDir | Out-Null

cmake -S $repoRoot -B $buildDir
if ($LASTEXITCODE) { throw 'CMake configure failed' }
cmake --build $buildDir --config Release
if ($LASTEXITCODE) { throw 'CMake build failed' }

$simExe = Join-Path $buildDir 'tools/simulator/Release/stargate_sim.exe'
if (-not (Test-Path -LiteralPath $simExe)) { $simExe = Join-Path $buildDir 'tools/simulator/stargate_sim' }
& $simExe $frameDir
if ($LASTEXITCODE) { throw 'Simulation failed' }

# Main GIF: the device mock-up at 20 FPS, 55 % size.
# ImageMagick expands the wildcard itself (in name order): no command-line length limit.
magick -delay 5 -loop 0 (Join-Path $frameDir 'frame-*.ppm') -resize 55% -colors 96 -fuzz 3% -layers OptimizeTransparency (Join-Path $imageDir 'demo.gif')
if ($LASTEXITCODE) { throw 'GIF encoding failed' }

# Opening close-up at 1.5x native resolution; point sampling keeps trails sharp.
magick -delay 5 -loop 0 (Join-Path $frameDir 'opening-*.ppm') -filter point -resize 75% -colors 112 -layers Optimize (Join-Path $imageDir 'opening.gif')
if ($LASTEXITCODE) { throw 'Opening GIF encoding failed' }

foreach ($still in @('dialing', 'kawoosh', 'kawoosh2', 'open', 'ripple', 'closing', 'styles', 'device')) {
    magick (Join-Path $frameDir "$still.ppm") (Join-Path $imageDir "$still.png")
    if ($LASTEXITCODE) { throw "PNG encoding failed: $still" }
}
# Rectangular screens use the full renderer, with no round crop.
magick montage -background '#161b22' -fill white -font Arial -pointsize 20 `
    -label 'StickC Plus / 135 x 240' (Join-Path $frameDir 'portrait.ppm') `
    -label 'StickC Plus / 240 x 135' (Join-Path $frameDir 'landscape.ppm') `
    -label 'Core2 / 320 x 240 (rendered at 160 x 120)' (Join-Path $frameDir 'core2.ppm') `
    -tile 3x1 -geometry '+12+12' (Join-Path $imageDir 'layouts.png')
if ($LASTEXITCODE) { throw 'Layout PNG encoding failed' }
Get-ChildItem -LiteralPath $imageDir | Select-Object Name, Length
