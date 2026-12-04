<#
  Nightly automatic backup of the FireAlarm-Monitor server.

  - copies backup.ps1 to C:\ProgramData\FireAlarm-Monitor\bin (so moving or
    updating the project folder does not break the task)
  - Windows Task Scheduler task "FireAlarm-Monitor backup": every day at
    -At (default 02:30) as SYSTEM, even when nobody is signed in; if the PC
    was off at that time it runs as soon as it is on again
  - makes one backup right now to check that everything works

  PowerShell as administrator:
    powershell -ExecutionPolicy Bypass -File server\windows\setup-backup.ps1 [-Destination D:\FAM-Backup] [-At 02:30] [-KeepDays 14]

  Best destination: a second disk or a USB disk that stays connected. A
  network share works only if this PC's computer account may write to it.
  Run again to change the settings.
#>
param(
    [string]$Destination = 'C:\FAM-Backup',
    [string]$At = '02:30',
    [int]$KeepDays = 14
)
$ErrorActionPreference = 'Stop'

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}

$BinDir   = 'C:\ProgramData\FireAlarm-Monitor\bin'
$TaskName = 'FireAlarm-Monitor backup'

Write-Host ''
Write-Host '[1/3] Backup script'
New-Item -ItemType Directory -Force $BinDir | Out-Null
& icacls $BinDir /inheritance:r /grant:r 'Administrators:(OI)(CI)F' 'SYSTEM:(OI)(CI)F' | Out-Null
$script = Join-Path $BinDir 'backup.ps1'
Copy-Item (Join-Path $PSScriptRoot 'backup.ps1') $script -Force
Write-Host "    $script"

Write-Host ''
Write-Host "[2/3] Daily task at $At -> $Destination (old backups kept $KeepDays days)"
$arg = "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$script`" -Destination `"$Destination`" -KeepDays $KeepDays"
$action    = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument $arg
$trigger   = New-ScheduledTaskTrigger -Daily -At $At
$principal = New-ScheduledTaskPrincipal -UserId 'SYSTEM' -LogonType ServiceAccount -RunLevel Highest
$settings  = New-ScheduledTaskSettingsSet -StartWhenAvailable -ExecutionTimeLimit (New-TimeSpan -Hours 3) `
                 -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries
Register-ScheduledTask -TaskName $TaskName -Action $action -Trigger $trigger -Principal $principal `
    -Settings $settings -Description 'FireAlarm-Monitor: ThingsBoard database, settings and keys (server\windows\backup.ps1)' -Force | Out-Null
$next = (Get-ScheduledTaskInfo -TaskName $TaskName).NextRunTime
Write-Host "    task '$TaskName' registered, next run: $next"

Write-Host ''
Write-Host '[3/3] First backup now, as the task does it'
Start-ScheduledTask -TaskName $TaskName
$t0 = Get-Date
do {
    Start-Sleep 3
    $state = (Get-ScheduledTask -TaskName $TaskName).State
} while ($state -eq 'Running' -and ((Get-Date) - $t0).TotalMinutes -lt 30)
$result = (Get-ScheduledTaskInfo -TaskName $TaskName).LastTaskResult
Get-Content (Join-Path $Destination 'backup.log') -Tail 3 -ErrorAction SilentlyContinue | ForEach-Object { Write-Host "    $_" }
if ($result -ne 0) { throw "The first backup failed (result $result); see $Destination\backup.log" }

Write-Host ''
Write-Host "  Automatic backup is on. Backups: $Destination (administrators only)."
Write-Host '  Copy the newest FAM-backup-*.zip to a USB disk or another PC now and then:'
Write-Host '  a backup on the same disk as the server does not survive a disk failure.'
Write-Host ''
