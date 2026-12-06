<#
tests/launcher/ps.ps1 -Root REPO -Out DIR -Mirror URL - the Windows half
of tests/launcher (run.sh starts it under pwsh, natively or in a
container, once the fake mirror under out/test-launcher/mirror holds
0.1.9-rc.9, 0.1.9-rc.10, 0.1.9 and 0.1.10): install.ps1 and trinix.ps1
parse; install.ps1 installs 0.1.9-rc.9 into LOCALAPPDATA\trinix;
`trinix update` says when it is the newest, takes rc.10, refuses an
archive that does not match SHA256SUMS, takes 0.1.9 and 0.1.10, leaves
the disk and the old release alone, and changes nothing for a launcher
the installer did not put in place. Every path is under DIR.
#>
param([string]$Root, [string]$Out, [string]$Mirror)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$script:fail = 0
function Ok([string]$m) { Write-Output "ok   launcher: ps: $m" }
function Bad([string]$m, [string]$log = '') {
    Write-Output "FAIL launcher: ps: $m"
    if ($log) { $log -split "`n" | ForEach-Object { Write-Output "    $_" } }
    $script:fail = 1
}

$launcher = Join-Path $Root 'emulator/launcher'
foreach ($n in 'trinix.ps1', 'install.ps1') {
    $tokens = $null; $errors = $null
    [void][Management.Automation.Language.Parser]::ParseFile((Join-Path $launcher $n), [ref]$tokens, [ref]$errors)
    if ($errors.Count -eq 0) { Ok "$n parses" } else { Bad "$n does not parse" ($errors | Out-String) }
}

if (Test-Path -LiteralPath $Out) { Remove-Item -Recurse -Force -LiteralPath $Out }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$dist = Join-Path $Root 'out/test-launcher/mirror/dist'
$env:TRINIX_MIRROR = $Mirror
$env:TRINIX_DOWNLOADS = "$Mirror/dist"
$env:LOCALAPPDATA = Join-Path $Out 'local'
$env:PROCESSOR_ARCHITECTURE = 'AMD64'
$env:PROCESSOR_ARCHITEW6432 = $null
$env:TRINIX_NO_INIT = '1'
$env:TRINIX_PREFIX = $null
$env:TRINIX_VERSION = $null
$prefix = Join-Path $env:LOCALAPPDATA 'trinix'
$cmdFile = Join-Path (Join-Path $prefix 'bin') 'trinix.cmd'
$disk = Join-Path (Join-Path $prefix 'trivm') 'disk.img'
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $disk) | Out-Null
$bytes = New-Object byte[] 65536
(New-Object Random).NextBytes($bytes)
[IO.File]::WriteAllBytes($disk, $bytes)
$diskHash = (Get-FileHash -LiteralPath $disk).Hash
$pwsh = (Get-Process -Id $PID).Path

function Latest([string]$v) { [IO.File]::WriteAllText((Join-Path $dist 'latest'), "$v`n") }
# the release bin\trinix.cmd runs
function Current {
    if (-not (Test-Path -LiteralPath $cmdFile)) { return '' }
    $t = [IO.File]::ReadAllText($cmdFile)
    if ($t -match '-File "(.*)[\\/]trinix\.ps1" %\* & exit /b\r\n$') { return (Split-Path -Leaf $Matches[1]) }
    return "(not understood: $t)"
}
# current still points at $v, the disk as it was, no half-installed ones
function Same([string]$v) {
    return (Current) -eq $v -and (Get-FileHash -LiteralPath $disk).Hash -eq $diskHash -and
        -not (Get-ChildItem -LiteralPath $prefix -Filter '*.new')
}
# trinix.ps1 ARGS in a PowerShell of its own (it exits): its status, its output in $script:said
function Trinix([string]$ps1, [string[]]$a) {
    $ErrorActionPreference = 'Continue'
    $script:said = (& $pwsh -NoProfile -NonInteractive -File $ps1 @a 2>&1 | ForEach-Object { "$_" }) -join "`n"
    return $LASTEXITCODE
}
function Installed { return Join-Path (Join-Path $prefix (Current)) 'trinix.ps1' }

# install.ps1
Latest '0.1.9-rc.9'
try {
    $log = & (Join-Path $launcher 'install.ps1') 2>&1 | Out-String
    if ((Same '0.1.9-rc.9') -and (Test-Path -LiteralPath (Join-Path $prefix '0.1.9-rc.9/trinix.ps1'))) {
        Ok "install.ps1 installs 0.1.9-rc.9"
    } else { Bad "install.ps1" $log }
} catch { Bad "install.ps1: $_" }

$rc = Trinix (Installed) @('update')
if ($rc -eq 0 -and (Same '0.1.9-rc.9') -and $said -match 'trinix 0\.1\.9-rc\.9 is the newest release' -and $said -match 'sysupdate updates the base') {
    Ok "update: the newest already, says so"
} else { Bad "update when the newest (exit $rc)" $said }

Latest '0.1.9-rc.10'
$rc = Trinix (Installed) @('update')
if ($rc -eq 0 -and (Same '0.1.9-rc.10') -and (Test-Path -LiteralPath (Join-Path $prefix '0.1.9-rc.9/trinix.ps1')) -and
    $said -match 'updating trinix 0\.1\.9-rc\.9 to 0\.1\.9-rc\.10' -and $said -match 'sysupdate') {
    Ok "update: rc.9 to rc.10 (bin\trinix.cmd rewritten), the old one and the disk stay"
} else { Bad "update to rc.10 (exit $rc)" $said }
$rc = Trinix (Installed) @('update', '-Version', '0.1.9-rc.9')
if ($rc -eq 0 -and (Same '0.1.9-rc.10') -and $said -match 'not newer') { Ok "update -Version: an older one is not taken" }
else { Bad "update -Version older (exit $rc)" $said }

# an archive that does not match SHA256SUMS
Latest '0.1.9'
$zip = Join-Path $dist '0.1.9/trinix-0.1.9-windows-x86_64.zip'
Copy-Item -LiteralPath $zip -Destination "$zip.good"
[IO.File]::AppendAllText($zip, 'x')
$rc = Trinix (Installed) @('update')
if ($rc -ne 0 -and (Same '0.1.9-rc.10') -and -not (Test-Path -LiteralPath (Join-Path $prefix '0.1.9')) -and
    $said -match 'does not match SHA256SUMS: not installing') {
    Ok "update: an archive that does not match SHA256SUMS refused"
} else { Bad "update with a bad archive (exit $rc)" $said }
Move-Item -Force -LiteralPath "$zip.good" -Destination $zip

$rc = Trinix (Installed) @('update')
if ($rc -eq 0 -and (Same '0.1.9')) { Ok "update: rc.10 to the release, 0.1.9" } else { Bad "update to 0.1.9 (exit $rc)" $said }
$rc = Trinix (Installed) @('update', '-Version', '0.1.9-rc.10')
if ($rc -eq 0 -and (Same '0.1.9') -and $said -match 'not newer') { Ok "update -Version: a release candidate is older than its release" }
else { Bad "update -Version rc after the release (exit $rc)" $said }
Latest '0.1.10'
$rc = Trinix (Installed) @('update')
if ($rc -eq 0 -and (Same '0.1.10')) { Ok "update: 0.1.9 to 0.1.10" } else { Bad "update to 0.1.10 (exit $rc)" $said }

# a launcher the installer did not put in place
$loose = Join-Path $Out 'loose/trinix-0.1.9'
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $loose) | Out-Null
Copy-Item -Recurse -LiteralPath (Join-Path $prefix '0.1.9') -Destination $loose
$before = (Get-ChildItem -Recurse -LiteralPath (Split-Path -Parent $loose) | ForEach-Object FullName) -join "`n"
$rc = Trinix (Join-Path $loose 'trinix.ps1') @('update')
$after = (Get-ChildItem -Recurse -LiteralPath (Split-Path -Parent $loose) | ForEach-Object FullName) -join "`n"
if ($rc -eq 0 -and (Same '0.1.10') -and $before -eq $after -and $said -match 'trinix 0\.1\.10 is out' -and
    $said -match 'nothing changed' -and $said -match 'install\.ps1') {
    Ok "update from an unpacked archive: says what is new, changes nothing"
} else { Bad "update from an unpacked archive (exit $rc)" $said }

exit $script:fail
