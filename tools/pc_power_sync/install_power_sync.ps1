param(
    [string]$Address = "",
    [int]$Brightness = 80,
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$Daemon    = Join-Path $ScriptDir "pixoo_power_daemon.pyw"
$RunKey    = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Run"
$RunName   = "Pixoo16PowerSync"

# Remove legacy Task Scheduler tasks if previously installed (best-effort)
foreach ($t in @("Pixoo16-PowerSync-On", "Pixoo16-PowerSync-Off")) {
    Unregister-ScheduledTask -TaskName $t -Confirm:$false -ErrorAction SilentlyContinue
}

# Stop any running daemon instance
Get-CimInstance Win32_Process -Filter "Name='pythonw.exe' OR Name='python.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -like "*pixoo_power_daemon.pyw*" } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }

if ($Uninstall) {
    Remove-ItemProperty -Path $RunKey -Name $RunName -ErrorAction SilentlyContinue
    Write-Host "Uninstalled Pixoo16 silent power-sync daemon."
    exit 0
}

# Locate pythonw.exe (windowless Python interpreter -> ZERO console window!)
$PythonExe = (Get-Command python).Source
$PythonW   = Join-Path (Split-Path -Parent $PythonExe) "pythonw.exe"
if (-not (Test-Path $PythonW)) {
    throw "pythonw.exe not found next to $PythonExe"
}

$ArgsList = "`"$Daemon`" --brightness $Brightness"
if ($Address) { $ArgsList += " -a $Address" }

# Register in HKCU\...\Run (no Administrator privileges required, zero console popup!)
Set-ItemProperty -Path $RunKey -Name $RunName -Value "`"$PythonW`" $ArgsList"

# Launch immediately in background
Start-Process -FilePath $PythonW -ArgumentList $ArgsList -WindowStyle Hidden

Write-Host "Installed & started silent Pixoo16 power-sync daemon (zero window, no admin needed):"
Write-Host "  Registry : $RunKey\$RunName"
Write-Host "  Binary   : $PythonW"
Write-Host "  Log file : $env:LOCALAPPDATA\pixoo16_power_sync.log"
Write-Host "  Events   : Logon (ON), Sleep (OFF), Wake (ON), Shutdown/Restart (OFF with ShutdownBlockReason)"
Write-Host "To remove later: .\install_power_sync.ps1 -Uninstall"
