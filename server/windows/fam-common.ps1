# Shared helpers for the server\windows scripts:  . (Join-Path $PSScriptRoot 'fam-common.ps1')
# ThingsBoard may answer on http or, after setup-https.ps1, on https (same port 8080).

[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

$FamSecretDir  = 'C:\ProgramData\FireAlarm-Monitor'
$FamLoginsFile = Join-Path $FamSecretDir 'thingsboard_logins.txt'
$FamBoardCaFile = 'C:\Users\Public\Documents\FAM-CA-board.txt'

# Text copy of this server's CA for the boards' web page (paste into "server certificate").
# Not secret: it is the public certificate, the private key stays in the tls folder.
function Write-FamBoardCa {
    $src = Join-Path $FamSecretDir 'tls\ca.pem'
    if (-not (Test-Path $src)) { return $false }
    $lines = Get-Content $src | Where-Object { $_ -ne '' }
    [IO.File]::WriteAllText($FamBoardCaFile, (($lines -join "`r`n") + "`r`n"), (New-Object Text.ASCIIEncoding))
    return $true
}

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

# Everything install-server.ps1 downloads (make-offline-bundle.ps1 fetches the same list).
$FamTbVersion = '3.9.1'
$FamInstallers = @{
    jdk      = @{ Name = 'OpenJDK17-jdk-x64.msi';               Url = 'https://api.adoptium.net/v3/installer/latest/17/ga/windows/x64/jdk/hotspot/normal/eclipse' }
    python   = @{ Name = 'python-3.12.10-amd64.exe';            Url = 'https://www.python.org/ftp/python/3.12.10/python-3.12.10-amd64.exe' }
    vcredist = @{ Name = 'vc_redist.x64.exe';                   Url = 'https://aka.ms/vs/17/release/vc_redist.x64.exe' }
    pg       = @{ Name = 'postgresql-16.11-1-windows-x64.exe';  Url = 'https://get.enterprisedb.com/postgresql/postgresql-16.11-1-windows-x64.exe' }
    tb       = @{ Name = "thingsboard-windows-$FamTbVersion.zip";  Url = "https://github.com/thingsboard/thingsboard/releases/download/v$FamTbVersion/thingsboard-windows-$FamTbVersion.zip" }
    git      = @{ Name = 'Git-2.56.1.2-64-bit.exe';             Url = 'https://github.com/git-for-windows/git/releases/download/v2.56.1.windows.2/Git-2.56.1.2-64-bit.exe' }
}
# Python packages for the helper scripts; make-offline-bundle.ps1 puts their wheels in downloads\wheels
$FamPyPackages = @('paho-mqtt==2.1.0', 'requests')
