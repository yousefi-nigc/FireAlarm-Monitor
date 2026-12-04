<#
  Builds the OFFLINE installation bundle for a company server that has no
  internet. Run it on a PC WITH internet (not on the company server):

    powershell -ExecutionPolicy Bypass -File server\windows\make-offline-bundle.ps1 [-Out C:\FAM-Offline]

  Result: <Out>\FAM-Server-Offline-<date>-<commit>.zip (about 1 GB) with
    FireAlarm-Monitor\                 the project (committed state of this clone)
      server\windows\downloads\        Java, Python, VC++ runtime, PostgreSQL,
                                       ThingsBoard, Git (for OpenSSL)
      server\windows\downloads\wheels\ Python packages for the helper scripts
    SHA256SUMS.txt                     checksums of every file
    INSTALL-FA.md                      installation guide (Persian)

  On the company server: unzip, then run FireAlarm-Monitor\server\windows\install-all.ps1
  as administrator. Nothing is downloaded there.

  Installers are kept in server\windows\downloads of this clone (ignored by
  git), so building again later only downloads what is missing.
#>
param(
    [string]$Out = 'C:\FAM-Offline',
    [switch]$NoZip
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'fam-common.ps1')
$ProgressPreference = 'SilentlyContinue'

$Project = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Cache   = Join-Path $PSScriptRoot 'downloads'
$env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')

function Write-Step($n, $t) { Write-Host ''; Write-Host "[$n] $t" }
function Write-Ok($t) { Write-Host "    $t" }
function Invoke-Native([scriptblock]$Cmd) {
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    try { $o = & $Cmd 2>&1 | ForEach-Object { "$_" } } finally { $ErrorActionPreference = $old }
    return $o
}

# ---------------------------------------------------------------- 1 project
Write-Step '1/5' 'Project files (committed state)'
$commit = (Invoke-Native { git -C $Project rev-parse --short HEAD }) | Select-Object -First 1
if ($LASTEXITCODE -ne 0) { throw 'git not found or not a git clone: the bundle is made from the committed project.' }
$dirty = Invoke-Native { git -C $Project status --porcelain --untracked-files=no }
if ($dirty) { Write-Host '    WARNING: uncommitted changes are NOT in the bundle:' -ForegroundColor Yellow; $dirty | ForEach-Object { Write-Host "      $_" } }
$name = "FAM-Server-Offline-$(Get-Date -Format 'yyyyMMdd')-$commit"
$dir  = Join-Path $Out $name
Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $dir | Out-Null
$tmpZip = Join-Path $Out "$name-src.zip"
Invoke-Native { git -C $Project archive --format=zip -o $tmpZip HEAD } | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'git archive failed' }
$proj = Join-Path $dir 'FireAlarm-Monitor'
Expand-Archive $tmpZip $proj
Remove-Item $tmpZip
Write-Ok "commit $commit -> $proj"

# ---------------------------------------------------------------- 2 installers
Write-Step '2/5' 'Installers'
New-Item -ItemType Directory -Force $Cache | Out-Null
$dl = Join-Path $proj 'server\windows\downloads'
New-Item -ItemType Directory -Force $dl | Out-Null
foreach ($key in @('jdk', 'python', 'vcredist', 'pg', 'tb', 'git')) {
    $f = $FamInstallers[$key]
    $cached = Join-Path $Cache $f.Name
    if (-not (Test-Path $cached)) {
        Write-Host "    downloading $($f.Name) ..."
        Invoke-WebRequest $f.Url -OutFile "$cached.part" -UseBasicParsing
        Move-Item "$cached.part" $cached -Force
    }
    if ($cached -match '\.(exe|msi)$') {
        $sig = Get-AuthenticodeSignature $cached
        if ($sig.Status -ne 'Valid') { Remove-Item $cached; throw "$($f.Name): signature $($sig.Status); deleted, run again" }
        $who = ($sig.SignerCertificate.Subject -split ',')[0]
    } else {
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $z = [IO.Compression.ZipFile]::OpenRead($cached)
        $ok = [bool]($z.Entries | Where-Object { $_.FullName -like 'thingsboard/install.bat' })
        $z.Dispose()
        if (-not $ok) { Remove-Item $cached; throw "$($f.Name) is not a ThingsBoard Windows package; deleted, run again" }
        $who = 'zip checked'
    }
    Copy-Item $cached $dl
    Write-Ok ("{0,-40} {1,6} MB  {2}" -f $f.Name, [math]::Round((Get-Item $cached).Length / 1MB), $who)
}

# ---------------------------------------------------------------- 3 python packages
Write-Step '3/5' "Python packages for Python 3.12 / Windows x64: $($FamPyPackages -join ', ')"
$wh = Join-Path $dl 'wheels'
New-Item -ItemType Directory -Force $wh | Out-Null
$o = Invoke-Native { python -m pip download --quiet --disable-pip-version-check --only-binary=:all: --platform win_amd64 `
                         --python-version 3.12 --implementation cp --dest $wh @FamPyPackages }
if ($LASTEXITCODE -ne 0) { throw "pip download failed:`n$($o -join "`n")" }
Get-ChildItem $wh | ForEach-Object { Write-Ok $_.Name }

# ---------------------------------------------------------------- 4 guide and checksums
Write-Step '4/5' 'Guide and checksums'
$guide = Join-Path $proj 'docs\07-server-install.md'
if (Test-Path $guide) { Copy-Item $guide (Join-Path $dir 'INSTALL-FA.md') }
$sums = Get-ChildItem $dir -Recurse -File | Sort-Object FullName | ForEach-Object {
    '{0}  {1}' -f (Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower(), $_.FullName.Substring($dir.Length + 1)
}
$sums | Set-Content (Join-Path $dir 'SHA256SUMS.txt') -Encoding ascii
$mb = [math]::Round(((Get-ChildItem $dir -Recurse -File | Measure-Object Length -Sum).Sum) / 1MB)
Write-Ok "$(@($sums).Count) files, $mb MB"

# ---------------------------------------------------------------- 5 zip
if ($NoZip) {
    Write-Step '5/5' 'Zip skipped (-NoZip)'
    Write-Host ''; Write-Host "  Bundle folder: $dir"; Write-Host ''
    return
}
Write-Step '5/5' 'Zip (a few minutes)'
$zip = Join-Path $Out "$name.zip"
Remove-Item $zip -ErrorAction SilentlyContinue
Add-Type -AssemblyName System.IO.Compression.FileSystem
[IO.Compression.ZipFile]::CreateFromDirectory($dir, $zip, [IO.Compression.CompressionLevel]::Fastest, $true)
$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
Set-Content "$zip.sha256" "$hash  $name.zip" -Encoding ascii
Get-ChildItem $dir -Force | Remove-Item -Recurse -Force     # staging folder: the zip has everything
Write-Ok ("{0}  ({1} MB)" -f $zip, [math]::Round((Get-Item $zip).Length / 1MB))
Write-Ok "SHA256 $hash"
Write-Host ''
Write-Host '  Copy the zip (and the .sha256 file) to the company server, unzip it, and run'
Write-Host "  $name\FireAlarm-Monitor\server\windows\install-all.ps1 as administrator."
Write-Host ''
