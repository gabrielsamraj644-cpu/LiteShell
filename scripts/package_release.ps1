param(
    [string]$Version = "1.3.1",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root

try {
    if (-not $SkipBuild) {
        & cmd.exe /c build.bat
        if ($LASTEXITCODE -ne 0) {
            throw "build.bat failed with exit code $LASTEXITCODE"
        }
    }

    $exePath = Join-Path $root "build\Release\LiteShell.exe"
    if (-not (Test-Path $exePath)) {
        throw "Missing compiled binary: $exePath"
    }

    $distDir = Join-Path $root "dist"
    if (-not (Test-Path $distDir)) { New-Item -ItemType Directory -Path $distDir | Out-Null }

    $stageDir = Join-Path $distDir "stage-$Version"
    if (Test-Path $stageDir) { Remove-Item -Recurse -Force $stageDir }
    New-Item -ItemType Directory -Path $stageDir | Out-Null

    Copy-Item $exePath (Join-Path $stageDir "LiteShell.exe")
    if (Test-Path (Join-Path $root "README.md")) {
        Copy-Item (Join-Path $root "README.md") (Join-Path $stageDir "README.md")
    }
    if (Test-Path (Join-Path $root "LICENSE")) {
        Copy-Item (Join-Path $root "LICENSE") (Join-Path $stageDir "LICENSE")
    }

    $zipName = "LiteShell-v$Version-win64.zip"
    $zipPath = Join-Path $distDir $zipName
    if (Test-Path $zipPath) { Remove-Item -Force $zipPath }

    Compress-Archive -Path (Join-Path $stageDir "*") -DestinationPath $zipPath -Force
    Remove-Item -Recurse -Force $stageDir

    $exeHash = (Get-FileHash -Path $exePath -Algorithm SHA256).Hash.ToLowerInvariant()
    $zipHash = (Get-FileHash -Path $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()

    $sumsPath = Join-Path $distDir "SHA256SUMS.txt"
    @(
        "$zipHash  $zipName"
        "$exeHash  LiteShell.exe"
    ) | Set-Content -Path $sumsPath -Encoding ASCII

    $zipSizeKB = [Math]::Round((Get-Item $zipPath).Length / 1KB, 1)
    Write-Host "[LiteShell] Packaged $zipPath ($zipSizeKB KB)"
    Write-Host "[LiteShell] SHA-256 ($zipName): $zipHash"
} finally {
    Pop-Location
}
