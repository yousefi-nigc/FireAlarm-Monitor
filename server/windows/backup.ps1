<#
  One backup of the FireAlarm-Monitor server (made by install-server.ps1):

    FAM-backup-<date>.zip in the destination folder, with
      thingsboard.dump   the whole ThingsBoard database (pg_dump, compressed)
      conf\              ThingsBoard settings (thingsboard.yml ...)
      secrets\tls\       the CA and server certificate/keys (setup-tls.ps1)
      secrets\thingsboard_logins.txt   (harden.ps1)
      manifest.txt       what is inside, sizes, check result

  The zip holds private keys and passwords: the destination folder is made
  readable by administrators only. Keep a copy OFF this PC (USB disk,
  another server): a backup on the same disk does not survive a disk failure.

  Old backups: older than -KeepDays are deleted, the newest 3 are always kept.
  Log: backup.log in the destination folder. Exit code 0 = OK.

  Usually run every night by the task that setup-backup.ps1 creates. By hand
  (PowerShell as administrator):
    powershell -ExecutionPolicy Bypass -File server\windows\backup.ps1 [-Destination D:\FAM-Backup]
#>
param(
    [string]$Destination = 'C:\FAM-Backup',
    [int]$KeepDays = 14
)
$ErrorActionPreference = 'Stop'

$PgDir     = 'C:\Program Files\PostgreSQL\16'
$TbDir     = 'C:\Program Files (x86)\thingsboard'
$SecretDir = 'C:\ProgramData\FireAlarm-Monitor'

New-Item -ItemType Directory -Force $Destination | Out-Null
& icacls $Destination /inheritance:r /grant:r 'Administrators:(OI)(CI)F' 'SYSTEM:(OI)(CI)F' | Out-Null
$Log = Join-Path $Destination 'backup.log'
function Write-Log($t) {
    $line = '{0}  {1}' -f (Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $t
    Add-Content $Log $line -Encoding ascii
    Write-Host $line
}
function Invoke-Native([scriptblock]$Cmd) {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & $Cmd 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $old }
    return $out
}

$stamp = Get-Date -Format 'yyyy-MM-dd_HHmm'
$work  = Join-Path $Destination ".work-$stamp"     # inside the admin-only folder: it holds keys
$zip   = Join-Path $Destination "FAM-backup-$stamp.zip"

try {
    Write-Log "backup start -> $zip"
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $work | Out-Null

    # 1. database
    $pwFile = Join-Path $SecretDir 'postgres_password.txt'
    if (-not (Test-Path $pwFile)) { throw "$pwFile not found (server not installed by install-server.ps1?)" }
    $env:PGPASSWORD = (Get-Content $pwFile -Raw).Trim()
    $dump = Join-Path $work 'thingsboard.dump'
    $out = Invoke-Native { & "$PgDir\bin\pg_dump.exe" -h localhost -U postgres -Fc -Z 6 -f $dump thingsboard }
    if ($LASTEXITCODE -ne 0) { throw "pg_dump failed: $($out -join ' ')" }
    $list = Invoke-Native { & "$PgDir\bin\pg_restore.exe" --list $dump }
    if ($LASTEXITCODE -ne 0) { throw "the dump cannot be read back: $($list -join ' ')" }
    $tables = @($list | Where-Object { $_ -match ' TABLE DATA ' }).Count
    Remove-Item Env:PGPASSWORD

    # 2. ThingsBoard settings
    Copy-Item (Join-Path $TbDir 'conf') (Join-Path $work 'conf') -Recurse

    # 3. keys and logins
    $sec = New-Item -ItemType Directory -Force (Join-Path $work 'secrets')
    if (Test-Path (Join-Path $SecretDir 'tls')) { Copy-Item (Join-Path $SecretDir 'tls') (Join-Path $sec 'tls') -Recurse }
    $logins = Join-Path $SecretDir 'thingsboard_logins.txt'
    if (Test-Path $logins) { Copy-Item $logins $sec }

    # 4. manifest
    $dumpMb = [math]::Round((Get-Item $dump).Length / 1MB, 1)
    @(
        "FireAlarm-Monitor server backup",
        "made:      $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss') on $env:COMPUTERNAME",
        "database:  thingsboard.dump, $dumpMb MB, $tables tables with data (pg_restore --list OK)",
        "settings:  conf\ (ThingsBoard)",
        "secrets:   tls: $(Test-Path (Join-Path $sec 'tls')), logins: $(Test-Path (Join-Path $sec 'thingsboard_logins.txt'))",
        "restore:   server\windows\restore-backup.ps1 -Backup <this zip>"
    ) | Set-Content (Join-Path $work 'manifest.txt') -Encoding ascii

    Compress-Archive -Path (Join-Path $work '*') -DestinationPath $zip -CompressionLevel Optimal -Force
    $zipMb = [math]::Round((Get-Item $zip).Length / 1MB, 1)
    Write-Log "backup OK: $zipMb MB (database $dumpMb MB, $tables tables)"

    # 5. old backups
    $all = @(Get-ChildItem $Destination -Filter 'FAM-backup-*.zip' | Sort-Object LastWriteTime -Descending)
    $old = $all | Select-Object -Skip 3 | Where-Object { $_.LastWriteTime -lt (Get-Date).AddDays(-$KeepDays) }
    foreach ($o in $old) { Remove-Item $o.FullName -Force; Write-Log "deleted old backup $($o.Name)" }
    $free = [math]::Round((Get-PSDrive ($Destination.Substring(0, 1))).Free / 1GB, 1)
    Write-Log "backups kept: $($all.Count - @($old).Count), free space on $($Destination.Substring(0, 2)): $free GB"
    $code = 0
} catch {
    Write-Log "BACKUP FAILED: $($_.Exception.Message)"
    Remove-Item $zip -Force -ErrorAction SilentlyContinue
    $code = 1
} finally {
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item Env:PGPASSWORD -ErrorAction SilentlyContinue
}
exit $code
