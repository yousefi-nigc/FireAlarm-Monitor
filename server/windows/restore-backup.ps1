<#
  Restores a backup made by backup.ps1 (FAM-backup-<date>.zip).

  REPLACES the ThingsBoard database of this PC with the one in the backup:
  everything recorded after the backup is lost. ThingsBoard is stopped for
  the time of the restore (boards keep their events and send them after).

  Also restores, unless -DatabaseOnly:
    C:\ProgramData\FireAlarm-Monitor\tls    the CA the boards trust, so they
                                            connect without new firmware
    thingsboard_logins.txt                  passwords that match the database
  thingsboard.yml is NOT copied back (it holds this PC's own PostgreSQL
  password); it is in the zip under conf\ for reference.

  Same PC: just run it. New PC (old one broken):
    1. install-server.ps1   2. restore-backup.ps1 -Backup <zip>
    3. setup-tls.ps1 (keeps the restored CA, new certificate for this PC's IP)
    4. enable-ntp.ps1, harden.ps1   5. boards: new server IP on their web page

  PowerShell as administrator:
    powershell -ExecutionPolicy Bypass -File server\windows\restore-backup.ps1 -Backup C:\FAM-Backup\FAM-backup-2026-12-05_0230.zip
#>
param(
    [Parameter(Mandatory = $true)][string]$Backup,
    [switch]$DatabaseOnly,
    [switch]$Yes                     # do not ask for confirmation
)
$ErrorActionPreference = 'Stop'

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}

$PgDir     = 'C:\Program Files\PostgreSQL\16'
$SecretDir = 'C:\ProgramData\FireAlarm-Monitor'

function Write-Step($n, $t) { Write-Host ''; Write-Host "[$n] $t" }
function Write-Ok($t) { Write-Host "    $t" }
function Invoke-Native([scriptblock]$Cmd) {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & $Cmd 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $old }
    return $out
}

if (-not (Test-Path $Backup)) { throw "Backup file not found: $Backup" }
$Backup = (Resolve-Path $Backup).Path
$work = Join-Path $SecretDir ".restore-$(Get-Date -Format 'yyyyMMddHHmmss')"   # admin-only folder

try {
    Write-Step '1/5' 'Reading the backup'
    New-Item -ItemType Directory -Force $work | Out-Null
    Expand-Archive -Path $Backup -DestinationPath $work -Force
    $dump = Join-Path $work 'thingsboard.dump'
    if (-not (Test-Path $dump)) { throw 'thingsboard.dump is not in this zip: not a FAM backup?' }
    Get-Content (Join-Path $work 'manifest.txt') -ErrorAction SilentlyContinue | ForEach-Object { Write-Ok $_ }

    if (-not $Yes) {
        Write-Host ''
        Write-Host '  The ThingsBoard database of THIS PC will be replaced by the backup above.'
        $a = Read-Host '  Type YES to continue'
        if ($a -ne 'YES') { Write-Host '  Cancelled, nothing changed.'; return }
    }

    $env:PGPASSWORD = (Get-Content (Join-Path $SecretDir 'postgres_password.txt') -Raw).Trim()
    $psql = "$PgDir\bin\psql.exe"

    Write-Step '2/5' 'Stopping ThingsBoard'
    Stop-Service thingsboard
    Write-Ok 'stopped'

    Write-Step '3/5' 'Restoring the database (a few minutes for a big one)'
    $out = Invoke-Native { & $psql -h localhost -U postgres -v ON_ERROR_STOP=1 -c "SELECT pg_terminate_backend(pid) FROM pg_stat_activity WHERE datname='thingsboard' AND pid <> pg_backend_pid();" }
    $out = Invoke-Native { & $psql -h localhost -U postgres -v ON_ERROR_STOP=1 -c 'DROP DATABASE IF EXISTS thingsboard;' }
    if ($LASTEXITCODE -ne 0) { throw "could not drop the old database: $($out -join ' ')" }
    $out = Invoke-Native { & $psql -h localhost -U postgres -v ON_ERROR_STOP=1 -c 'CREATE DATABASE thingsboard;' }
    if ($LASTEXITCODE -ne 0) { throw "could not create the database: $($out -join ' ')" }
    $out = Invoke-Native { & "$PgDir\bin\pg_restore.exe" -h localhost -U postgres -d thingsboard --no-owner --exit-on-error $dump }
    if ($LASTEXITCODE -ne 0) { throw "pg_restore failed: $($out -join ' ')" }
    Write-Ok 'database restored'

    Write-Step '4/5' 'Certificates and logins'
    if ($DatabaseOnly) {
        Write-Ok 'skipped (-DatabaseOnly)'
    } else {
        $tls = Join-Path $work 'secrets\tls'
        if (Test-Path $tls) {
            New-Item -ItemType Directory -Force (Join-Path $SecretDir 'tls') | Out-Null
            Copy-Item (Join-Path $tls '*') (Join-Path $SecretDir 'tls') -Force
            Write-Ok 'CA and server certificate restored (run setup-tls.ps1 if this is a new PC)'
        }
        $lg = Join-Path $work 'secrets\thingsboard_logins.txt'
        if (Test-Path $lg) { Copy-Item $lg $SecretDir -Force; Write-Ok 'ThingsBoard logins restored' }
    }

    Write-Step '5/5' 'Starting ThingsBoard (1-3 minutes)'
    Start-Service thingsboard
    $t0 = Get-Date; $up = $false
    while (-not $up -and ((Get-Date) - $t0).TotalSeconds -lt 600) {
        Start-Sleep 10
        try { Invoke-WebRequest 'http://localhost:8080/login' -UseBasicParsing -TimeoutSec 5 | Out-Null; $up = $true } catch { }
    }
    if (-not $up) { throw 'ThingsBoard did not come back within 10 minutes; see its logs folder.' }
    Write-Ok 'running on http://localhost:8080'
    Write-Host ''
    Write-Host '  Restore finished. Sign in with the passwords that were valid when the backup was made.'
    Write-Host ''
} finally {
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item Env:PGPASSWORD -ErrorAction SilentlyContinue
}
