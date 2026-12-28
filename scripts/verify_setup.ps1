param(
    [string]$Tag = "v2.0.1",
    [string]$Repo = "gabrielsamraj644-cpu/LiteShell"
)

$ErrorActionPreference = 'Stop'
$tmp = Join-Path $env:TEMP "LiteShell-verify-$Tag"
if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
New-Item -ItemType Directory -Path $tmp | Out-Null

function Get-UninstallEntry {
    $roots = @(
        'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*'
    )
    Get-ItemProperty -Path $roots -ErrorAction SilentlyContinue |
        Where-Object { $_.DisplayName -like '*LiteShell*' } |
        Select-Object -First 1
}

function Find-StartMenuShortcut {
    $dirs = @(
        (Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'),
        (Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs')
    )
    foreach ($d in $dirs) {
        if (Test-Path $d) {
            $hit = Get-ChildItem -Path $d -Recurse -Filter '*LiteShell*.lnk' -ErrorAction SilentlyContinue |
                Select-Object -First 1
            if ($hit) { return $hit.FullName }
        }
    }
    return $null
}

try {
    Write-Host "[1/6] Downloading $Tag assets from $Repo..."
    gh release download $Tag -R $Repo --dir $tmp --clobber | Out-Null

    Write-Host "[2/6] Verifying SHA-256 checksums against SHA256SUMS.txt..."
    $sums = Get-Content (Join-Path $tmp 'SHA256SUMS.txt')
    foreach ($file in @("LiteShell-$Tag-Setup.exe", "LiteShell-$Tag-win64.zip")) {
        $line = $sums | Where-Object { $_ -match [regex]::Escape($file) } | Select-Object -First 1
        if (-not $line) { throw "Missing checksum entry for $file in SHA256SUMS.txt" }
        $expected = ($line.Trim() -split '\s+')[0].TrimStart('*').ToLowerInvariant()
        $actual = (Get-FileHash (Join-Path $tmp $file) -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($actual -ne $expected) {
            throw "SHA-256 mismatch for $file`nExpected: $expected`nActual:   $actual"
        }
        Write-Host "  OK  $file ($($actual.Substring(0,12))...)"
    }

    if (Get-Process -Name LiteShell -ErrorAction SilentlyContinue) {
        throw "Close any running LiteShell instance before running install/uninstall verification."
    }

    Write-Host "[3/6] Running silent install..."
    $setup = Join-Path $tmp "LiteShell-$Tag-Setup.exe"
    $inst = Start-Process -FilePath $setup -ArgumentList '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART','/SP-' -Wait -PassThru
    if ($inst.ExitCode -ne 0) { throw "Installer exited with code $($inst.ExitCode)" }

    $entry = Get-UninstallEntry
    if (-not $entry) { throw "LiteShell uninstall entry not found in registry after install." }

    $installDir = if ($entry.InstallLocation) {
        $entry.InstallLocation.TrimEnd('\')
    } else {
        @("$env:LOCALAPPDATA\Programs\LiteShell", "$env:ProgramFiles\LiteShell") |
            Where-Object { Test-Path (Join-Path $_ 'LiteShell.exe') } |
            Select-Object -First 1
    }
    $exePath = Join-Path $installDir 'LiteShell.exe'
    if (-not (Test-Path $exePath)) { throw "Installed exe not found at $exePath" }

    $lnk = Find-StartMenuShortcut
    Write-Host "  Installed: $exePath"
    Write-Host "  Shortcut:  $(if ($lnk) { $lnk } else { 'None found (check Inno [Icons])' })"

    Write-Host "[4/6] Launching installed LiteShell.exe and sampling idle footprint..."
    $proc = Start-Process -FilePath $exePath -PassThru
    Start-Sleep -Seconds 3
    $proc.Refresh()
    if ($proc.HasExited) { throw "LiteShell exited unexpectedly (code $($proc.ExitCode))" }

    $wsMB = [math]::Round($proc.WorkingSet64 / 1MB, 1)
    $privMB = [math]::Round($proc.PrivateMemorySize64 / 1MB, 1)
    $hasMfplat = ($proc.Modules.ModuleName -contains 'mfplat.dll')
    Write-Host "  Idle main: WS ${wsMB} MB | Private ${privMB} MB | Threads $($proc.Threads.Count) | mfplat.dll: $hasMfplat"
    if ($hasMfplat) { throw "Unexpected mfplat.dll loaded in idle main process!" }

    Write-Host "[5/6] Stopping LiteShell and running silent uninstall..."
    Get-Process -Name LiteShell -ErrorAction SilentlyContinue | Stop-Process -Force
    Start-Sleep -Milliseconds 600

    $uninstExe = ($entry.UninstallString -replace '"', '').Trim()
    if (-not (Test-Path $uninstExe)) { throw "Uninstaller not found at $uninstExe" }
    $uninst = Start-Process -FilePath $uninstExe -ArgumentList '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART' -Wait -PassThru
    if ($uninst.ExitCode -ne 0) { throw "Uninstaller exited with code $($uninst.ExitCode)" }
    Start-Sleep -Seconds 2

    Write-Host "[6/6] Verifying clean removal..."
    if (Get-UninstallEntry) { throw "Uninstall registry entry still present." }
    if (Test-Path $exePath) { throw "LiteShell.exe still exists at $exePath." }
    if (Find-StartMenuShortcut) { throw "Start Menu shortcut still exists after uninstall." }
    if (Get-Process -Name LiteShell -ErrorAction SilentlyContinue) { throw "LiteShell process still running." }

    Write-Host "PASS: $Tag Setup.exe checksum, install, idle check, and clean uninstall all verified." -ForegroundColor Green
}
finally {
    if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue }
}
