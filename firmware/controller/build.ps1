# Build the controller firmware (STM32F103C8T6).
# Uses the arm-none-eabi-gcc + make that ship with STM32CubeIDE, so nothing extra to install.
# Usage:  .\build.ps1          or   .\build.ps1 clean

$ErrorActionPreference = "Continue"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

$gcc = Get-ChildItem "$env:SystemDrive\ST" -Recurse -Filter arm-none-eabi-gcc.exe -ErrorAction SilentlyContinue |
       Select-Object -First 1
$make = Get-ChildItem "$env:SystemDrive\ST" -Recurse -Filter make.exe -ErrorAction SilentlyContinue |
        Select-Object -First 1

if (-not $gcc -or -not $make) {
    Write-Host "Cannot find the compiler / make bundled with STM32CubeIDE." -ForegroundColor Red
    Write-Host "Expected under C:\ST\STM32CubeIDE_*  (or put arm-none-eabi-gcc on PATH manually)."
    exit 1
}

$env:PATH = "$($gcc.DirectoryName);$($make.DirectoryName);$env:PATH"

Push-Location $root
try {
    if ($args.Count -gt 0) { make $args } else { make }
    $code = $LASTEXITCODE
} finally {
    Pop-Location
}

if ($code -eq 0) {
    Write-Host ""
    Write-Host "OK -> build\controller.elf / .hex / .bin" -ForegroundColor Green
}
exit $code
