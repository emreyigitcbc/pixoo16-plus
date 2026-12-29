param(
    [switch]$Flash,
    [switch]$Dump,
    [string]$WriteFile = "",
    [uint32]$Offset = 0x020000,
    [string]$Port = "COM9"
)

$ErrorActionPreference = "Stop"
$env:Path = [System.Environment]::GetEnvironmentVariable("Path","Machine") + ";" + [System.Environment]::GetEnvironmentVariable("Path","User")

$Root  = Split-Path -Parent $MyInvocation.MyCommand.Path
$Build = Join-Path $Root "build"
New-Item -ItemType Directory -Force -Path $Build | Out-Null

$Elf = Join-Path $Build "tiva_spi_dumper.elf"
$Bin = Join-Path $Build "tiva_spi_dumper.bin"

function Read-LineByteWise($sp) {
    $bytes = New-Object System.Collections.Generic.List[byte]
    while ($true) {
        $b = $sp.ReadByte()
        if ($b -eq 10) { break }
        if ($b -ne 13) { $bytes.Add([byte]$b) }
    }
    return [System.Text.Encoding]::ASCII.GetString($bytes.ToArray())
}

Push-Location $Root
try {
    & arm-none-eabi-gcc -mcpu=cortex-m4 -mthumb -std=c99 -Os -Wall -Wextra -Werror `
        -nostdlib -T tm4c123gxl.ld main.c -o $Elf
    if ($LASTEXITCODE -ne 0) { throw "Compile failed" }

    & arm-none-eabi-objcopy -O binary $Elf $Bin
    if ($LASTEXITCODE -ne 0) { throw "objcopy failed" }

    & arm-none-eabi-size $Elf

    if ($Flash) {
        & openocd -f board/ti_ek-tm4c123gxl.cfg -c "program build/tiva_spi_dumper.bin 0x00000000 verify reset exit"
        if ($LASTEXITCODE -ne 0) { throw "OpenOCD flash failed" }
    }

    if ($Dump) {
        $OutFile = "d:\Workspaces\ANTIGRAVITY_WORKSPACE\pixoo16-firmware\backup\ak1052_25q32esig_4mb.bin"
        $sp = New-Object System.IO.Ports.SerialPort $Port, 460800, "None", 8, "One"
        $sp.ReadBufferSize = 1048576
        $sp.ReadTimeout = 5000
        $sp.Open()
        try {
            Start-Sleep -Milliseconds 300
            $null = $sp.ReadExisting()
            $sp.Write("I")
            Write-Output ("Chip check: " + (Read-LineByteWise $sp))

            $sp.Write("D")
            Write-Output ("Header: " + (Read-LineByteWise $sp))
            $expected = 4194304
            $fs = [System.IO.File]::Create($OutFile)
            $buf = New-Object byte[] 16384
            $got = 0
            $sw = [System.Diagnostics.Stopwatch]::StartNew()
            while ($got -lt $expected) {
                $want = [Math]::Min($buf.Length, $expected - $got)
                $n = $sp.Read($buf, 0, $want)
                $fs.Write($buf, 0, $n)
                $got += $n
                if (($got % 524288) -lt $n) {
                    Write-Output ("Progress: {0:N0} / {1:N0} bytes ({2:N1} s)" -f $got, $expected, $sw.Elapsed.TotalSeconds)
                }
            }
            $fs.Flush(); $fs.Close()
            Write-Output ("DONE: Saved {0:N0} bytes in {1:N1}s -> {2}" -f $got, $sw.Elapsed.TotalSeconds, $OutFile)
            Write-Output ("SHA256: " + (Get-FileHash $OutFile -Algorithm SHA256).Hash)
        } finally { $sp.Close() }
    }

    if ($WriteFile -ne "") {
        $data = [System.IO.File]::ReadAllBytes($WriteFile)
        if (($Offset % 4096) -ne 0) { throw "Offset must be 4 KB aligned" }
        if (($data.Length % 256) -ne 0) { throw "File length must be multiple of 256 bytes" }

        # Host-side double guard (mirrors Tiva C firmware guard)
        $end = $Offset + $data.Length
        if ($Offset -lt 0x008000 -and $end -gt 0x000000) { throw "REFUSED: Boot A (0x000000..0x007FFF) is protected!" }
        if ($Offset -lt 0x160000 -and $end -gt 0x140000) { throw "REFUSED: PFILE (0x140000..0x15FFFF) is protected!" }

        $sp = New-Object System.IO.Ports.SerialPort $Port, 460800, "None", 8, "One"
        $sp.ReadTimeout = 5000
        $sp.WriteTimeout = 5000
        $sp.Open()
        try {
            Start-Sleep -Milliseconds 300
            $null = $sp.ReadExisting()
            $sp.Write("I")
            $id = Read-LineByteWise $sp
            Write-Output "Chip check: $id"
            if ($id -notmatch "C84016") { throw "Unexpected JEDEC ID: $id" }

            $sectors = [Math]::Ceiling($data.Length / 4096.0)
            Write-Output ("Erasing {0} sectors (4 KB) starting at 0x{1:X6}..." -f $sectors, $Offset)
            for ($s = 0; $s -lt $sectors; $s++) {
                $addr = $Offset + ($s * 4096)
                $hdr = [byte[]]@([byte][char]'E') + [BitConverter]::GetBytes([uint32]$addr)
                $sp.Write($hdr, 0, 5)
                $resp = Read-LineByteWise $sp
                if ($resp -ne "OK") { throw "Erase failed at 0x$($addr.ToString('X6')): $resp" }
            }

            $pages = $data.Length / 256
            Write-Output ("Programming & verifying {0} pages (256 B)..." -f $pages)
            $sw = [System.Diagnostics.Stopwatch]::StartNew()
            for ($p = 0; $p -lt $pages; $p++) {
                $addr = $Offset + ($p * 256)
                $pkt = New-Object byte[] (5 + 256)
                $pkt[0] = [byte][char]'W'
                [Array]::Copy([BitConverter]::GetBytes([uint32]$addr), 0, $pkt, 1, 4)
                [Array]::Copy($data, $p * 256, $pkt, 5, 256)
                $sp.Write($pkt, 0, $pkt.Length)
                $resp = Read-LineByteWise $sp
                if ($resp -ne "OK") { throw "Write/verify failed at 0x$($addr.ToString('X6')): $resp" }
                if ((($p + 1) % 256) -eq 0) {
                    Write-Output ("Progress: {0}/{1} pages ({2:N1} s)" -f ($p + 1), $pages, $sw.Elapsed.TotalSeconds)
                }
            }
            Write-Output ("DONE: Programmed & verified {0:N0} bytes in {1:N1}s at 0x{2:X6}" -f $data.Length, $sw.Elapsed.TotalSeconds, $Offset)
        } finally { $sp.Close() }
    }
} finally {
    Pop-Location
}
