# SPDX-License-Identifier: BSD-2-Clause
<#
.SYNOPSIS
Put the cywfm module, the chip's firmware files and the Wi-Fi settings on
an SD card that already holds a FreeBSD image (docs/install-card.md).
The Windows counterpart of tools/prepare-card.sh.

.DESCRIPTION
Windows reads only the FAT partition of the card, so everything goes to
the folder cywfm on it, with the passphrase in clear text in
cywfm\wifi.conf.  On the board, install.sh from that folder finishes the
installation and deletes wifi.conf.

The passphrase is asked for, or taken from the environment variable
CYWFM_PSK.

.PARAMETER Board
pi4 or zero2w.
.PARAMETER Drive
Drive letter of the card's FAT partition, as in E:
.PARAMETER Ssid
Name of the WPA2-PSK network.
.PARAMETER Country
Two-letter country code, as in GB.
.PARAMETER FirmwareDir
Take the firmware files from this folder instead of firmware\ in the
repository (a file missing there is downloaded).
.PARAMETER Module
cywfm.ko to use instead of the one in release\.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File tools\prepare-card.ps1 -Board zero2w -Drive E: -Ssid MyNetwork -Country GB
#>
param(
    [Parameter(Mandatory = $true)][ValidateSet('pi4', 'zero2w')][string]$Board,
    [Parameter(Mandatory = $true)][string]$Drive,
    [Parameter(Mandatory = $true)][string]$Ssid,
    [string]$Country = '',
    [string]$FirmwareDir = '',
    [string]$Module = ''
)

$ErrorActionPreference = 'Stop'
$tools = $PSScriptRoot
$repo = Split-Path -Parent $tools
$release = Join-Path $repo 'release\freebsd-15.1-arm64'
$chip = @{ pi4 = '43455'; zero2w = '43436s' }[$Board]
$utf8 = New-Object System.Text.UTF8Encoding($false)   # no byte order mark
if ($Country -cnotmatch '^([A-Z][A-Z])?$') { throw 'country must be two capital letters, as in GB' }

function Get-Sha256([string]$path) {
    (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLower()
}

$fat = if ($Drive -match '^[A-Za-z]:$') { "$Drive\" } else { $Drive }
$config = Join-Path $fat 'config.txt'
if (-not (Test-Path -LiteralPath $config)) {
    throw "no config.txt in ${fat}: not the FAT partition of the card"
}

if (-not $Module) {
    $Module = Join-Path $release 'cywfm.ko'
    $want = (@(Get-Content -LiteralPath (Join-Path $release 'SHA256'))[0] -split '\s+')[0]
    if ((Get-Sha256 $Module) -ne $want) { throw "checksum mismatch: $Module" }
}
if (-not (Test-Path -LiteralPath $Module -PathType Leaf)) { throw "no module: $Module" }

$psk = $env:CYWFM_PSK
if (-not $psk) {
    $secure = Read-Host -AsSecureString "Passphrase of $Ssid"
    $ptr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($secure)
    $psk = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($ptr)
    [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($ptr)
}
$pskLen = $utf8.GetByteCount($psk)
if ($pskLen -lt 8 -or $pskLen -gt 64) {
    throw 'the passphrase must have 8 to 63 characters (or be 64 hex digits)'
}

# Firmware: the files, their source commit and SHA-256 sums are in
# tools\firmware.list, shared with tools/fetch-firmware.sh.
if (-not $FirmwareDir) {
    $FirmwareDir = Join-Path $repo 'firmware'
    New-Item -ItemType Directory -Force -Path $FirmwareDir | Out-Null
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $list = Get-Content -LiteralPath (Join-Path $tools 'firmware.list') |
        Where-Object { $_ -and $_ -notmatch '^#' } | ForEach-Object { , ($_ -split '\s+') }
    $commit = ($list | Where-Object { $_[0] -eq 'commit' })[1]
    $base = "https://raw.githubusercontent.com/RPi-Distro/firmware-nonfree/$commit/debian/added-firmware"
    foreach ($row in ($list | Where-Object { $_[0] -eq $chip })) {
        $name = "brcmfmac$chip-sdio.$($row[1]).$($row[3])"
        $part = Join-Path $FirmwareDir ".$name.part"
        $local = Join-Path (Join-Path $repo 'firmware') $row[2]
        if (Test-Path -LiteralPath $local) {
            Copy-Item -LiteralPath $local -Destination $part
        } else {
            Invoke-WebRequest -UseBasicParsing -Uri "$base/$($row[2])" -OutFile $part
        }
        if ((Get-Sha256 $part) -ne $row[4]) {
            Remove-Item -LiteralPath $part
            throw "checksum mismatch for $($row[2])"
        }
        Move-Item -Force -LiteralPath $part -Destination (Join-Path $FirmwareDir $name)
        Write-Host "ok $name"
    }
}
$firmware = @(Get-ChildItem -LiteralPath $FirmwareDir -Filter "brcmfmac$chip-sdio.*")
if (-not ($firmware | Where-Object { $_.Name -like '*.bin' })) {
    throw "no firmware of chip $chip in $FirmwareDir"
}

$stage = Join-Path $fat 'cywfm'
New-Item -ItemType Directory -Force -Path (Join-Path $stage 'firmware') | Out-Null
Copy-Item -LiteralPath $Module -Destination (Join-Path $stage 'cywfm.ko')
$firmware | Copy-Item -Destination (Join-Path $stage 'firmware')

# install.sh must reach the board with Unix line ends, whatever git did
# to it at checkout.
$install = [IO.File]::ReadAllText((Join-Path $tools 'card-install.sh')) -replace "`r`n", "`n"
[IO.File]::WriteAllText((Join-Path $stage 'install.sh'), $install, $utf8)

$sums = @("$(Get-Sha256 (Join-Path $stage 'cywfm.ko'))  cywfm.ko")
$sums += $firmware | Sort-Object Name | ForEach-Object {
    "$(Get-Sha256 (Join-Path $stage "firmware\$($_.Name)"))  firmware/$($_.Name)"
}
[IO.File]::WriteAllText((Join-Path $stage 'SHA256'), (($sums -join "`n") + "`n"), $utf8)
[IO.File]::WriteAllText((Join-Path $stage 'wifi.conf'),
    "ssid=$Ssid`npsk=$psk`ncountry=$Country`n", $utf8)
Write-Host "wrote $stage"

# Zero 2 W: the stock line puts the SD card on the only controller that
# reaches the Wi-Fi chip (docs/boards.md).
if ($Board -eq 'zero2w') {
    $text = [IO.File]::ReadAllText($config)
    $line = '(?m)^dtoverlay=mmc[ \t]*\r?(\n|\z)'
    if ($text -match $line) {
        $backup = "$config.cywfm-bak"
        if (-not (Test-Path -LiteralPath $backup)) { Copy-Item -LiteralPath $config -Destination $backup }
        [IO.File]::WriteAllText($config, ($text -replace $line, ''), $utf8)
        Write-Host 'removed dtoverlay=mmc from config.txt (copy: config.txt.cywfm-bak)'
    }
}

Write-Host 'Eject the card, boot the board, log in as root and run:'
Write-Host '  sh /boot/efi/cywfm/install.sh'
