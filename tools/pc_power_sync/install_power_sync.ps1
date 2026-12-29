param(
    [string]$Address = "",
    [int]$Brightness = 80,
    [switch]$Uninstall
)

$ErrorActionPreference = "Stop"
$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$PyScript  = Join-Path $ScriptDir "pixoo_power_sync.py"
$PythonExe = (Get-Command python).Source

$OnTaskName  = "Pixoo16-PowerSync-On"
$OffTaskName = "Pixoo16-PowerSync-Off"

if ($Uninstall) {
    Unregister-ScheduledTask -TaskName $OnTaskName  -Confirm:$false -ErrorAction SilentlyContinue
    Unregister-ScheduledTask -TaskName $OffTaskName -Confirm:$false -ErrorAction SilentlyContinue
    Write-Host "Removed Pixoo16 power-sync scheduled tasks."
    exit 0
}

$AddrArg = if ($Address) { "-a $Address" } else { "" }

# 1. Logon trigger -> Display ON
$OnAction  = New-ScheduledTaskAction -Execute $PythonExe -Argument "`"$PyScript`" on $AddrArg --brightness $Brightness"
$OnTrigger = New-ScheduledTaskTrigger -AtLogOn
$Settings  = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -StartWhenAvailable
Register-ScheduledTask -TaskName $OnTaskName -Action $OnAction -Trigger $OnTrigger -Settings $Settings -Force | Out-Null

# 2. Shutdown/logoff event (Event ID 1074 in System log) -> Display OFF
$OffAction = New-ScheduledTaskAction -Execute $PythonExe -Argument "`"$PyScript`" off $AddrArg"
$OffTriggerClass = Get-CimClass -ClassName MSFT_TaskEventTrigger -Namespace Root/Microsoft/Windows/TaskScheduler
$OffTrigger = New-CimInstance -CimClass $OffTriggerClass -ClientOnly
$OffTrigger.Enabled = $true
$OffTrigger.Subscription = "<QueryList><Query Id='0' Path='System'><Select Path='System'>*[System[Provider[@Name='User32'] and EventID=1074]]</Select></Query></QueryList>"
Register-ScheduledTask -TaskName $OffTaskName -Action $OffAction -Trigger $OffTrigger -Settings $Settings -Force | Out-Null

Write-Host "Installed optional PC <-> Pixoo16 power sync tasks:"
Write-Host "  ON  at logon:    $OnTaskName"
Write-Host "  OFF at shutdown: $OffTaskName"
Write-Host "To remove later: .\install_power_sync.ps1 -Uninstall"
