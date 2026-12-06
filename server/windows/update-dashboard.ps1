<#
  Brings an installed server up to date with this project folder: alarm
  rules (device profile FAM-GW), the dashboard (building dialogs, alarm sound,
  company settings from server\site.json) and the control room's devices.
  Devices, tokens, telemetry, alarms and user accounts are kept; the
  dashboard keeps its address and stays assigned to the control room.

  Run it after `git pull` or after copying a newer project folder.
  PowerShell as administrator, in the project folder:
    powershell -ExecutionPolicy Bypass -File server\windows\update-dashboard.ps1
#>
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'fam-common.ps1')

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}

$Project = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
$tbBase = Get-TbBase
if (-not $tbBase) { throw 'ThingsBoard does not answer on port 8080; is the service running?' }
Set-TbPythonEnv $tbBase

$old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
$out = & python -X utf8 (Join-Path $Project 'server\simulator\setup_thingsboard.py') --no-simulator 2>&1 | ForEach-Object { "$_" }
$exitCode = $LASTEXITCODE; $ErrorActionPreference = $old
$out | ForEach-Object { Write-Host "  $_" }
if ($exitCode -ne 0) { throw 'setup_thingsboard.py failed (lines above).' }
if (Write-FamBoardCa) { Write-Host "  CA for the boards' web page: $FamBoardCaFile" }
Write-Host ''
Write-Host '  Dashboard updated. Reload the dashboard page in the browser (F5).' -ForegroundColor Green
