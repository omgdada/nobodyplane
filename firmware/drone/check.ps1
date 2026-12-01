# Quick ST-Link / target check. Prints a diagnosis instead of raw tool output.
# Usage:  .\check.bat

$ErrorActionPreference = "Continue"
$cli = Get-ChildItem "$env:SystemDrive\ST" -Recurse -Filter STM32_Programmer_CLI.exe -ErrorAction SilentlyContinue |
       Select-Object -First 1

if (-not $cli) {
    Write-Host "STM32_Programmer_CLI.exe not found (comes with STM32CubeIDE)." -ForegroundColor Red
    exit 1
}

Write-Host "=== 1. looking for ST-Link probes ===" -ForegroundColor Cyan
$list = & $cli.FullName -l 2>&1
$probe = ($list | Select-String -Pattern "ST-LINK SN") -join " "
if ($probe) {
    Write-Host "  FOUND: $($probe.Trim())" -ForegroundColor Green
} else {
    Write-Host "  no probe found." -ForegroundColor Red
    Write-Host "  -> check the USB cable and that the ST-Link LED is on."
    exit 1
}

Write-Host ""
Write-Host "=== 2. trying to reach the STM32 over SWD ===" -ForegroundColor Cyan
$out = & $cli.FullName -c port=SWD freq=4000 2>&1
$voltage = ($out | Select-String -Pattern "Voltage") -join " "
$err = ($out | Select-String -Pattern "^Error|No STM32 target") -join " "

if ($voltage) { Write-Host "  $($voltage.Trim())" }

if ($err) {
    Write-Host "  CANNOT reach the STM32." -ForegroundColor Red
    Write-Host ""
    Write-Host "  Checklist:" -ForegroundColor Yellow
    Write-Host "  1) SWD wires must go to J1 pin 3 (STM_SWCLK) and pin 4 (STM_SWIO)."
    Write-Host "     Pins 5/6 are the nRF51822 debug port -- wrong chip, same error."
    Write-Host "  2) Swap DIO/CLK once and retry (most common mistake)."
    Write-Host "  3) J1 pin 1 = VCC, pin 2 = GND. Board must be powered."
    Write-Host "  4) Some boards need 'connect under reset': try  -c port=SWD mode=UR"
    exit 1
}

Write-Host "  TARGET OK -- run .\flash.bat now." -ForegroundColor Green
