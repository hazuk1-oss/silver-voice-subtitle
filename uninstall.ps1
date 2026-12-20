#requires -Version 5.1
<#
    Remove VoiceSubtitle from UE4SS\Mods. Close the game first.
    Backups created by install.ps1 (VoiceSubtitle.bak_*) are left untouched.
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
$modsDir = Join-Path (Join-Path $GameWin64Dir 'ue4ss') 'Mods'
if (-not (Test-Path -LiteralPath $modsDir -PathType Container)) {
    throw "没有在 $GameWin64Dir 下找到 ue4ss\Mods。"
}
$running = Get-Process -Name 'SilverPalaceClient-Win64-Shipping' -ErrorAction SilentlyContinue
if ($running) { throw '游戏正在运行。请先完全退出游戏，再运行卸载脚本。' }

$dst = Join-Path $modsDir 'VoiceSubtitle'
if (Test-Path -LiteralPath $dst -PathType Container) {
    Remove-Item -LiteralPath $dst -Recurse -Force
    Write-Host "已删除: $dst"
} else {
    Write-Host '没有找到已安装的 VoiceSubtitle 文件夹，跳过删除。'
}

$modsTxt = Join-Path $modsDir 'mods.txt'
if (Test-Path -LiteralPath $modsTxt -PathType Leaf) {
    $utf8NoBom = New-Object System.Text.UTF8Encoding($false)
    $text = [System.IO.File]::ReadAllText($modsTxt, $utf8NoBom)
    $new = [regex]::Replace($text, '(?m)^\s*VoiceSubtitle\s*:[^\r\n]*(\r?\n)?', '')
    if ($new -ne $text) {
        [System.IO.File]::WriteAllText($modsTxt, $new, $utf8NoBom)
        Write-Host '已从 mods.txt 移除 VoiceSubtitle。'
    }
}
Write-Host '卸载完成。安装时留下的 .bak_* 备份没有删除，可自行清理。'
