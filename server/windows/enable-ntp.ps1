<#
  Makes this Windows PC an NTP time server for the FAM-GW boards on the local
  network (the board's "NTP server" field = this PC's IP address).

  - turns on the Windows Time service's NTP server and marks this PC as a
    reliable time source (it keeps syncing its own clock from the internet
    as before, when it has internet)
  - Windows Time service starts automatically
  - firewall: UDP 123 in, from the local network only

  Run in PowerShell "as administrator":
    powershell -ExecutionPolicy Bypass -File server\windows\enable-ntp.ps1
  Safe to run again.
#>
$ErrorActionPreference = 'Stop'

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Run PowerShell as administrator (right-click > Run as administrator).'
}

Write-Host ''
Write-Host '[1/3] Windows Time: NTP server on'
$base = 'HKLM:\SYSTEM\CurrentControlSet\Services\W32Time'
Set-ItemProperty "$base\TimeProviders\NtpServer" -Name Enabled -Value 1 -Type DWord
Set-ItemProperty "$base\Config" -Name AnnounceFlags -Value 5 -Type DWord   # reliable time source
Set-Service w32time -StartupType Automatic
Restart-Service w32time -Force
Start-Sleep 2
& w32tm /config /update | Out-Null
Write-Host '    done'

Write-Host ''
Write-Host '[2/3] Firewall: UDP 123 from the local network only'
$rule = 'FAM NTP server 123'
if (-not (Get-NetFirewallRule -DisplayName $rule -ErrorAction SilentlyContinue)) {
    New-NetFirewallRule -DisplayName $rule -Direction Inbound -Protocol UDP -LocalPort 123 `
        -RemoteAddress LocalSubnet -Action Allow -Profile Any | Out-Null
}
Write-Host '    rule in place'

Write-Host ''
Write-Host '[3/3] Check: ask this PC for the time over NTP'
$out = & w32tm /stripchart /computer:127.0.0.1 /samples:1 /dataonly 2>&1
$ok = ($out -join "`n") -match '\d\d:\d\d:\d\d, *[+-]'
$out | Select-Object -Last 2 | ForEach-Object { Write-Host "    $_" }
if (-not $ok) { throw 'The NTP server did not answer; see the lines above.' }

$ips = Get-NetIPAddress -AddressFamily IPv4 |
    Where-Object { $_.IPAddress -notlike '127.*' -and $_.IPAddress -notlike '169.254.*' -and $_.PrefixOrigin -ne 'WellKnown' } |
    Select-Object -ExpandProperty IPAddress
Write-Host ''
Write-Host '  NTP server is running.'
Write-Host "  On the board's web page set 'NTP server' to this PC's IP (the one like 192.168.1.x): $($ips -join ', ')"
Write-Host "  The board's debug log then shows: time synchronised"
Write-Host ''
