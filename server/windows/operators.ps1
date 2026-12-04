<#
  Control-room operator accounts (see server\simulator\control_room.py).
  Operators see the fire-alarm dashboard and can acknowledge/clear alarms;
  they cannot change devices, rules or settings.

  PowerShell as administrator, in the project folder:
    powershell -ExecutionPolicy Bypass -File server\windows\operators.ps1 -Add op1@fam.local -Name "Ali Ahmadi"
    powershell -ExecutionPolicy Bypass -File server\windows\operators.ps1 -List
    powershell -ExecutionPolicy Bypass -File server\windows\operators.ps1 -Remove op1@fam.local
    powershell -ExecutionPolicy Bypass -File server\windows\operators.ps1 -Sync

  The e-mail is only a user name (no mail is sent); the password is shown once.
#>
param(
    [string]$Add,
    [string]$Name = '',
    [string]$Remove,
    [switch]$List,
    [switch]$Sync
)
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
Set-TbPythonEnv $tbBase     # address, our CA if https, password saved by harden.ps1

if ($Add)        { $pyArgs = @('--add', $Add); if ($Name) { $pyArgs += @('--name', $Name) } }   # PS 5.1 drops empty arguments
elseif ($Remove) { $pyArgs = @('--remove', $Remove) }
elseif ($List)   { $pyArgs = @('--list') }
elseif ($Sync)   { $pyArgs = @('--sync') }
else             { throw 'Use one of: -Add EMAIL [-Name "..."], -List, -Remove EMAIL, -Sync' }

$old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
& python -X utf8 (Join-Path $Project 'server\simulator\control_room.py') @pyArgs 2>&1 | ForEach-Object { Write-Host "  $_" }
$code = $LASTEXITCODE
$ErrorActionPreference = $old
if ($code -ne 0) { throw 'control_room.py failed (lines above).' }
if ($Add) {
    Write-Host ''
    Write-Host "  The operator signs in at $($tbBase -replace 'localhost', '<this PC''s IP>') with the e-mail and the password above"
    Write-Host '  and lands on the fire-alarm dashboard.'
}
