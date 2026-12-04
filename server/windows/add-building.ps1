<#
  Adds a building (one board) to ThingsBoard and prints the Access Token to
  enter on the board's web page. The device gets the FAM-GW profile (alarm
  rules), placeholder building data and goes to the control room.
  Running it again for the same code only prints the token again.

  PowerShell as administrator, in the project folder:
    powershell -ExecutionPolicy Bypass -File server\windows\add-building.ps1 -Code KHZ-001

  Building name, address, coordinates: edit them on the dashboard
  (buildings table) or in ThingsBoard: Devices > the device > Attributes.
#>
param([Parameter(Mandatory = $true)][string]$Code)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'fam-common.ps1')

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}
if ($Code -notmatch '^[A-Za-z0-9_-]{1,15}$') { throw 'Code: 1-15 latin letters, digits, - or _ (the same code as on the board).' }

$Project = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
$tbBase = Get-TbBase
if (-not $tbBase) { throw 'ThingsBoard does not answer on port 8080; is the service running?' }
Set-TbPythonEnv $tbBase

$old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
$out = & python -X utf8 (Join-Path $Project 'server\simulator\setup_thingsboard.py') --no-simulator --device $Code 2>&1 | ForEach-Object { "$_" }
$exitCode = $LASTEXITCODE; $ErrorActionPreference = $old
if ($exitCode -ne 0) { $out | ForEach-Object { Write-Host "  $_" }; throw 'setup_thingsboard.py failed (lines above).' }
$m = [regex]::Match(($out -join "`n"), "Device $([regex]::Escape($Code)): access token = (\S+)")
if (-not $m.Success) { $out | ForEach-Object { Write-Host "  $_" }; throw 'Token not found in the output above.' }

$ips = Get-NetIPAddress -AddressFamily IPv4 |
    Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } |
    Select-Object -ExpandProperty IPAddress
Write-Host ''
Write-Host "  Building $Code is ready. On the board's web page (http://<board IP>, user admin):" -ForegroundColor Green
Write-Host "    Building code : $Code"
Write-Host "    Server IP     : $($ips -join ' or ')"
Write-Host '    MQTT port     : 8883   and tick TLS'
Write-Host "    Access Token  : $($m.Groups[1].Value)"
Write-Host ''
