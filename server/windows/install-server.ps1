<#
  FireAlarm-Monitor: install the ThingsBoard server directly on Windows
  (no Docker), the same way it was tested on a Windows Server 2022 VM.

  Installs (skips what is already there):
    Java 17 (Eclipse Temurin), Python 3.12, VC++ runtime, PostgreSQL 16,
    ThingsBoard CE 3.9.1 as a Windows service, firewall rules for the LAN,
    then the FAM-GW profile, alarm rules, dashboard and device TEH-LAB.

  Run in PowerShell AS ADMINISTRATOR, from the project folder:
    powershell -ExecutionPolicy Bypass -File server\windows\install-server.ps1

  If a download is blocked, download the file another way, save it in
  server\windows\downloads\ under the name the script prints, and run again.
#>
param(
    # Test board on the bench. Not TEH-001..TEH-100: those belong to the simulator.
    # -Device '' : no test device (company servers: buildings are added on the dashboard).
    [string]$Device = 'TEH-LAB',
    # company servers: no FAM-Simulator gateway device
    [switch]$NoSimulator,
    [string]$Downloads = (Join-Path $PSScriptRoot 'downloads')
)

$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'fam-common.ps1')
$ProgressPreference = 'SilentlyContinue'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$TbVersion  = $FamTbVersion
$TbDir      = 'C:\Program Files (x86)\thingsboard'
$PgDir      = 'C:\Program Files\PostgreSQL\16'
$SecretDir  = 'C:\ProgramData\FireAlarm-Monitor'
$PgPassFile = Join-Path $SecretDir 'postgres_password.txt'
$Project    = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path

$Files = $FamInstallers      # list in fam-common.ps1 (shared with make-offline-bundle.ps1)
$PyPackages = $FamPyPackages

function Write-Step([string]$n, [string]$text) { Write-Host "`n[$n] $text" -ForegroundColor Cyan }
function Write-Ok([string]$text) { Write-Host "    $text" -ForegroundColor Green }

function Update-SessionPath {
    $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' +
                [Environment]::GetEnvironmentVariable('Path', 'User')
}

function Get-Installer([string]$key, [switch]$Signed) {
    $f = $Files[$key]
    $path = Join-Path $Downloads $f.Name
    if (-not (Test-Path $path)) {
        Write-Host "    downloading $($f.Name) ..."
        try {
            Invoke-WebRequest $f.Url -OutFile "$path.part" -UseBasicParsing
            Move-Item "$path.part" $path -Force
        } catch {
            Remove-Item "$path.part" -ErrorAction SilentlyContinue
            throw "Download failed: $($f.Url)`n  Download it another way, save it as:`n  $path`n  and run this script again."
        }
    } else {
        Write-Host "    using $path"
    }
    if ($Signed) {
        $sig = Get-AuthenticodeSignature $path
        if ($sig.Status -ne 'Valid') { throw "$($f.Name): digital signature is not valid ($($sig.Status)). Delete it and download again." }
    }
    return $path
}

# Run a console program whose stderr output is normal (java, pip, psql):
# in Windows PowerShell 5.1 stderr would otherwise stop the script.
function Invoke-Native([scriptblock]$Block) {
    $old = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try { & $Block 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $old }
}

function Invoke-Installer([string]$file, [string]$arguments, [int[]]$okCodes = @(0)) {
    $p = Start-Process $file -ArgumentList $arguments -Wait -PassThru
    if ($okCodes -notcontains $p.ExitCode) { throw "$([IO.Path]::GetFileName($file)) failed with exit code $($p.ExitCode)" }
}

# ---------------------------------------------------------------- checks
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { throw 'Run PowerShell as Administrator (right-click > Run as administrator).' }
New-Item -ItemType Directory -Force $Downloads | Out-Null
Update-SessionPath

# ---------------------------------------------------------------- 1 Java 17
Write-Step '1/8' 'Java 17'
$javaOk = $false
if (Get-Command java -ErrorAction SilentlyContinue) {
    $javaOk = ((Invoke-Native { java -fullversion }) -join ' ') -match '"17\.'
}
if ($javaOk) { Write-Ok 'already installed' } else {
    $msi = Get-Installer 'jdk' -Signed
    Invoke-Installer 'msiexec.exe' "/i `"$msi`" ADDLOCAL=FeatureMain,FeatureEnvironment,FeatureJavaHome /qn /norestart"
    Update-SessionPath
    Write-Ok 'installed'
}

# ---------------------------------------------------------------- 2 Python
Write-Step '2/8' 'Python 3'
if (Get-Command python -ErrorAction SilentlyContinue | Where-Object { $_.Source -notmatch 'WindowsApps' }) {
    Write-Ok 'already installed'
} else {
    $exe = Get-Installer 'python' -Signed
    Invoke-Installer $exe '/quiet InstallAllUsers=1 PrependPath=1 Include_test=0'
    Update-SessionPath
    Write-Ok 'installed'
}
# Git for Windows: its OpenSSL makes the TLS certificates (setup-tls.ps1)
if ((Test-Path "$env:ProgramFiles\Git\mingw64\bin\openssl.exe") -or (Test-Path "$env:ProgramFiles\Git\usr\bin\openssl.exe")) {
    Write-Ok 'Git (OpenSSL): already installed'
} else {
    $exe = Get-Installer 'git' -Signed
    Invoke-Installer $exe '/VERYSILENT /NORESTART /NOCANCEL /SP- /SUPPRESSMSGBOXES'
    Update-SessionPath
    Write-Ok 'Git (OpenSSL): installed'
}

# ---------------------------------------------------------------- 3 PostgreSQL
Write-Step '3/8' 'PostgreSQL 16'
if (Get-Service 'postgresql-x64-16' -ErrorAction SilentlyContinue) {
    if (-not (Test-Path $PgPassFile)) {
        throw "PostgreSQL 16 is already installed but its password is unknown to this script.`n  Write the postgres password into $PgPassFile and run again."
    }
    Write-Ok 'already installed'
} else {
    $vc = Get-Installer 'vcredist' -Signed
    Invoke-Installer $vc '/install /quiet /norestart' @(0, 1638, 3010)   # 1638: newer already installed
    New-Item -ItemType Directory -Force $SecretDir | Out-Null
    & icacls $SecretDir /inheritance:r /grant:r 'Administrators:(OI)(CI)F' 'SYSTEM:(OI)(CI)F' | Out-Null
    $chars = [char[]]'ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789'
    $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
    $bytes = New-Object byte[] 20; $rng.GetBytes($bytes)
    $pw = -join ($bytes | ForEach-Object { $chars[$_ % $chars.Length] })
    Set-Content $PgPassFile $pw -Encoding ascii -NoNewline
    $pgExe = Get-Installer 'pg' -Signed
    Invoke-Installer $pgExe ("--mode unattended --unattendedmodeui none --install_runtimes 0 --superpassword $pw " +
        "--serverport 5432 --disable-components stackbuilder,pgAdmin --prefix `"$PgDir`" --datadir `"$PgDir\data`"")
    Write-Ok "installed (password saved in $PgPassFile, readable by administrators only)"
}
$pw = (Get-Content $PgPassFile -Raw).Trim()
$env:PGPASSWORD = $pw
$psql = "$PgDir\bin\psql.exe"
$exists = (Invoke-Native { & $psql -U postgres -h localhost -tAc "SELECT 1 FROM pg_database WHERE datname='thingsboard'" }) -join ''
if ($exists.Trim() -ne '1') {
    $r = Invoke-Native { & $psql -U postgres -h localhost -c 'CREATE DATABASE thingsboard;' }
    if ($LASTEXITCODE -ne 0) { throw "Could not create the database: $r" }
    Write-Ok 'database "thingsboard" created'
}
Remove-Item Env:PGPASSWORD

# ---------------------------------------------------------------- 4 ThingsBoard
Write-Step '4/8' "ThingsBoard $TbVersion"
if (Get-Service 'thingsboard' -ErrorAction SilentlyContinue) {
    Write-Ok 'already installed'
} else {
    $zip = Get-Installer 'tb'
    $tmp = Join-Path $env:TEMP 'fam-tb'
    Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($zip, $tmp)
    Move-Item (Join-Path $tmp 'thingsboard') $TbDir
    Remove-Item $tmp -Recurse -Force

    $yml = Join-Path $TbDir 'conf\thingsboard.yml'
    $t = [IO.File]::ReadAllText($yml)
    $t = $t.Replace('${SPRING_DATASOURCE_PASSWORD:postgres}', '${SPRING_DATASOURCE_PASSWORD:' + $pw + '}')
    $t = $t.Replace('${DEFAULT_INACTIVITY_TIMEOUT:600}', '${DEFAULT_INACTIVITY_TIMEOUT:120}')      # 4 missed heartbeats
    $t = $t.Replace('${DEFAULT_STATE_CHECK_INTERVAL:60}', '${DEFAULT_STATE_CHECK_INTERVAL:10}')
    [IO.File]::WriteAllText($yml, $t, (New-Object Text.UTF8Encoding $false))
    & icacls $yml /inheritance:r /grant:r 'Administrators:F' 'SYSTEM:F' | Out-Null

    Write-Host '    creating the database tables (a few minutes) ...'
    $log = Join-Path $SecretDir 'tb-install.log'
    $p = Start-Process 'cmd.exe' -ArgumentList "/c `"`"$TbDir\install.bat`" --loadDemo > `"$log`" 2>&1`"" `
        -WorkingDirectory $TbDir -Wait -PassThru -WindowStyle Hidden
    if ($p.ExitCode -ne 0 -or -not (Select-String $log -Pattern 'installed successfully' -Quiet)) {
        throw "ThingsBoard installation failed; see $log"
    }
    Write-Ok 'installed as a Windows service'
}

# ---------------------------------------------------------------- 5 firewall
Write-Step '5/8' 'Firewall: web 8080 and MQTT 1883 from the local network only'
$rules = @(@{Name='FAM ThingsBoard web 8080'; Port=8080})
# after harden.ps1 plain MQTT is for this PC only: no network rule for 1883 then
if ([IO.File]::ReadAllText((Join-Path $TbDir 'conf\thingsboard.yml')) -notmatch '\$\{MQTT_BIND_ADDRESS:127\.0\.0\.1\}') {
    $rules += @{Name='FAM ThingsBoard MQTT 1883'; Port=1883}
}
foreach ($r in $rules) {
    if (-not (Get-NetFirewallRule -DisplayName $r.Name -ErrorAction SilentlyContinue)) {
        New-NetFirewallRule -DisplayName $r.Name -Direction Inbound -Protocol TCP -LocalPort $r.Port `
            -RemoteAddress LocalSubnet -Action Allow -Profile Any | Out-Null
    }
}
Write-Ok 'rules in place'

# ---------------------------------------------------------------- 6 start
Write-Step '6/8' 'Starting ThingsBoard (first start takes 1-3 minutes)'
# The service runs plain "java", found through the PATH that Windows gave the
# service manager at boot. If Java 17 was installed just now, that PATH does not
# have it yet (until a reboot), so the service would not start: use the full path.
Update-SessionPath
$javaExe = (Get-Command java -ErrorAction Stop).Source
$svcXml = Join-Path $TbDir 'thingsboard.xml'
$x = [IO.File]::ReadAllText($svcXml)
$x2 = [regex]::Replace($x, '<executable>[^<]*</executable>', "<executable>$javaExe</executable>")
if ($x2 -ne $x) { [IO.File]::WriteAllText($svcXml, $x2, (New-Object Text.UTF8Encoding $false)) }
try {
    Start-Service thingsboard -ErrorAction Stop
} catch {
    Write-Host '    the service did not start; last lines of its logs:'
    foreach ($f in @('thingsboard.wrapper.log', 'thingsboard.err.log', 'thingsboard.log')) {
        $lf = Join-Path $TbDir "logs\$f"
        if (Test-Path $lf) { Write-Host "    --- $f"; Get-Content $lf -Tail 15 | ForEach-Object { Write-Host "    $_" } }
    }
    $busy = Get-NetTCPConnection -LocalPort 8080, 1883 -State Listen -ErrorAction SilentlyContinue
    foreach ($b in $busy) {
        $pn = (Get-Process -Id $b.OwningProcess -ErrorAction SilentlyContinue).ProcessName
        Write-Host "    port $($b.LocalPort) is already used by: $pn"
    }
    throw 'ThingsBoard service did not start (see the lines above)'
}
$tbBase = Wait-Tb 600
if (-not $tbBase) { throw "ThingsBoard did not answer on port 8080 within 10 minutes; see $TbDir\logs" }
Write-Ok "running on $tbBase"

# ---------------------------------------------------------------- 7 profile, dashboard, device
Write-Step '7/8' $(if ($Device) { "Alarm rules, dashboard and device $Device" } else { 'Alarm rules and dashboard' })
$wheels = Join-Path $Downloads 'wheels'
if (Test-Path $wheels) {     # offline bundle: no internet needed
    $r = Invoke-Native { python -m pip install --quiet --disable-pip-version-check --no-index --find-links $wheels @PyPackages }
} else {
    $r = Invoke-Native { python -m pip install --quiet --disable-pip-version-check @PyPackages }
}
if ($LASTEXITCODE -ne 0) { throw "pip install failed (internet access to pypi.org, or the offline bundle's downloads\wheels, needed):`n$($r -join "`n")" }
Set-TbPythonEnv $tbBase     # address, our CA if https, password saved by harden.ps1
$setup = Join-Path $Project 'server\simulator\setup_thingsboard.py'
$setupArgs = @(); if ($Device) { $setupArgs += @('--device', $Device) }; if ($NoSimulator) { $setupArgs += '--no-simulator' }
$out = Invoke-Native { python -X utf8 $setup @setupArgs }
$out | ForEach-Object { Write-Host "    $_" }
if ($LASTEXITCODE -ne 0) { throw 'setup_thingsboard.py failed' }
$m = [regex]::Match(($out -join "`n"), "Device $Device`: access token = (\S+)")
$token = if ($m.Success) { $m.Groups[1].Value } else { '(see the output above)' }

# ---------------------------------------------------------------- 8 summary
Write-Step '8/8' 'Done'
$ips = Get-NetIPAddress -AddressFamily IPv4 |
    Where-Object { $_.IPAddress -notmatch '^(127\.|169\.254\.)' -and $_.PrefixOrigin -ne 'WellKnown' } |
    Select-Object -ExpandProperty IPAddress
Write-Host ''
Write-Host "  Dashboard (on this laptop):  $tbBase"
if (Test-Path $FamLoginsFile) { Write-Host "  Login:                       tenant@thingsboard.org  (password in $FamLoginsFile)" }
else { Write-Host '  Login:                       tenant@thingsboard.org  /  tenant   (demo password until harden.ps1 changes it)' }
Write-Host "  This laptop's IP address(es): $($ips -join ', ')"
Write-Host ''
if ($Device) {
    Write-Host "  On the board's web page (http://<board IP>, user admin) enter:" -ForegroundColor Yellow
    Write-Host "    Building code : $Device"
    Write-Host "    Server IP     : the laptop IP above that starts like the board's (e.g. 192.168.1.x)"
    $tlsOn = [IO.File]::ReadAllText((Join-Path $TbDir 'conf\thingsboard.yml')) -match '\$\{MQTT_SSL_ENABLED:true\}'
    if ($tlsOn) { Write-Host '    Server port   : 8883,  TLS: on' } else { Write-Host '    Server port   : 1883,  TLS: off' }
    Write-Host "    Access Token  : $token"
}
