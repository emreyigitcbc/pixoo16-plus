param(
    [string]$Port = "COM8",
    [int]$BaudRate = 230400,
    [int]$DurationSec = 45,
    [string]$OutPrefix = "d:\Workspaces\ANTIGRAVITY_WORKSPACE\pixoo16-firmware\logs\com8_capture"
)

$dir = Split-Path -Parent $OutPrefix
New-Item -ItemType Directory -Force -Path $dir | Out-Null

$ts = Get-Date -Format "yyyyMMdd_HHmmss"
$binPath = "${OutPrefix}_${BaudRate}_${ts}.bin"
$txtPath = "${OutPrefix}_${BaudRate}_${ts}.txt"

$sp = New-Object System.IO.Ports.SerialPort $Port, $BaudRate, "None", 8, "One"
$sp.ReadBufferSize = 65536
$sp.ReadTimeout = 200
$sp.Open()

Write-Output "LISTENING on $Port @ $BaudRate baud for ${DurationSec}s -> $binPath"
$fs = [System.IO.File]::Create($binPath)
$buf = New-Object byte[] 4096
$total = 0
$sw = [System.Diagnostics.Stopwatch]::StartNew()

try {
    while ($sw.Elapsed.TotalSeconds -lt $DurationSec) {
        if ($sp.BytesToRead -gt 0) {
            $n = $sp.Read($buf, 0, [Math]::Min($buf.Length, $sp.BytesToRead))
            if ($n -gt 0) {
                $fs.Write($buf, 0, $n)
                $total += $n
            }
        } else {
            Start-Sleep -Milliseconds 10
        }
    }
} finally {
    $fs.Flush()
    $fs.Close()
    $sp.Close()
}

Write-Output "DONE: Captured $total bytes -> $binPath"
if ($total -gt 0) {
    $all = [System.IO.File]::ReadAllBytes($binPath)
    $previewLen = [Math]::Min($all.Length, 512)
    $hex = [BitConverter]::ToString($all[0..($previewLen-1)])
    $ascii = -join ($all[0..($previewLen-1)] | ForEach-Object { if ($_ -ge 32 -and $_ -le 126) { [char]$_ } elseif ($_ -eq 10) { "`n" } elseif ($_ -eq 13) { "" } else { "." } })
    "=== HEX (first $previewLen B) ===`n$hex`n`n=== ASCII (first $previewLen B) ===`n$ascii" | Set-Content -Path $txtPath -Encoding UTF8
    Write-Output "=== ASCII preview ==="
    Write-Output $ascii
    Write-Output "=== HEX preview (first 128 B) ==="
    Write-Output ([BitConverter]::ToString($all[0..([Math]::Min($all.Length,128)-1)]))
}
