# Installs QuotaTV as a scheduled task that starts at logon and runs quotatv_push.py --loop in the background.
# Usage (PowerShell):  powershell -ExecutionPolicy Bypass -File install-windows.ps1 [-HostIp 192.168.1.50]
param([string]$HostIp = "")
$ErrorActionPreference = "Stop"
$Script = Join-Path $PSScriptRoot "quotatv_push.py"

# pythonw = Python without a console window. Prefer the python.org install; the Microsoft Store
# version may not start from scheduled tasks.
$Py = (Get-Command pythonw.exe -ErrorAction SilentlyContinue).Source
$PyArgs = ""
if (-not $Py) {
    $Py = (Get-Command pyw.exe -ErrorAction SilentlyContinue).Source
    $PyArgs = "-3 "
}
if (-not $Py) { throw "Python 3 not found. Install it from python.org and tick 'Add python.exe to PATH'." }

$LogDir = Join-Path $env:LOCALAPPDATA "QuotaTV"
New-Item -ItemType Directory -Force -Path $LogDir | Out-Null
$Log = Join-Path $LogDir "quotatv.log"

$Arguments = "$PyArgs`"$Script`" --loop --log `"$Log`""
if ($HostIp) { $Arguments += " --host $HostIp" }

$Action = New-ScheduledTaskAction -Execute $Py -Argument $Arguments -WorkingDirectory $PSScriptRoot
$Trigger = New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME
$Settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -ExecutionTimeLimit ([TimeSpan]::Zero) -RestartCount 999 -RestartInterval (New-TimeSpan -Minutes 1) -StartWhenAvailable
Register-ScheduledTask -TaskName "QuotaTV" -Action $Action -Trigger $Trigger -Settings $Settings `
    -Description "QuotaTV companion - pushes Claude usage to the display" -Force | Out-Null
Start-ScheduledTask -TaskName "QuotaTV"
Write-Host "Running. Log: $Log"
