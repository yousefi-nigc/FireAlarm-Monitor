<#
  HTTPS for the ThingsBoard web pages (dashboard), after setup-tls.ps1.

  - ThingsBoard serves https on the same port 8080, with the certificate
    setup-tls.ps1 made ("fam-server", this PC's IP addresses, localhost)
  - our CA goes into this PC's "Trusted Root Certification Authorities",
    so browsers and the scripts on this PC trust the page
  - a copy of the CA for the operators' PCs: C:\Users\Public\Documents\FAM-CA.crt
    On each operator PC (once): double-click FAM-CA.crt > Install Certificate >
    Local Machine > "Trusted Root Certification Authorities" > Finish.
    Without it the browser warns that the connection is not private.

  Afterwards the address is https://<this PC's IP>:8080 (http no longer works).
  Re-run after setup-tls.ps1 renewed the certificate (e.g. new IP address).

  PowerShell as administrator:
    powershell -ExecutionPolicy Bypass -File server\windows\setup-https.ps1
#>
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'fam-common.ps1')

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}

$TbDir  = 'C:\Program Files (x86)\thingsboard'
$TlsDir = Join-Path $FamSecretDir 'tls'
$TlsFwd = $TlsDir -replace '\\', '/'
foreach ($f in @('ca.pem', 'server.pem', 'server.key')) {
    if (-not (Test-Path (Join-Path $TlsDir $f))) { throw "$TlsDir\$f not found: run setup-tls.ps1 first." }
}

Write-Host ''
Write-Host '[1/4] Our CA in this PC''s trusted root certificates'
$ca = New-Object Security.Cryptography.X509Certificates.X509Certificate2 (Join-Path $TlsDir 'ca.pem')
if (Get-ChildItem Cert:\LocalMachine\Root | Where-Object { $_.Thumbprint -eq $ca.Thumbprint }) {
    Write-Host '    already there'
} else {
    Import-Certificate -FilePath (Join-Path $TlsDir 'ca.pem') -CertStoreLocation Cert:\LocalMachine\Root | Out-Null
    Write-Host "    added: $($ca.Subject)"
}
$pub = 'C:\Users\Public\Documents\FAM-CA.crt'
[IO.File]::WriteAllBytes($pub, $ca.Export([Security.Cryptography.X509Certificates.X509ContentType]::Cert))
Write-Host "    copy for the operators' PCs: $pub"

Write-Host ''
Write-Host '[2/4] ThingsBoard web pages over HTTPS'
$yml = Join-Path $TbDir 'conf\thingsboard.yml'
$t = [IO.File]::ReadAllText($yml)
$t2 = [regex]::Replace($t, '\$\{SSL_ENABLED:[^}]*\}', '${SSL_ENABLED:true}')
$t2 = [regex]::Replace($t2, '\$\{SSL_CREDENTIALS_TYPE:[^}]*\}', '${SSL_CREDENTIALS_TYPE:PEM}')
$t2 = [regex]::Replace($t2, '\$\{SSL_PEM_CERT:[^}]*\}', '${SSL_PEM_CERT:' + "$TlsFwd/server.pem" + '}')
$t2 = [regex]::Replace($t2, '\$\{SSL_PEM_KEY:[^}]*\}', '${SSL_PEM_KEY:' + "$TlsFwd/server.key" + '}')
if ($t2 -ne $t) {
    [IO.File]::WriteAllText($yml, $t2, (New-Object Text.UTF8Encoding $false))
    Write-Host '    thingsboard.yml updated'
} else {
    Write-Host '    already set'
}

Write-Host ''
Write-Host '[3/4] Restarting ThingsBoard (1-3 minutes)'
Restart-Service thingsboard
$base = Wait-Tb 600
if (-not $base) { throw 'ThingsBoard did not come back within 10 minutes; see its logs folder.' }
if ($base -notlike 'https:*') { throw "ThingsBoard answers on $base, not https; see its logs folder." }
Write-Host "    running on $base"

Write-Host ''
Write-Host '[4/4] Check: certificate seen by a client'
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
Set-TbPythonEnv $base
$old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
$out = & python -c "import os,requests; r=requests.get(os.environ['TB_URL']+'/login', timeout=10); print('python (requests) over https:', r.status_code)" 2>&1 | ForEach-Object { "$_" }
$code = $LASTEXITCODE; $ErrorActionPreference = $old
$out | ForEach-Object { Write-Host "    $_" }
if ($code -ne 0) { throw 'The https check from Python failed (lines above).' }

$ips = Get-NetIPAddress -AddressFamily IPv4 |
    Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' } |
    Select-Object -ExpandProperty IPAddress
Write-Host ''
Write-Host '  HTTPS is on. Dashboard addresses:'
Write-Host '     on this PC:            https://localhost:8080'
foreach ($ip in $ips) { Write-Host "     from the office LAN:   https://${ip}:8080" }
Write-Host "  On each operator PC install $pub once (see the top of this script)."
Write-Host ''
