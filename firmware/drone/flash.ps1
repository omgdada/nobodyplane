# Flash the DRONE board (STM32F411CE) over SWD (ST-Link on header J1).
# Usage:  .\flash.ps1              (uses the drone ST-Link by default)
#         .\flash.ps1 -Sn <serial> (override)
#
# IMPORTANT: pin the probe serial. With two ST-Links plugged in, the CLI picks
# one arbitrarily -- on 2026-12-04 it flashed the drone image onto the HANDSET
# (64 KB) and nothing complained. See debug-log #61.

param([string]$Sn = "52FF70067572554905300867")

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$hex = Join-Path $root "build\drone.hex"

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

Write-Host "Flashing DRONE (expect 512 KB) via ST-Link $Sn" -ForegroundColor Cyan
& $cli.FullName -c port=SWD sn=$Sn mode=UR freq=4000 -w $hex -v -rst
exit $LASTEXITCODE
