<#
  MQTT over TLS (port 8883) for ThingsBoard installed by install-server.ps1.

  - makes a private CA (once) and a server certificate "fam-server" for this
    PC, with OpenSSL from Git for Windows; private keys stay in
    C:\ProgramData\FireAlarm-Monitor\tls (administrators only), never in git
  - turns on MQTT over TLS in ThingsBoard, firewall 8883 from the local
    network only, restarts ThingsBoard
  - writes firmware\app\fam_ca_cert_local.h (ignored by git): the firmware
    built on this PC trusts this CA. Rebuild FAM-GW in Keil afterwards.
  - checks the TLS connection like the board does (tls_test.py)

  Run in PowerShell "as administrator":
    powershell -ExecutionPolicy Bypass -File server\windows\setup-tls.ps1
  Safe to run again: keeps the CA, renews the server certificate.
#>
param([string]$Device = 'TEH-LAB')
$ErrorActionPreference = 'Stop'

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}

$Project = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$TbDir   = 'C:\Program Files (x86)\thingsboard'
$Dir     = 'C:\ProgramData\FireAlarm-Monitor\tls'
$DirFwd  = $Dir -replace '\\', '/'

function Write-Step($n, $t) { Write-Host ''; Write-Host "[$n] $t" }
function Write-Ok($t) { Write-Host "    $t" }

# native programs write progress to stderr; under PowerShell 5.1 that must not stop the script
function Invoke-Native([scriptblock]$Cmd) {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $out = & $Cmd 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $old }
    return $out
}
function Invoke-Ssl([string[]]$A) {
    $out = Invoke-Native { & $script:Ssl @A }
    if ($LASTEXITCODE -ne 0) { throw "openssl $($A[0]) failed:`n$($out -join "`n")" }
    return $out
}

if (-not (Test-Path (Join-Path $TbDir 'conf\thingsboard.yml'))) {
    throw "ThingsBoard not found in $TbDir; run install-server.ps1 first."
}

# ---------------------------------------------------------------- 1 OpenSSL
Write-Step '1/6' 'OpenSSL (from Git for Windows)'
$Ssl = @("$env:ProgramFiles\Git\mingw64\bin\openssl.exe", "$env:ProgramFiles\Git\usr\bin\openssl.exe") |
    Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $Ssl) {
    $c = Get-Command openssl -ErrorAction SilentlyContinue
    if ($c) { $Ssl = $c.Source }
}
if (-not $Ssl) { throw 'openssl.exe not found; it comes with Git for Windows.' }
$env:MSYS_NO_PATHCONV = '1'; $env:MSYS2_ARG_CONV_EXCL = '*'   # keep "/O=..." subjects as they are
Write-Ok ((Invoke-Ssl @('version')) -join ' ')

# ---------------------------------------------------------------- 2 certificates
Write-Step '2/6' 'Certificates (private keys stay on this PC)'
New-Item -ItemType Directory -Force $Dir | Out-Null
& icacls $Dir /inheritance:r /grant:r 'Administrators:(OI)(CI)F' 'SYSTEM:(OI)(CI)F' | Out-Null
Push-Location $Dir
try {
    if (-not (Test-Path 'ca.key')) {
        Invoke-Ssl @('genpkey', '-algorithm', 'EC', '-pkeyopt', 'ec_paramgen_curve:P-256', '-out', 'ca.key') | Out-Null
        Invoke-Ssl @('req', '-x509', '-new', '-key', 'ca.key', '-sha256', '-days', '7300', '-out', 'ca.pem',
            '-subj', '/O=FireAlarm-Monitor/CN=FAM Internal CA',
            '-addext', 'basicConstraints=critical,CA:TRUE',
            '-addext', 'keyUsage=critical,keyCertSign,cRLSign') | Out-Null
        Write-Ok 'new CA created (ca.key: keep a copy somewhere safe and offline)'
    } else {
        Write-Ok 'existing CA kept'
    }

    $ips = @(Get-NetIPAddress -AddressFamily IPv4 |
        Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } |
        Select-Object -ExpandProperty IPAddress)
    $san = 'DNS:fam-server,DNS:localhost,IP:127.0.0.1'
    foreach ($ip in $ips) { $san += ",IP:$ip" }
    $ext = "basicConstraints=CA:FALSE`nkeyUsage=critical,digitalSignature`nextendedKeyUsage=serverAuth`nsubjectAltName=$san`n"
    [IO.File]::WriteAllText((Join-Path $Dir 'server.ext'), $ext, (New-Object Text.ASCIIEncoding))

    Invoke-Ssl @('genpkey', '-algorithm', 'EC', '-pkeyopt', 'ec_paramgen_curve:P-256', '-out', 'server.key') | Out-Null
    Invoke-Ssl @('req', '-new', '-key', 'server.key', '-out', 'server.csr', '-subj', '/O=FireAlarm-Monitor/CN=fam-server') | Out-Null
    Invoke-Ssl @('x509', '-req', '-in', 'server.csr', '-CA', 'ca.pem', '-CAkey', 'ca.key', '-CAcreateserial',
        '-sha256', '-days', '3650', '-out', 'server.crt', '-extfile', 'server.ext') | Out-Null
    $pem = [IO.File]::ReadAllText((Join-Path $Dir 'server.crt')).TrimEnd() + "`n" +
           [IO.File]::ReadAllText((Join-Path $Dir 'ca.pem')).TrimEnd() + "`n"
    [IO.File]::WriteAllText((Join-Path $Dir 'server.pem'), $pem, (New-Object Text.ASCIIEncoding))
    Remove-Item server.csr, server.crt, server.ext -ErrorAction SilentlyContinue
    $v = Invoke-Ssl @('verify', '-CAfile', 'ca.pem', 'server.pem')
    Write-Ok ("server certificate: " + ($v -join ' '))
    Write-Ok "names: $san"
} finally {
    Pop-Location
}

# ---------------------------------------------------------------- 3 ThingsBoard
Write-Step '3/6' 'ThingsBoard: MQTT over TLS on port 8883'
$yml = Join-Path $TbDir 'conf\thingsboard.yml'
$t = [IO.File]::ReadAllText($yml)
$t2 = [regex]::Replace($t, '\$\{MQTT_SSL_ENABLED:[^}]*\}', '${MQTT_SSL_ENABLED:true}')
$t2 = [regex]::Replace($t2, '\$\{MQTT_SSL_PEM_CERT:[^}]*\}', '${MQTT_SSL_PEM_CERT:' + "$DirFwd/server.pem" + '}')
$t2 = [regex]::Replace($t2, '\$\{MQTT_SSL_PEM_KEY:[^}]*\}', '${MQTT_SSL_PEM_KEY:' + "$DirFwd/server.key" + '}')
if ($t2 -ne $t) {
    [IO.File]::WriteAllText($yml, $t2, (New-Object Text.UTF8Encoding $false))
    Write-Ok 'thingsboard.yml updated'
} else {
    Write-Ok 'already set'
}

# ---------------------------------------------------------------- 4 firewall
Write-Step '4/6' 'Firewall: MQTT over TLS 8883 from the local network only'
$rule = 'FAM ThingsBoard MQTT TLS 8883'
if (-not (Get-NetFirewallRule -DisplayName $rule -ErrorAction SilentlyContinue)) {
    New-NetFirewallRule -DisplayName $rule -Direction Inbound -Protocol TCP -LocalPort 8883 `
        -RemoteAddress LocalSubnet -Action Allow -Profile Any | Out-Null
}
Write-Ok 'rule in place'

# ---------------------------------------------------------------- 5 restart
Write-Step '5/6' 'Restarting ThingsBoard (1-3 minutes)'
Restart-Service thingsboard
$t0 = Get-Date; $up = $false
while (-not $up -and ((Get-Date) - $t0).TotalSeconds -lt 600) {
    Start-Sleep 10
    $tc = New-Object Net.Sockets.TcpClient
    try { $tc.Connect('127.0.0.1', 8883); $up = $true } catch { } finally { $tc.Close() }
    if ($up) {      # the web API (used by the check below) comes up after MQTT
        try { Invoke-WebRequest 'http://localhost:8080/login' -UseBasicParsing -TimeoutSec 5 | Out-Null } catch { $up = $false }
    }
}
if (-not $up) {
    Get-Content (Join-Path $TbDir 'logs\thingsboard.log') -Tail 20 | ForEach-Object { Write-Host "    $_" }
    throw 'ThingsBoard is not listening on 8883 after 10 minutes (log lines above).'
}
Write-Ok 'listening on 8883'

# ---------------------------------------------------------------- 6 firmware + check
Write-Step '6/6' 'Firmware CA file and connection check'
$lines = Get-Content (Join-Path $Dir 'ca.pem') | Where-Object { $_ -ne '' }
$h = @(('/* Generated by server/windows/setup-tls.ps1 on ' + $env:COMPUTERNAME + ' - NOT in git.'),
       ' * The CA of this PC''s ThingsBoard; fam_ca_cert.h uses it instead of the default. */',
       '#ifndef FAM_CA_CERT_LOCAL_H', '#define FAM_CA_CERT_LOCAL_H',
       'static const char fam_ca_cert_pem[] =')
$h += $lines | ForEach-Object { '    "' + $_ + '\n"' }
$h += @('    ;', '#endif', '')
$hdr = Join-Path $Project 'firmware\app\fam_ca_cert_local.h'
[IO.File]::WriteAllText($hdr, ($h -join "`r`n"), (New-Object Text.ASCIIEncoding))
Write-Ok "written: firmware\app\fam_ca_cert_local.h"

$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
# ThingsBoard login for the Python helpers: the password saved by harden.ps1, if any
$loginsFile = 'C:\ProgramData\FireAlarm-Monitor\thingsboard_logins.txt'
if (Test-Path $loginsFile) {
    $l = Get-Content $loginsFile | Where-Object { $_ -like 'tenant@thingsboard.org *' } | Select-Object -First 1
    if ($l) { $env:TB_USER = 'tenant@thingsboard.org'; $env:TB_PASS = ($l -split '\s+', 2)[1].Trim() }
}
$out = Invoke-Native { python -X utf8 (Join-Path $Project 'server\tls\tls_test.py') --ca (Join-Path $Dir 'ca.pem') --device $Device }
$out | ForEach-Object { Write-Host "    $_" }
if ($LASTEXITCODE -ne 0) { throw 'TLS check failed (lines above).' }

Write-Host ''
Write-Host '  TLS is ready. Next:'
Write-Host '   1. Keil: Rebuild FAM-GW and Download (the firmware now trusts this PC''s CA)'
Write-Host '   2. Board web page: MQTT port 8883 and tick TLS, then save'
Write-Host '   3. The board log shows: server connected'
Write-Host ''
