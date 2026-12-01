param(
    [string]$Port = "",
    [int]$Baud = 115200
)

# Serial monitor for the CH340 USB-TTL adapter.
# Usage:  .\serial.bat          (auto-detects the CH340 COM port)
#         .\serial.bat COM6     (explicit port)

$ErrorActionPreference = "Stop"

if (-not $Port) {
    $dev = Get-CimInstance Win32_PnPEntity -ErrorAction SilentlyContinue |
           Where-Object { $_.Name -match "CH340 \(COM(\d+)\)" } |
           Select-Object -First 1
    if (-not $dev) {
        Write-Host "No CH340 serial adapter found. Plug it in, or pass the port: .\serial.bat COM6" -ForegroundColor Red
        exit 1
    }
    if ($dev.Name -match "\((COM\d+)\)") {
        $Port = $Matches[1]
    }
}

Write-Host "Listening on $Port @ $Baud (Ctrl+C to quit) ..." -ForegroundColor Cyan
Write-Host "--------------------------------------------------------"

$sp = New-Object System.IO.Ports.SerialPort($Port, $Baud, "None", 8, "One")
$sp.ReadTimeout = 500
$sp.Open()

try {
    while ($true) {
        $data = $sp.ReadExisting()
        if ($data.Length -gt 0) {
            Write-Host -NoNewline $data
        }
        Start-Sleep -Milliseconds 30
    }
}
finally {
    $sp.Close()
    Write-Host ""
    Write-Host "closed." -ForegroundColor Cyan
}
