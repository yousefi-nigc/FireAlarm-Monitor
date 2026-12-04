# Shared helpers for the server\windows scripts:  . (Join-Path $PSScriptRoot 'fam-common.ps1')
# ThingsBoard may answer on http or, after setup-https.ps1, on https (same port 8080).

[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

$FamSecretDir  = 'C:\ProgramData\FireAlarm-Monitor'
$FamLoginsFile = Join-Path $FamSecretDir 'thingsboard_logins.txt'

# The ThingsBoard address that answers right now, or $null.
function Get-TbBase {
    foreach ($u in @('https://localhost:8080', 'http://localhost:8080')) {
        try { Invoke-WebRequest "$u/login" -UseBasicParsing -TimeoutSec 5 | Out-Null; return $u } catch { }
    }
    return $null
}

# Wait until ThingsBoard answers; returns its address or $null after $Seconds.
function Wait-Tb([int]$Seconds = 600) {
    $t0 = Get-Date
    while (((Get-Date) - $t0).TotalSeconds -lt $Seconds) {
        $b = Get-TbBase
        if ($b) { return $b }
        Start-Sleep 10
    }
    return $null
}

# Environment for the Python helpers: address, our CA for https, tenant login saved by harden.ps1.
function Set-TbPythonEnv([string]$Base) {
    if ($Base) { $env:TB_URL = $Base }
    if ($Base -like 'https:*') { $env:REQUESTS_CA_BUNDLE = Join-Path $FamSecretDir 'tls\ca.pem' }
    if (Test-Path $FamLoginsFile) {
        $l = Get-Content $FamLoginsFile | Where-Object { $_ -like 'tenant@thingsboard.org *' } | Select-Object -First 1
        if ($l) { $env:TB_USER = 'tenant@thingsboard.org'; $env:TB_PASS = ($l -split '\s+', 2)[1].Trim() }
    }
}
