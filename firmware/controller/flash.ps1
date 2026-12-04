# Flash the HANDSET board (STM32F103C8T6) over SWD (ST-Link on header J1).
# Usage:  .\flash.ps1              (uses the handset ST-Link by default)
#         .\flash.ps1 -Sn <serial> (override)
#
# IMPORTANT: pin the probe serial -- with two ST-Links plugged in the CLI picks
# one arbitrarily (2026-12-04: drone image ended up on the handset, debug-log #61).
# Also: mode=normal, not mode=UR -- the F103C8 needs a real NRST release.

param([string]$Sn = "B55B5A1A00000000AEA0E701")

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$hex = Join-Path $root "build\controller.hex"

if (-not (Test-Path $hex)) {
    Write-Host "Missing $hex -- run .\build.ps1 first." -ForegroundColor Red
    exit 1
}

$cli = Get-ChildItem "$env:SystemDrive\ST" -Recurse -Filter STM32_Programmer_CLI.exe -ErrorAction SilentlyContinue |
       Select-Object -First 1

if (-not $cli) {
    Write-Host "Cannot find STM32_Programmer_CLI.exe (bundled with STM32CubeIDE)." -ForegroundColor Red
    exit 1
}

Write-Host "Flashing HANDSET (expect 64 KB) via ST-Link $Sn" -ForegroundColor Cyan
& $cli.FullName -c port=SWD sn=$Sn mode=normal -w $hex -v -rst
exit $LASTEXITCODE
