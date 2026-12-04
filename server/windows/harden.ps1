<#
  Security clean-up of the ThingsBoard installed by install-server.ps1,
  after setup-tls.ps1 (boards on MQTT over TLS, port 8883):

  1. new random passwords for tenant@thingsboard.org and
     sysadmin@thingsboard.org, saved in
     C:\ProgramData\FireAlarm-Monitor\thingsboard_logins.txt (administrators
     only) and shown once at the end; the other scripts read them from there
  2. deletes the ThingsBoard demo data (Customer A/B/C and their users,
     demo devices, the Thermostats dashboard); FAM devices are kept
  3. plain MQTT 1883 only from this PC itself (simulator); boards must use
     TLS 8883. Its firewall rule is removed. ThingsBoard restarts.

  Run in PowerShell "as administrator":
    powershell -ExecutionPolicy Bypass -File server\windows\harden.ps1
  Safe to run again.
#>
$ErrorActionPreference = 'Stop'

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}

$TbDir      = 'C:\Program Files (x86)\thingsboard'
$SecretDir  = 'C:\ProgramData\FireAlarm-Monitor'
$LoginsFile = Join-Path $SecretDir 'thingsboard_logins.txt'
$Base       = 'http://localhost:8080'
$Tenant     = 'tenant@thingsboard.org'
$Sysadmin   = 'sysadmin@thingsboard.org'

function Write-Step($n, $t) { Write-Host ''; Write-Host "[$n] $t" }
function Write-Ok($t) { Write-Host "    $t" }

function New-Password {
    $chars = [char[]]'ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789'
    $rng = [Security.Cryptography.RandomNumberGenerator]::Create()
    $bytes = New-Object byte[] 16; $rng.GetBytes($bytes)
    return -join ($bytes | ForEach-Object { $chars[$_ % $chars.Length] })
}
function Read-Logins {
    $m = @{}
    if (Test-Path $LoginsFile) {
        foreach ($line in Get-Content $LoginsFile) {
            $p = $line.Trim() -split '\s+', 2
            if ($p.Count -eq 2) { $m[$p[0]] = $p[1] }
        }
    }
    return $m
}
function Save-Logins($m) {
    New-Item -ItemType Directory -Force $SecretDir | Out-Null
    & icacls $SecretDir /inheritance:r /grant:r 'Administrators:(OI)(CI)F' 'SYSTEM:(OI)(CI)F' | Out-Null
    $text = ($m.Keys | Sort-Object | ForEach-Object { "$_ $($m[$_])" }) -join "`r`n"
    [IO.File]::WriteAllText($LoginsFile, $text + "`r`n", (New-Object Text.ASCIIEncoding))
}
function Get-Token($user, $pass) {
    $body = @{ username = $user; password = $pass } | ConvertTo-Json
    try { return (Invoke-RestMethod "$Base/api/auth/login" -Method Post -ContentType 'application/json' -Body $body).token }
    catch { return $null }
}
function Invoke-Tb($method, $path, $token, $body) {
    $h = @{ 'X-Authorization' = "Bearer $token" }
    if ($null -ne $body) {
        return Invoke-RestMethod "$Base$path" -Method $method -Headers $h -ContentType 'application/json' -Body ($body | ConvertTo-Json)
    }
    return Invoke-RestMethod "$Base$path" -Method $method -Headers $h
}

try { Invoke-WebRequest "$Base/login" -UseBasicParsing -TimeoutSec 10 | Out-Null }
catch { throw "ThingsBoard does not answer on $Base; is the service running?" }

# ---------------------------------------------------------------- 1 passwords
Write-Step '1/3' 'New passwords for the ThingsBoard accounts'
$logins = Read-Logins
$shown = @()
foreach ($user in @($Tenant, $Sysadmin)) {
    $default = if ($user -eq $Tenant) { 'tenant' } else { 'sysadmin' }
    if ($logins.ContainsKey($user) -and (Get-Token $user $logins[$user])) {
        Write-Ok "$user : already changed (password in $LoginsFile)"
        continue
    }
    $tok = Get-Token $user $default
    if (-not $tok) {
        throw "Cannot log in as $user with the demo password or the saved one. If you changed it yourself, write '$user <password>' as a line in $LoginsFile and run again."
    }
    $new = New-Password
    Invoke-Tb 'Post' '/api/auth/changePassword' $tok @{ currentPassword = $default; newPassword = $new } | Out-Null
    $logins[$user] = $new
    Save-Logins $logins                    # save after each change, never lose one
    $shown += "$user  /  $new"
    Write-Ok "$user : changed"
}

# ---------------------------------------------------------------- 2 demo data
Write-Step '2/3' 'Removing the ThingsBoard demo data'
$tok = Get-Token $Tenant $logins[$Tenant]
$n = 0
foreach ($c in (Invoke-Tb 'Get' '/api/customers?pageSize=100&page=0' $tok $null).data) {
    if (@('Customer A', 'Customer B', 'Customer C') -contains $c.title) {
        Invoke-Tb 'Delete' "/api/customer/$($c.id.id)" $tok $null | Out-Null; $n++
    }
}
$demoDevices = @('Test Device A1', 'Test Device A2', 'Test Device A3', 'Test Device B1', 'Test Device C1',
                 'DHT11 Demo Device', 'Raspberry Pi Demo Device', 'Thermostat T1', 'Thermostat T2')
foreach ($d in (Invoke-Tb 'Get' '/api/tenant/devices?pageSize=1000&page=0' $tok $null).data) {
    if ($demoDevices -contains $d.name) {
        Invoke-Tb 'Delete' "/api/device/$($d.id.id)" $tok $null | Out-Null; $n++
    }
}
foreach ($d in (Invoke-Tb 'Get' '/api/tenant/dashboards?pageSize=100&page=0' $tok $null).data) {
    if ($d.title -eq 'Thermostats') {
        Invoke-Tb 'Delete' "/api/dashboard/$($d.id.id)" $tok $null | Out-Null; $n++
    }
}
Write-Ok "$n demo items removed"

# ---------------------------------------------------------------- 3 plain MQTT local only
Write-Step '3/3' 'Plain MQTT 1883: this PC only (boards use TLS 8883)'
$yml = Join-Path $TbDir 'conf\thingsboard.yml'
$t = [IO.File]::ReadAllText($yml)
if ($t -notmatch '\$\{MQTT_SSL_ENABLED:true\}') {
    throw 'MQTT over TLS is not on yet: run setup-tls.ps1 first, and move the boards to port 8883.'
}
$t2 = [regex]::Replace($t, '\$\{MQTT_BIND_ADDRESS:[^}]*\}', '${MQTT_BIND_ADDRESS:127.0.0.1}')
Remove-NetFirewallRule -DisplayName 'FAM ThingsBoard MQTT 1883' -ErrorAction SilentlyContinue
if ($t2 -ne $t) {
    [IO.File]::WriteAllText($yml, $t2, (New-Object Text.UTF8Encoding $false))
    Write-Ok 'thingsboard.yml updated; restarting ThingsBoard (1-3 minutes)'
    Restart-Service thingsboard
    $t0 = Get-Date; $up = $false
    while (-not $up -and ((Get-Date) - $t0).TotalSeconds -lt 600) {
        Start-Sleep 10
        try { Invoke-WebRequest "$Base/login" -UseBasicParsing -TimeoutSec 5 | Out-Null; $up = $true } catch { }
    }
    if (-not $up) { throw 'ThingsBoard did not come back within 10 minutes; see its logs folder.' }
} else {
    Write-Ok 'already set'
}
$l = Get-NetTCPConnection -LocalPort 1883 -State Listen -ErrorAction SilentlyContinue | Select-Object -ExpandProperty LocalAddress -Unique
Write-Ok ("1883 listening on: " + ($l -join ', '))

Write-Host ''
if ($shown.Count -gt 0) {
    Write-Host '  NEW ThingsBoard passwords - write them down now (also saved, administrators only, in'
    Write-Host "  $LoginsFile):"
    $shown | ForEach-Object { Write-Host "     $_" }
    Write-Host '  Your browser still has the old login: sign in again with the new password.'
} else {
    Write-Host "  Passwords unchanged (see $LoginsFile)."
}
Write-Host ''
