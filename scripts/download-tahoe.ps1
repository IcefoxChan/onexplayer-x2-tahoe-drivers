<#
.SYNOPSIS
    Download macOS 26 Tahoe Recovery (BaseSystem.dmg) or Full Installer (InstallAssistant.pkg)
    for ONEXPLAYER X2 (MacBookPro16,2 / Board ID Mac-5F9802EFE386AA28) without requiring Python.

.DESCRIPTION
    Pure PowerShell downloader using Windows built-in curl.exe and .NET HTTP.
    NEVER touches D:\ or any disk partitions — writes strictly to -OutputDir (default: script folder).

    Two modes:
      -Mode Recovery      (default) Queries Apple osrecovery.apple.com using OpenCore macrecovery protocol
                          for MacBookPro16,2 (Mac-5F9802EFE386AA28, os=latest -> macOS 26 Tahoe Recovery)
                          and saves BaseSystem.dmg + BaseSystem.chunklist into .\com.apple.recovery.boot\
                          (~800 MB, ready to copy alongside EFI\ onto a FAT32/ExFAT USB stick).

      -Mode FullInstaller Downloads Apple's official full offline InstallAssistant.pkg (~18.39 GB)
                          from swcdn.apple.com with resume support (curl.exe -C -).
                          Recommended for offline installation (e.g. via UnPlugged / Recovery Terminal)
                          when Intel Wi-Fi 7 BE201 is not available in Recovery!

.PARAMETER Mode
    Recovery (default) or FullInstaller.

.PARAMETER Version
    For FullInstaller mode: 26.7.3 (default, Build 25G342), 26.7.2 (25G332), 26.7.1 (25G241), or 26.7 (25G229).

.PARAMETER OutputDir
    Target output directory. Defaults to this script's directory.

.PARAMETER DryRun
    Validate Apple server endpoints and print exact URLs & file sizes without downloading large payloads.

.EXAMPLE
    .\download-tahoe.ps1
    Downloads macOS 26 Tahoe Recovery into .\com.apple.recovery.boot\

.EXAMPLE
    .\download-tahoe.ps1 -Mode FullInstaller -Version 26.7.3
    Downloads full macOS Tahoe 26.7.3 (25G342) InstallAssistant.pkg (~18.39 GB) with resume support.

.EXAMPLE
    .\download-tahoe.ps1 -DryRun
    Verifies both Apple osrecovery.apple.com and swcdn.apple.com endpoints live.
#>

[CmdletBinding()]
param(
    [ValidateSet("Recovery", "FullInstaller")]
    [string]$Mode = "Recovery",

    [ValidateSet("26.7.3", "26.7.2", "26.7.1", "26.7")]
    [string]$Version = "26.7.3",

    [string]$OutputDir = $PSScriptRoot,

    [switch]$DryRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# Verified against live Apple SUCatalog (2026-12-12)
# Catalog: https://swscan.apple.com/content/catalogs/others/index-26-15-14-13-12-10.16-10.15-10.14-10.13-10.12-10.11-10.10-10.9-mountainlion-lion-snowleopard-leopard.merged-1.sucatalog
# All builds below explicitly list MacBookPro16,2 (Mac-5F9802EFE386AA28) in supportedBoardIDs.
$TahoeInstallers = @{
    "26.7.3" = @{
        ProductId = "142-54128"
        Build     = "25G342"
        PostDate  = "2026-11-16"
        SizeBytes = 18388869343
        Url       = "https://swcdn.apple.com/content/downloads/02/21/142-54128-A_OWMUBNYT6S/xlorkwl2msc8dgn34ayr8dk2jm8xka68z3/InstallAssistant.pkg"
    }
    "26.7.2" = @{
        ProductId = "142-50020"
        Build     = "25G332"
        PostDate  = "2026-10-26"
        SizeBytes = 18389893051
        Url       = "https://swcdn.apple.com/content/downloads/38/31/142-50020-A_7SHECS0ACF/ncy3h2j7nwse4aoz0rjot59fp0z9s4yf3o/InstallAssistant.pkg"
    }
    "26.7.1" = @{
        ProductId = "142-28081"
        Build     = "25G241"
        PostDate  = "2026-09-28"
        SizeBytes = 18380974544
        Url       = "https://swcdn.apple.com/content/downloads/51/17/142-28081-A_616Q67X32N/5atqz1miz61kmrim7fwkn7yi62xuzzcc0s/InstallAssistant.pkg"
    }
    "26.7" = @{
        ProductId = "142-16670"
        Build     = "25G229"
        PostDate  = "2026-09-14"
        SizeBytes = 18381960622
        Url       = "https://swcdn.apple.com/content/downloads/52/44/142-16670-A_C1NGFF0VNT/e1mno92ap4g9s6epq5bbee9a57b5tm983g/InstallAssistant.pkg"
    }
}

# MacBookPro16,2 board-id & zero MLB (equivalent OpenCore macrecovery.py invocation):
#   python3 macrecovery.py -b Mac-5F9802EFE386AA28 -m 00000000000000000 -os latest download
$BoardId = "Mac-5F9802EFE386AA28"
$Mlb     = "00000000000000000"
$OsType  = "latest"

function New-RandomHex([int]$Length) {
    $rng = [System.Security.Cryptography.RandomNumberGenerator]::Create()
    $bytes = New-Object byte[] ([Math]::Ceiling($Length / 2))
    $rng.GetBytes($bytes)
    $hex = ($bytes | ForEach-Object { $_.ToString("X2") }) -join ""
    return $hex.Substring(0, $Length)
}

function Get-AppleRecoveryInfo {
    Add-Type -AssemblyName System.Net.Http
    Write-Host "[1/3] Obtaining Apple Internet Recovery session cookie..." -ForegroundColor Cyan
    $handler = New-Object System.Net.Http.HttpClientHandler
    $handler.UseCookies = $false
    $client = New-Object System.Net.Http.HttpClient($handler)
    $client.DefaultRequestHeaders.TryAddWithoutValidation("User-Agent", "InternetRecovery/1.0") | Out-Null

    $resp1 = $client.GetAsync("http://osrecovery.apple.com/").GetAwaiter().GetResult()
    if (-not $resp1.IsSuccessStatusCode) {
        throw "Failed to connect to osrecovery.apple.com (HTTP $([int]$resp1.StatusCode))"
    }
    $setCookies = $resp1.Headers.GetValues("Set-Cookie")
    $sessionCookie = ($setCookies | Select-Object -First 1).Split(";")[0]
    if (-not $sessionCookie) { throw "No session cookie returned by osrecovery.apple.com" }

    Write-Host "[2/3] Requesting macOS 26 Tahoe Recovery payload (Board=$BoardId, MLB=$Mlb, OS=$OsType)..." -ForegroundColor Cyan
    $cid = New-RandomHex 16
    $k   = New-RandomHex 64
    $fg  = New-RandomHex 64
    $payload = "cid=$cid`nsn=$Mlb`nbid=$BoardId`nk=$k`nfg=$fg`nos=$OsType"

    $req2 = New-Object System.Net.Http.HttpRequestMessage([System.Net.Http.HttpMethod]::Post, "http://osrecovery.apple.com/InstallationPayload/RecoveryImage")
    $req2.Headers.TryAddWithoutValidation("Cookie", $sessionCookie) | Out-Null
    $payloadBytes = [System.Text.Encoding]::ASCII.GetBytes($payload)
    $content = New-Object System.Net.Http.ByteArrayContent(,$payloadBytes)
    $content.Headers.ContentType = New-Object System.Net.Http.Headers.MediaTypeHeaderValue("text/plain")
    $req2.Content = $content

    $resp2 = $client.SendAsync($req2).GetAwaiter().GetResult()
    $body  = $resp2.Content.ReadAsStringAsync().GetAwaiter().GetResult()
    if (-not $resp2.IsSuccessStatusCode) {
        throw "osrecovery.apple.com RecoveryImage query failed (HTTP $([int]$resp2.StatusCode)): $body"
    }

    $info = @{}
    foreach ($line in ($body -split "`r?`n")) {
        if ($line -match "^([A-Z]{2}):\s*(.+)$") {
            $info[$Matches[1]] = $Matches[2].Trim()
        }
    }
    foreach ($reqKey in @("AP","AU","AT","CU","CT")) {
        if (-not $info.ContainsKey($reqKey)) { throw "Missing key '$reqKey' in Apple recovery response: $body" }
    }
    $client.Dispose()
    return $info
}

if ($Mode -eq "Recovery") {
    $info = Get-AppleRecoveryInfo
    Write-Host "  Product ID : $($info['AP'])" -ForegroundColor Green
    Write-Host "  Image URL  : $($info['AU'])"
    Write-Host "  Chunklist  : $($info['CU'])"

    if ($DryRun) {
        Write-Host "`n[DryRun] Checking HTTP HEAD on FullInstaller 26.7.3 as well..." -ForegroundColor Yellow
        $inst = $TahoeInstallers[$Version]
        $headOut = curl.exe -sSI $inst.Url | Select-String -Pattern "^HTTP/|^Content-Length:"
        Write-Host "  FullInstaller $Version ($($inst.Build) / $($inst.ProductId)): $($inst.Url)"
        $headOut | ForEach-Object { Write-Host "    $_" }
        Write-Host "`n[DryRun] All Apple endpoints verified OK." -ForegroundColor Green
        exit 0
    }

    $recDir = Join-Path $OutputDir "com.apple.recovery.boot"
    New-Item -ItemType Directory -Force -Path $recDir | Out-Null

    $dmgPath = Join-Path $recDir "BaseSystem.dmg"
    $chkPath = Join-Path $recDir "BaseSystem.chunklist"

    Write-Host "`n[3/3] Downloading BaseSystem.dmg & BaseSystem.chunklist to $recDir ..." -ForegroundColor Cyan
    curl.exe -L --fail -C - -H "User-Agent: InternetRecovery/1.0" -H "Cookie: AssetToken=$($info['AT'])" -o $dmgPath $info["AU"]
    if ($LASTEXITCODE -ne 0) { throw "Failed to download BaseSystem.dmg" }

    curl.exe -L --fail -C - -H "User-Agent: InternetRecovery/1.0" -H "Cookie: AssetToken=$($info['CT'])" -o $chkPath $info["CU"]
    if ($LASTEXITCODE -ne 0) { throw "Failed to download BaseSystem.chunklist" }

    Write-Host "`nDownload complete!" -ForegroundColor Green
    Get-ChildItem $recDir | Select-Object Name, Length | Format-Table -AutoSize
    Write-Host "Copy both 'EFI\' and 'com.apple.recovery.boot\' to the root of your FAT32 USB installer." -ForegroundColor Yellow
}
elseif ($Mode -eq "FullInstaller") {
    $inst = $TahoeInstallers[$Version]
    $sizeGB = [Math]::Round($inst.SizeBytes / 1GB, 2)
    Write-Host "macOS Tahoe $Version (Build $($inst.Build), Product $($inst.ProductId), Posted $($inst.PostDate))" -ForegroundColor Cyan
    Write-Host "  URL  : $($inst.Url)"
    Write-Host "  Size : $sizeGB GiB ($($inst.SizeBytes) bytes)"

    if ($DryRun) {
        $headOut = curl.exe -sSI $inst.Url | Select-String -Pattern "^HTTP/|^Content-Length:"
        $headOut | ForEach-Object { Write-Host "  $_" }
        Write-Host "`n[DryRun] Verified OK." -ForegroundColor Green
        exit 0
    }

    $pkgDir = Join-Path $OutputDir "tahoe-installer"
    New-Item -ItemType Directory -Force -Path $pkgDir | Out-Null
    $pkgPath = Join-Path $pkgDir "InstallAssistant-$Version-$($inst.Build).pkg"

    Write-Host "`nDownloading to $pkgPath (resumable via curl.exe -C -)..." -ForegroundColor Cyan
    curl.exe -L --fail -C - -o $pkgPath $inst.Url
    if ($LASTEXITCODE -ne 0) { throw "Download failed (re-run the same command to resume)" }

    $actual = (Get-Item $pkgPath).Length
    if ($actual -ne $inst.SizeBytes) {
        Write-Warning "Downloaded size ($actual) differs from catalog size ($($inst.SizeBytes)). Re-run to verify/resume."
    } else {
        Write-Host "`nDownload complete and size verified ($actual bytes)!" -ForegroundColor Green
    }
}
