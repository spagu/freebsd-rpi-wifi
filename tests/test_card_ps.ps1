# SPDX-License-Identifier: BSD-2-Clause
<#
.SYNOPSIS
Test of tools\prepare-card.ps1 against folders that stand for the card.
The Windows counterpart of tests/test_card.sh.

.DESCRIPTION
Never touches a drive: the repository's tools\, firmware\ and release\
are copied to a new folder under $env:TEMP, the cards are folders
there, and everything is deleted at the end.  The network name and the
passphrase are made up.  One firmware file is downloaded from its
public source unless -SkipDownload is given.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File tests\test_card_ps.ps1
#>
param([switch]$SkipDownload)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$work = Join-Path $env:TEMP ('cywfm-test-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
$psExe = Join-Path $PSHOME $(if ($PSVersionTable.PSEdition -eq 'Core') { 'pwsh.exe' } else { 'powershell.exe' })
$psk = 'pass "phrase" $1'
$script:fails = 0

function Check([string]$what, [bool]$cond) {
    if ($cond) { Write-Host "ok   $what" } else { Write-Host "FAIL $what"; $script:fails++ }
}

# Run prepare-card.ps1 of a repository copy in a new shell; returns the exit code.
function Invoke-Prepare([string]$root, [string[]]$arguments, [string]$passphrase = $psk) {
    $env:CYWFM_PSK = $passphrase
    $script = Join-Path $root 'tools\prepare-card.ps1'
    # Windows PowerShell 5.1 turns a native command's stderr into an error
    # record that "Stop" would throw.
    $ErrorActionPreference = 'Continue'
    & $psExe -NoProfile -ExecutionPolicy Bypass -File $script @arguments 2>&1 | Out-Null
    $LASTEXITCODE
}

function New-Repo([string]$name) {
    $dest = Join-Path $work $name
    New-Item -ItemType Directory -Force -Path $dest | Out-Null
    foreach ($d in 'tools', 'firmware', 'release') {
        Copy-Item -Recurse -LiteralPath (Join-Path $repo $d) -Destination $dest
    }
    $dest
}

function New-Card([string]$name) {
    $card = Join-Path $work $name
    New-Item -ItemType Directory -Force -Path $card | Out-Null
    [IO.File]::WriteAllText((Join-Path $card 'config.txt'), "arm_64bit=1`ndtoverlay=mmc`ndtoverlay=disable-bt`n")
    $card
}

function Get-Sha([string]$path) { (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLower() }

# Installed names and sums of a chip, from tools\firmware.list.
function Get-Expected([string]$chip) {
    Get-Content -LiteralPath (Join-Path $repo 'tools\firmware.list') |
        Where-Object { $_ -and $_ -notmatch '^#' } | ForEach-Object { , ($_ -split '\s+') } |
        Where-Object { $_[0] -eq $chip } |
        ForEach-Object { [pscustomobject]@{ Name = "brcmfmac$chip-sdio.$($_[1]).$($_[3])"; Sum = $_[4] } }
}

function Test-Staged([string]$label, [string]$card, [string]$chip) {
    $stage = Join-Path $card 'cywfm'
    $expected = @(Get-Expected $chip)
    $files = @(Get-ChildItem -LiteralPath (Join-Path $stage 'firmware') | ForEach-Object Name)
    Check "${label}: $($expected.Count) firmware files under board names" (
        $files.Count -eq $expected.Count -and -not (Compare-Object $files ($expected | ForEach-Object Name)))
    $sumsOk = $true
    foreach ($e in $expected) {
        $p = Join-Path $stage "firmware\$($e.Name)"
        if (-not (Test-Path -LiteralPath $p) -or (Get-Sha $p) -ne $e.Sum) { $sumsOk = $false }
    }
    Check "${label}: firmware sums match firmware.list" $sumsOk
    Check "${label}: module is the released one" (
        (Get-Sha (Join-Path $stage 'cywfm.ko')) -eq (Get-Sha (Join-Path $repo 'release\freebsd-15.1-arm64\cywfm.ko')))
    $lines = @(Get-Content -LiteralPath (Join-Path $stage 'SHA256'))
    $listed = $true
    foreach ($l in $lines) {
        $sum, $name = $l -split '  ', 2
        $p = Join-Path $stage ($name -replace '/', '\')
        if (-not (Test-Path -LiteralPath $p) -or (Get-Sha $p) -ne $sum) { $listed = $false }
    }
    Check "${label}: SHA256 names $($expected.Count + 1) files and all sums match" ($listed -and $lines.Count -eq $expected.Count + 1)
    $bytes = [IO.File]::ReadAllBytes((Join-Path $stage 'install.sh'))
    Check "${label}: install.sh has Unix line ends" (-not ($bytes -contains 13))
    $source = [IO.File]::ReadAllText((Join-Path $repo 'tools\card-install.sh')) -replace "`r`n", "`n"
    Check "${label}: install.sh is the source" ($source -ceq [IO.File]::ReadAllText((Join-Path $stage 'install.sh')))
}

try {
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    Write-Host "PowerShell $($PSVersionTable.PSVersion) ($($PSVersionTable.PSEdition)), work folder under TEMP"

    # Pi 4 from the copied firmware\ folder.
    $r = New-Repo 'repoA'
    $card = New-Card 'pi4'
    Check 'pi4: runs' ((Invoke-Prepare $r @('-Board', 'pi4', '-Drive', $card, '-Ssid', 'Test Net', '-Country', 'GB')) -eq 0)
    Test-Staged 'pi4' $card '43455'
    $wifi = [IO.File]::ReadAllText((Join-Path $card 'cywfm\wifi.conf'))
    Check 'pi4: wifi.conf has ssid, passphrase as typed, country' ($wifi -ceq "ssid=Test Net`npsk=$psk`ncountry=GB`n")
    Check 'pi4: config.txt keeps dtoverlay=mmc' ([IO.File]::ReadAllText((Join-Path $card 'config.txt')) -match '(?m)^dtoverlay=mmc$')
    Check 'pi4: no config.txt copy' (-not (Test-Path -LiteralPath (Join-Path $card 'config.txt.cywfm-bak')))
    Check 'pi4: no half-written .part file' (@(Get-ChildItem -Force -LiteralPath (Join-Path $r 'firmware') -Filter '*.part').Count -eq 0)

    # Zero 2 W: dtoverlay=mmc removed, copy kept, second run safe.
    $card = New-Card 'zero'
    Check 'zero2w: runs' ((Invoke-Prepare $r @('-Board', 'zero2w', '-Drive', $card, '-Ssid', 'Test Net')) -eq 0)
    Test-Staged 'zero2w' $card '43436s'
    $cfg = [IO.File]::ReadAllText((Join-Path $card 'config.txt'))
    Check 'zero2w: dtoverlay=mmc removed, other lines kept' (($cfg -notmatch 'mmc') -and ($cfg -ceq "arm_64bit=1`ndtoverlay=disable-bt`n"))
    Check 'zero2w: copy has the stock file' ([IO.File]::ReadAllText((Join-Path $card 'config.txt.cywfm-bak')) -match '(?m)^dtoverlay=mmc$')
    Check 'zero2w: empty country' ([IO.File]::ReadAllText((Join-Path $card 'cywfm\wifi.conf')) -match '(?m)^country=$')
    Check 'zero2w: second run' ((Invoke-Prepare $r @('-Board', 'zero2w', '-Drive', $card, '-Ssid', 'Test Net')) -eq 0)
    Check 'zero2w: copy still the stock file' ([IO.File]::ReadAllText((Join-Path $card 'config.txt.cywfm-bak')) -match '(?m)^dtoverlay=mmc$')
    Test-Staged 'zero2w again' $card '43436s'

    # No network when every file is in firmware\: a commit that does not exist would give 404.
    $r = New-Repo 'repoOffline'
    $list = Join-Path $r 'tools\firmware.list'
    $text = [IO.File]::ReadAllText($list) -replace '(?m)^commit [0-9a-f]+', 'commit 0000000000000000000000000000000000000000'
    [IO.File]::WriteAllText($list, $text)
    $card = New-Card 'offline'
    Check 'no network (bad source commit, files present): runs' ((Invoke-Prepare $r @('-Board', 'pi4', '-Drive', $card, '-Ssid', 'Test Net')) -eq 0)
    Test-Staged 'no network' $card '43455'

    # With the same bad commit a missing file cannot be fetched: must fail, stage nothing.
    $missing = 'cypress\cyfmac43455-sdio-standard.bin'
    Remove-Item -LiteralPath (Join-Path $r "firmware\$missing")
    $card = New-Card 'offlineMissing'
    Check 'bad source commit, file missing: refused' ((Invoke-Prepare $r @('-Board', 'pi4', '-Drive', $card, '-Ssid', 'Test Net')) -ne 0)
    Check 'bad source commit, file missing: nothing staged' (-not (Test-Path -LiteralPath (Join-Path $card 'cywfm')))
    if ($SkipDownload) {
        Write-Host 'skip download part: -SkipDownload'
    } else {
        $r = New-Repo 'repoDownload'
        Remove-Item -LiteralPath (Join-Path $r "firmware\$missing")
        $card = New-Card 'download'
        Check 'one file missing: downloaded, runs' ((Invoke-Prepare $r @('-Board', 'pi4', '-Drive', $card, '-Ssid', 'Test Net')) -eq 0)
        Test-Staged 'download' $card '43455'
    }

    # Refusals.
    $r = New-Repo 'repoRefuse'
    $card = New-Card 'bad'
    Check 'country in small letters refused' ((Invoke-Prepare $r @('-Board', 'pi4', '-Drive', $card, '-Ssid', 'Test Net', '-Country', 'gb')) -ne 0)
    Check 'short passphrase refused' ((Invoke-Prepare $r @('-Board', 'pi4', '-Drive', $card, '-Ssid', 'Test Net') 'short') -ne 0)
    Check 'not a card refused' ((Invoke-Prepare $r @('-Board', 'pi4', '-Drive', $work, '-Ssid', 'Test Net')) -ne 0)
    Check 'unknown board refused' ((Invoke-Prepare $r @('-Board', 'pi9', '-Drive', $card, '-Ssid', 'Test Net')) -ne 0)
    Check 'missing module refused' ((Invoke-Prepare $r @('-Board', 'pi4', '-Drive', $card, '-Ssid', 'Test Net', '-Module', (Join-Path $work 'none.ko'))) -ne 0)
    Check 'refusals staged nothing' (-not (Test-Path -LiteralPath (Join-Path $card 'cywfm')))
} finally {
    Remove-Item Env:\CYWFM_PSK -ErrorAction SilentlyContinue
    Remove-Item -Recurse -Force -LiteralPath $work -ErrorAction SilentlyContinue
}

if ($script:fails -ne 0) { Write-Host "$script:fails failed"; exit 1 }
Write-Host 'all passed'
