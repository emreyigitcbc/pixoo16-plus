param(
    [switch]$Flash,
    [switch]$Dump,
    [string]$Port = "COM9"
)

$ErrorActionPreference = "Stop"
$env:Path = [System.Environment]::GetEnvironmentVariable("Path","Machine") + ";" + [System.Environment]::GetEnvironmentVariable("Path","User")

$Root  = Split-Path -Parent $MyInvocation.MyCommand.Path
$Build = Join-Path $Root "build"
New-Item -ItemType Directory -Force -Path $Build | Out-Null

$Elf = Join-Path $Build "tiva_spi_dumper.elf"
$Bin = Join-Path $Build "tiva_spi_dumper.bin"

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
            Start-Sleep -Milliseconds 200
            $idLine = $sp.ReadLine().Trim()
            Write-Output "Chip check: $idLine"
            if ($idLine -notmatch "C84016") {
                Write-Warning "Expected JEDEC C84016 (GD25Q32E), got: $idLine"
            }

            $sp.Write("D")
            $hdrBytes = New-Object System.Collections.Generic.List[byte]
            while ($true) {
                $b = $sp.ReadByte()
                if ($b -eq 10) { break }
                $hdrBytes.Add([byte]$b)
            }
            $hdr = [System.Text.Encoding]::ASCII.GetString($hdrBytes.ToArray()).Trim()
            Write-Output "Header: $hdr"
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
            $fs.Flush()
            $fs.Close()
            Write-Output ("DONE: Saved {0:N0} bytes in {1:N1}s -> {2}" -f $got, $sw.Elapsed.TotalSeconds, $OutFile)
            Write-Output ("SHA256: " + (Get-FileHash $OutFile -Algorithm SHA256).Hash)
        } finally {
            $sp.Close()
        }
    }
} finally {
    Pop-Location
}
