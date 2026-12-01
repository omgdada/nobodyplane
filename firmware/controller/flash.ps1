# Flash the controller board over SWD (ST-Link on header J1).
# Usage:  .\flash.ps1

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

& $cli.FullName -c port=SWD mode=UR freq=4000 -w $hex -v -rst
exit $LASTEXITCODE
