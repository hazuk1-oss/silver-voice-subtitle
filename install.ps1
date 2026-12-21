#requires -Version 5.1
<#
    Install / update VoiceSubtitle into an existing UE4SS Mods folder.
    Close the game first.

    Example:
      powershell -ExecutionPolicy Bypass -File .\install.ps1 -GameWin64Dir "D:\Games\Silver Palace\SilverPalace\Binaries\Win64"
#>
param(
    [string]$GameWin64Dir = ''
)
$ErrorActionPreference = 'Stop'

if (-not $GameWin64Dir) {
    Write-Host '请输入游戏的 Win64 目录（包含 ue4ss 文件夹的那个目录）：'
    $GameWin64Dir = (Read-Host).Trim().Trim('"')
}
$GameWin64Dir = $GameWin64Dir.Trim().Trim('"')
$GameWin64Dir = [System.IO.Path]::GetFullPath($GameWin64Dir)
$ue4ss = Join-Path $GameWin64Dir 'ue4ss'
$modsDir = Join-Path $ue4ss 'Mods'
if (-not (Test-Path -LiteralPath $modsDir -PathType Container)) {
    throw "没有在 $GameWin64Dir 下找到 ue4ss\Mods。请先安装 UE4SS，并确认路径指向游戏的 Binaries\Win64 文件夹。"
}

$running = Get-Process -Name 'SilverPalaceClient-Win64-Shipping' -ErrorAction SilentlyContinue
if ($running) {
    throw '游戏正在运行。请先完全退出游戏，再运行安装脚本。'
}

# Repo layout: <root>\mod\VoiceSubtitle ; release zip layout: <root>\VoiceSubtitle
$src = Join-Path $PSScriptRoot 'mod\VoiceSubtitle'
if (-not (Test-Path -LiteralPath $src -PathType Container)) { $src = Join-Path $PSScriptRoot 'VoiceSubtitle' }
if (-not (Test-Path -LiteralPath (Join-Path $src 'vsub.dll') -PathType Leaf)) {
    throw '安装文件不完整：找不到 VoiceSubtitle\vsub.dll。请解压完整的发布包。'
}

$modName = 'VoiceSubtitle'
$dst = Join-Path $modsDir $modName

if (Test-Path -LiteralPath $dst) {
    $stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
    $bak = "$dst.bak_$stamp"
    Move-Item -LiteralPath $dst -Destination $bak
    Write-Host "已把旧版本备份到: $bak"
}
New-Item -ItemType Directory -Force -Path (Join-Path $dst 'Scripts') | Out-Null
Copy-Item -LiteralPath (Join-Path $src 'vsub.dll') -Destination $dst
Copy-Item -LiteralPath (Join-Path $src 'overlay.exe') -Destination $dst
Copy-Item -LiteralPath (Join-Path $src 'settings.exe') -Destination $dst
Copy-Item -LiteralPath (Join-Path $src 'voice_map.tsv') -Destination $dst
Copy-Item -LiteralPath (Join-Path $src 'voice_atlas.tsv') -Destination $dst
New-Item -ItemType Directory -Force -Path (Join-Path $dst 'texts') | Out-Null
foreach ($lang in @('zh', 'ja', 'en', 'ko')) {
    Copy-Item -LiteralPath (Join-Path $src "texts\$lang.tsv") -Destination (Join-Path $dst 'texts')
}
Copy-Item -LiteralPath (Join-Path $src 'Scripts\main.lua') -Destination (Join-Path $dst 'Scripts')
if ($bak -and (Test-Path -LiteralPath (Join-Path $bak 'settings.ini') -PathType Leaf)) {
    Copy-Item -LiteralPath (Join-Path $bak 'settings.ini') -Destination $dst
    Write-Host '已保留旧版本的字幕设置 settings.ini。'
}

# Register the Lua mod in UE4SS's mods.txt.
$modsTxt = Join-Path $modsDir 'mods.txt'
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
if (Test-Path -LiteralPath $modsTxt -PathType Leaf) {
    $original = [System.IO.File]::ReadAllText($modsTxt, $utf8NoBom)
    $bakTxt = Join-Path $modsDir 'mods.txt.bak_silvervoice'
    if (-not (Test-Path -LiteralPath $bakTxt)) { Copy-Item -LiteralPath $modsTxt -Destination $bakTxt }
    if ($original -match '(?m)^\s*VoiceSubtitle\s*:') {
        $updated = [regex]::Replace($original, '(?m)^(\s*VoiceSubtitle\s*:\s*)\S+', '${1}1')
    } else {
        $nl = if ($original.Contains("`r`n")) { "`r`n" } else { "`n" }
        if ($original.Length -gt 0 -and -not $original.EndsWith("`n")) { $original += $nl }
        $updated = $original + "VoiceSubtitle : 1" + $nl
    }
    if ($updated -ne $original -or -not (Test-Path -LiteralPath $bakTxt)) {
        [System.IO.File]::WriteAllText($modsTxt, $updated, $utf8NoBom)
    }
} else {
    [System.IO.File]::WriteAllText($modsTxt, "VoiceSubtitle : 1`r`n", $utf8NoBom)
}

Write-Host ''
Write-Host "安装完成: $dst"
Write-Host '下一步: 启动游戏，在设置里确认语音语言为「日语」。字幕默认出现在屏幕下方、与原生字幕相近的位置。'
Write-Host '想调整字号、描边、背景暗化或位置，运行 mod 文件夹里的 settings.exe。'
Write-Host '卸载: 退出游戏后运行 uninstall.ps1。'
