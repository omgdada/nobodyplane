# 连续尝试连接 60 秒，专门用来做"按压/摇晃接线"测试。
# 用法：双击 wiggle.bat，然后在它运行期间轻轻按压 J1 端子。
# 只要某一次连上了，就说明是接触不良（虚焊/端子松），不是芯片的问题。

$ErrorActionPreference = "Continue"
$cli = Get-ChildItem "$env:SystemDrive\ST" -Recurse -Filter STM32_Programmer_CLI.exe -ErrorAction SilentlyContinue |
       Select-Object -First 1

if (-not $cli) {
    Write-Host "STM32_Programmer_CLI.exe not found." -ForegroundColor Red
    exit 1
}

Write-Host "Trying to connect for 60 seconds. Press / wiggle the J1 connector now." -ForegroundColor Cyan
Write-Host ""

$ok = $false
$deadline = (Get-Date).AddSeconds(60)
$i = 0

while ((Get-Date) -lt $deadline) {
    $i++
    $out = & $cli.FullName -c port=SWD freq=4000 2>&1
    if ($out -match "Device ID") {
        Write-Host ("[try {0}] CONNECTED: {1}" -f $i, (($out | Select-String "Device ID|Device name") -join " | ")) -ForegroundColor Green
        $ok = $true
        break
    }
    Write-Host ("[try {0}] no target" -f $i)
}

Write-Host ""
if ($ok) {
    Write-Host "=> Contact problem confirmed. Reseat or resolder J1 pins 3/4." -ForegroundColor Yellow
} else {
    Write-Host "=> Never connected in 60 s. This is NOT a loose-wire symptom." -ForegroundColor Yellow
    Write-Host "   Next: measure VCAP1 (U6 pin 22) -> expect about 1.2V, and NRST (pin 7) -> expect 3.3V."
}
