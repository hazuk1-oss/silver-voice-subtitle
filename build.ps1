#requires -Version 5.1
<#
    Build VoiceSubtitle from source with MinGW-w64 (gcc + g++).
    Output: build\out\VoiceSubtitle\  (ready to copy into UE4SS\Mods)
    overlay.exe and settings.exe are the same static executable under two names.
#>
param(
    [string]$GccBin = '',
    [string]$OutDir = ''
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

if (-not $GccBin) {
    $cmd = Get-Command gcc.exe -ErrorAction SilentlyContinue
    if ($cmd) { $GccBin = Split-Path -Parent $cmd.Source }
}
if (-not $GccBin) {
    throw '找不到 gcc.exe。请安装 MinGW-w64，或运行: .\build.ps1 -GccBin "C:\mingw64\bin"'
}
$gcc = Join-Path $GccBin 'gcc.exe'
$gxx = Join-Path $GccBin 'g++.exe'
foreach ($tool in @($gcc, $gxx)) {
    if (-not (Test-Path -LiteralPath $tool)) { throw "缺少编译器: $tool" }
}
if (-not $OutDir) { $OutDir = Join-Path $root 'build\out\VoiceSubtitle' }
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$scriptDir = Join-Path $OutDir 'Scripts'
New-Item -ItemType Directory -Force -Path $scriptDir | Out-Null

$src = Join-Path $root 'src'
$mh = Join-Path $root 'third_party\minhook'

Write-Host '[1/3] Building vsub.dll ...'
$a1 = @(
    '-O2', '-std=c11', '-shared', '-s',
    '-o', (Join-Path $OutDir 'vsub.dll'),
    (Join-Path $src 'vsub.c'), (Join-Path $src 'vsub_hook.c'),
    (Join-Path $mh 'src\buffer.c'), (Join-Path $mh 'src\hook.c'),
    (Join-Path $mh 'src\trampoline.c'),
    (Join-Path $mh 'src\hde\hde32.c'), (Join-Path $mh 'src\hde\hde64.c'),
    "-I$mh\include", "-I$mh\src", "-I$mh\src\hde",
    '-luser32', '-lkernel32'
)
& $gcc @a1
if ($LASTEXITCODE -ne 0) { throw "gcc failed with exit code $LASTEXITCODE" }

Write-Host '[2/3] Building overlay.exe + settings.exe (static runtime) ...'
$windres = Join-Path $GccBin 'windres.exe'
if (-not (Test-Path -LiteralPath $windres)) { throw "缺少资源编译器: $windres" }
$buildDir = Join-Path $root 'build'
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$resObj = Join-Path $buildDir 'ui_assets.o'
& $windres -I (Join-Path $root 'assets') -i (Join-Path $root 'ui_assets.rc') -O coff -o $resObj
if ($LASTEXITCODE -ne 0) { throw "windres failed with exit code $LASTEXITCODE" }
$a2 = @(
    '-O2', '-std=c++17', '-municode', '-mwindows', '-static', '-s',
    '-o', (Join-Path $OutDir 'overlay.exe'),
    (Join-Path $src 'overlay.cpp'),
    $resObj,
    '-luser32', '-lgdiplus', '-lole32', '-lgdi32', '-lshell32', '-lwinhttp'
)
& $gxx @a2
if ($LASTEXITCODE -ne 0) { throw "g++ failed with exit code $LASTEXITCODE" }

Copy-Item -LiteralPath (Join-Path $OutDir 'overlay.exe') -Destination (Join-Path $OutDir 'settings.exe') -Force

Write-Host '[3/3] Copying runtime files ...'
Copy-Item -LiteralPath (Join-Path $root 'mod\VoiceSubtitle\Scripts\main.lua') -Destination $scriptDir -Force
Copy-Item -LiteralPath (Join-Path $root 'mod\VoiceSubtitle\voice_map.tsv') -Destination $OutDir -Force
Copy-Item -LiteralPath (Join-Path $root 'mod\VoiceSubtitle\voice_atlas.tsv') -Destination $OutDir -Force
$textDir = Join-Path $OutDir 'texts'
New-Item -ItemType Directory -Force -Path $textDir | Out-Null
Copy-Item -Path (Join-Path $root 'mod\VoiceSubtitle\texts\*.tsv') -Destination $textDir -Force
foreach ($obsolete in @('subs.tsv', 'subs_official.tsv')) {
    $old = Join-Path $OutDir $obsolete
    if (Test-Path -LiteralPath $old) { Remove-Item -LiteralPath $old -Force }
}

Write-Host ''
Write-Host "Build complete: $OutDir"
Get-ChildItem -LiteralPath $OutDir -Recurse -File | ForEach-Object {
    '{0,-14} {1,8} bytes' -f $_.Name, $_.Length
}
