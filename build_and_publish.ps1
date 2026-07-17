$ErrorActionPreference = "Stop"

$projectRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$envName = "esp32-c3-devkitc-02"

# Deployment targets live in publish.config.local.ps1 (gitignored).
# Copy publish.config.example.ps1 to publish.config.local.ps1 and fill in your values.
$configFile = Join-Path $projectRoot "publish.config.local.ps1"
if (-not (Test-Path $configFile)) {
    throw "publish.config.local.ps1 not found. Copy publish.config.example.ps1 to publish.config.local.ps1 and fill in your server details."
}
. $configFile
if (-not $DestShare -or -not $OtaBaseUrl) {
    throw "publish.config.local.ps1 must set `$DestShare and `$OtaBaseUrl"
}

# DEVICE_NAME lives in platformio.ini (build_flags = -DDEVICE_NAME=\"...\") and
# determines the published filenames the device polls for OTA.
$pioIni = Join-Path $projectRoot "platformio.ini"
$iniContent = Get-Content -Path $pioIni -Raw
$dnMatch = [regex]::Match($iniContent, '-DDEVICE_NAME=\\?"([^"\\]+)')
if (-not $dnMatch.Success) {
    throw "DEVICE_NAME not found in platformio.ini build_flags"
}
$deviceName = $dnMatch.Groups[1].Value

$firmwareOut = Join-Path $projectRoot (".pio\build\{0}\firmware.bin" -f $envName)
$destShare = $DestShare
$destBin = Join-Path $destShare ("{0}.bin" -f $deviceName)
$destVersion = Join-Path $destShare ("{0}.version" -f $deviceName)
$mainFile = Join-Path $projectRoot "src\main.c"

if (-not (Test-Path $mainFile)) {
    throw "main.c not found at $mainFile"
}

# Prefer the single source-of-truth file; fall back to parsing main.c for compatibility
$versionFile = Join-Path $projectRoot "include\version.h"
if (Test-Path $versionFile) {
    $vf = Get-Content -Path $versionFile -Raw
    $vm = [regex]::Match($vf, '^\s*#define\s+CURRENT_VERSION\s+"([^"]+)"', 'Multiline')
    if ($vm.Success) { $version = $vm.Groups[1].Value } else { throw "include/version.h found but CURRENT_VERSION malformed" }
} else {
    $mainContent = Get-Content -Path $mainFile -Raw
    $versionMatch = [regex]::Match($mainContent, '^\s*#define\s+CURRENT_VERSION\s+"([^"]+)"', "Multiline")
    if (-not $versionMatch.Success) {
        throw "CURRENT_VERSION not found in $mainFile or include/version.h"
    }
    $version = $versionMatch.Groups[1].Value
}

# The device builds its URLs as <OTA_BASE_URL>/<DEVICE_NAME>.version/.bin (see include/secrets.h)
$versionUrl = "{0}/{1}.version" -f $OtaBaseUrl, $deviceName
$firmwareUrl = "{0}/{1}.bin" -f $OtaBaseUrl, $deviceName

Push-Location $projectRoot
try {
    $cmdFound = $false
    $pioCmd = Get-Command pio -ErrorAction SilentlyContinue
    if ($pioCmd) {
        $cmdFound = $true; $exe = 'pio'
    } else {
        $platformioCmd = Get-Command platformio -ErrorAction SilentlyContinue
        if ($platformioCmd) { $cmdFound = $true; $exe = 'platformio' }
        else {
            $pioFallback = "C:\projects\platformIO\penv\Scripts\platformio.exe"
            if (Test-Path $pioFallback) { $cmdFound = $true; $exe = $pioFallback }
        }
    }

    if (-not $cmdFound) {
        throw "PlatformIO CLI not found. Set PATH or update pioFallback."
    }

    Write-Host "Running: $exe run -e $envName"
    & $exe run -e $envName
    if ($LASTEXITCODE -ne 0) {
        throw "Build failed (exit code $LASTEXITCODE). Aborting publish. Fix compilation errors and retry."
    }
} finally {
    Pop-Location
}

if (-not (Test-Path $firmwareOut)) {
    throw "Firmware output not found at $firmwareOut"
}

if (-not (Test-Path $destShare)) {
    throw "Destination share not accessible: $destShare"
}

Copy-Item -Path $firmwareOut -Destination $destBin -Force
Set-Content -Path $destVersion -Value $version -NoNewline

Write-Host "Published $destBin with version $version"

# --- verification steps ---
Write-Host "Verifying $versionUrl ..."
try {
    $resp = Invoke-WebRequest -Uri $versionUrl -UseBasicParsing -TimeoutSec 5 -ErrorAction Stop
    if ($resp.Content -is [byte[]]) { $body = [System.Text.Encoding]::UTF8.GetString($resp.Content).Trim() } else { $body = $resp.Content.ToString().Trim() }
    if ($body -ne $version) {
        throw "Version file on HTTP endpoint does not match ('$body') != ('$version')"
    }
    Write-Host "Version file OK (HTTP) -> $body"
} catch {
    Write-Warning "HTTP version check failed: $($_.Exception.Message)"
}

# verify the built firmware contains the version string (binary-safe search)
try {
    $bytes = [System.IO.File]::ReadAllBytes($firmwareOut)
    $pattern = [System.Text.Encoding]::ASCII.GetBytes($version)
    $found = $false
    for ($i = 0; $i -le $bytes.Length - $pattern.Length; $i++) {
        $match = $true
        for ($j = 0; $j -lt $pattern.Length; $j++) {
            if ($bytes[$i + $j] -ne $pattern[$j]) { $match = $false; break }
        }
        if ($match) { $found = $true; break }
    }
    if ($found) {
        Write-Host "Built firmware contains version string '$version' (binary search)"
    } else {
        throw "Built firmware does not contain version string '$version'; refusing to publish until versions match"
    }
} catch {
    throw "Version-embedding verification failed: $($_.Exception.Message)"
}

# Verify the copy on the SMB share is a valid firmware (first byte of ESP image should be 0xE9)
$firstByte = $null
try {
    $bytes = [System.IO.File]::ReadAllBytes($destBin)
    if ($bytes.Length -gt 0) { $firstByte = $bytes[0] }
} catch {
    Write-Warning "Failed to read ${destBin}: $($_.Exception.Message)"
}
if ($firstByte -ne $null -and $firstByte -eq 0xE9) {
    Write-Host "Firmware file on share appears valid (magic 0xE9)"
} else {
    $hex = if ($firstByte -ne $null) { '{0:X2}' -f $firstByte } else { 'none' }
    Write-Warning "Firmware file on share does not look like a valid ESP image (first byte: 0x$hex)"
}

Write-Host "Checking HTTP availability of firmware URL: $firmwareUrl"
try {
    $head = Invoke-WebRequest -Uri $firmwareUrl -Method Head -UseBasicParsing -TimeoutSec 5 -ErrorAction Stop
    if ($head.StatusCode -ne 200) { Write-Warning "Firmware HTTP HEAD returned $($head.StatusCode)" }
    if ($head.Headers['Content-Type'] -and $head.Headers['Content-Type'] -like 'text/*') {
        Write-Warning "Firmware URL returned Content-Type=$($head.Headers['Content-Type']) (looks like HTML)"
    } else {
        Write-Host "Firmware HTTP HEAD OK (Content-Length=$($head.Headers['Content-Length']))"
    }
} catch {
    Write-Warning "HTTP firmware check failed: $($_.Exception.Message)"
}

Write-Host "Done. If device still reports old version, reboot the device (or power-cycle) to trigger an immediate version check."
