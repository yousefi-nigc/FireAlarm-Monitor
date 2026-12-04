<#
  Complete installation of a FireAlarm-Monitor server for one company, in one
  go, without internet when run from the offline bundle (make-offline-bundle.ps1):

    1 install-server.ps1   Java, Python, Git, PostgreSQL, ThingsBoard, alarm rules, dashboard
    2 enable-ntp.ps1       time server for the boards
    3 setup-tls.ps1        private CA and certificate, MQTT over TLS (8883)
    4 harden.ps1           new passwords, no demo data, plain MQTT local only
    5 setup-https.ps1      dashboard over https
    6 setup-backup.ps1     nightly backup

  PowerShell as administrator, in the unzipped bundle:
    powershell -ExecutionPolicy Bypass -File FireAlarm-Monitor\server\windows\install-all.ps1 [-BackupDestination D:\FAM-Backup]

  Safe to run again: every step skips what is already done. If a step fails,
  fix the cause it prints and run again.
#>
param(
    # Backups: best on a second disk. Default: D:\FAM-Backup if D: is a fixed disk, else C:\FAM-Backup.
    [string]$BackupDestination = ''
)
$ErrorActionPreference = 'Stop'

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}
# Company settings (name on the dashboard, building code prefix, map centre)
$site = Join-Path (Split-Path $PSScriptRoot) 'site.json'
if (-not (Test-Path $site)) {
    Copy-Item (Join-Path (Split-Path $PSScriptRoot) 'site.example.json') $site
    Start-Process notepad.exe $site
    Write-Host ''
    Write-Host "  First fill in the company settings in Notepad (just opened): $site" -ForegroundColor Yellow
    Write-Host '  company_fa = company name in Persian, code_prefix = building code prefix (e.g. KHZ),'
    Write-Host '  map_center_lat / map_center_lon = centre of the company area. Save (UTF-8), then run install-all.ps1 again.'
    exit 1
}
try { $siteCfg = Get-Content $site -Raw -Encoding UTF8 | ConvertFrom-Json } catch { throw "site.json is not valid JSON: $($_.Exception.Message)" }
Write-Host "  Company settings: $site (code prefix $($siteCfg.code_prefix))"
if (-not $BackupDestination) {
    $d = Get-CimInstance Win32_LogicalDisk -Filter "DeviceID='D:' AND DriveType=3" -ErrorAction SilentlyContinue
    $BackupDestination = if ($d) { 'D:\FAM-Backup' } else { 'C:\FAM-Backup' }
}

$steps = @(
    @{ N = '1/6'; Title = 'Server software';            Script = 'install-server.ps1'; Args = @{ Device = ''; NoSimulator = $true } },
    @{ N = '2/6'; Title = 'Time server (NTP)';          Script = 'enable-ntp.ps1';     Args = @{} },
    @{ N = '3/6'; Title = 'Encryption for the boards';  Script = 'setup-tls.ps1';      Args = @{ Device = '' } },
    @{ N = '4/6'; Title = 'Passwords and clean-up';     Script = 'harden.ps1';         Args = @{} },
    @{ N = '5/6'; Title = 'HTTPS for the dashboard';    Script = 'setup-https.ps1';    Args = @{} },
    @{ N = '6/6'; Title = "Nightly backup -> $BackupDestination"; Script = 'setup-backup.ps1'; Args = @{ Destination = $BackupDestination } }
)
$log = Join-Path $env:ProgramData 'FireAlarm-Monitor\install-all.log'
New-Item -ItemType Directory -Force (Split-Path $log) | Out-Null

foreach ($s in $steps) {
    Write-Host ''
    Write-Host ('=' * 70) -ForegroundColor Cyan
    Write-Host " STEP $($s.N): $($s.Title)" -ForegroundColor Cyan
    Write-Host ('=' * 70) -ForegroundColor Cyan
    Add-Content $log "$(Get-Date -Format 's')  step $($s.N) $($s.Script) start" -Encoding ascii
    $a = $s.Args
    try {
        & (Join-Path $PSScriptRoot $s.Script) @a
    } catch {
        Add-Content $log "$(Get-Date -Format 's')  step $($s.N) FAILED: $($_.Exception.Message)" -Encoding ascii
        Write-Host ''
        Write-Host "  STEP $($s.N) FAILED: $($_.Exception.Message)" -ForegroundColor Red
        Write-Host '  Fix the cause above and run install-all.ps1 again (finished steps are skipped).' -ForegroundColor Red
        exit 1
    }
    Add-Content $log "$(Get-Date -Format 's')  step $($s.N) OK" -Encoding ascii
}

$ips = Get-NetIPAddress -AddressFamily IPv4 |
    Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } |
    Select-Object -ExpandProperty IPAddress
Write-Host ''
Write-Host ('=' * 70) -ForegroundColor Green
Write-Host ' INSTALLATION FINISHED' -ForegroundColor Green
Write-Host ('=' * 70) -ForegroundColor Green
Write-Host '  Dashboard:        https://localhost:8080   (from the LAN: https://<IP>:8080)'
Write-Host "  This server's IP: $($ips -join ', ')"
Write-Host '  Admin login:      tenant@thingsboard.org, password shown in step 4 and kept in'
Write-Host '                    C:\ProgramData\FireAlarm-Monitor\thingsboard_logins.txt'
Write-Host '  Operator PCs:     install C:\Users\Public\Documents\FAM-CA.crt once (see the guide)'
Write-Host '  Operators:        server\windows\operators.ps1 -Add name@company -Name "..."'
Write-Host '  Boards:           server IP above, port 8883, TLS on, token of the building'
Write-Host "  Backups:          $BackupDestination (copy one to a USB disk now and then)"
Write-Host ''
