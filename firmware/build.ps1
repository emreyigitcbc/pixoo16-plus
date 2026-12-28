param(
    [switch]$Flash,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"
$env:Path = [System.Environment]::GetEnvironmentVariable("Path","Machine") + ";" + [System.Environment]::GetEnvironmentVariable("Path","User")

$Root  = Split-Path -Parent $MyInvocation.MyCommand.Path
$Build = Join-Path $Root "build"
$Target = "pixoo16_custom"

if ($Clean) {
    if (Test-Path $Build) { Remove-Item -Recurse -Force $Build }
    Write-Host "Cleaned $Build"
    exit 0
}

New-Item -ItemType Directory -Force -Path $Build | Out-Null

$Srcs = @("src/startup.c", "src/matrix.c", "src/uart_proto.c", "src/main.c")
$Objs = @()
$CFlags = @("-mcpu=cortex-m3", "-mthumb", "-std=c99", "-Os", "-ffunction-sections", "-fdata-sections", "-Wall", "-Wextra", "-Werror", "-Isrc")

Push-Location $Root
try {
    foreach ($s in $Srcs) {
        $o = Join-Path $Build ([System.IO.Path]::GetFileNameWithoutExtension($s) + ".o")
        & arm-none-eabi-gcc @CFlags -c $s -o $o
        if ($LASTEXITCODE -ne 0) { throw "Compile failed: $s" }
        $Objs += $o
    }

    $Elf = Join-Path $Build "$Target.elf"
    $Bin = Join-Path $Build "$Target.bin"
    $Map = Join-Path $Build "$Target.map"

    & arm-none-eabi-gcc @CFlags @Objs -T gd32f130f4.ld -nostdlib "-Wl,--gc-sections" "-Wl,-Map=$Map" -o $Elf
    if ($LASTEXITCODE -ne 0) { throw "Link failed" }

    & arm-none-eabi-objcopy -O binary $Elf $Bin
    if ($LASTEXITCODE -ne 0) { throw "objcopy failed" }

    & arm-none-eabi-size $Elf

    if ($Flash) {
        & openocd -f "..\openocd.cfg" -c "program build/$Target.bin 0x08000000 verify reset exit"
        if ($LASTEXITCODE -ne 0) { throw "OpenOCD flash failed" }
    }
} finally {
    Pop-Location
}
