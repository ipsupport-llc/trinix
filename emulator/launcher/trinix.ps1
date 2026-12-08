<#
.SYNOPSIS
    trinix: run trinix on the trivm emulator, on Windows.

.DESCRIPTION
    trinix [run] [-Machine trivm|riscv64] [-Cpus N] [-NoNet] [-Forward H:G[,H:G]] [-Disk FILE]
        boots trinix from its disk (4 harts and the network by default).
        Ctrl-] leaves the emulator; `shutdown` inside powers off.
    trinix init [-Machine M] [-From FILE|URL] [-Force]
        puts a disk image in place: a .img, a .img.gz or a .zip holding
        one, from a file or a URL (by default this release's image:
        $env:TRINIX_DOWNLOADS\VERSION\FILE, https://trinixos.com/get); from a URL the SHA256SUMS beside it,
        when there is one, must name it with the same SHA-256.
    trinix grow [-Machine M] [-Inodes N] [-Blocks N]
        makes the disk bigger, its files kept: more inodes (by default as
        many as a new disk has, 19683 on trivm, 16384 on riscv64; older
        disks have 2187 or 4096) and, with -Blocks, more blocks. With
        trinix shut down; the disk is grown in a copy that then takes its
        place, so an interrupted grow leaves it as it was.
    trinix where [-Machine M]
        the emulator, the firmware and the disk this would use.
    trinix clean [-Yes] [-OldDisks]
        what can go, and the room it takes: earlier releases beside this
        one (PREFIX\VERSION, all but this one and the one
        PREFIX\bin\trinix.cmd runs) and copies an interrupted grow left
        (disk.img.grow); with -OldDisks also the disks set aside as
        disk.img.old (a file system an older trinix wrote: your files may
        be on them). It only lists; -Yes removes. This release and the
        disks in use are never touched.
    trinix update [-Version V]
        the newest release of the emulator and this launcher
        ($env:TRINIX_MIRROR/dist/latest, https://mirror.trinixos.com; or
        V), when it is newer than this one (X.Y.Z-rc.N < X.Y.Z <
        X.Y.Z+1): fetched through $env:TRINIX_DOWNLOADS, checked against
        SHA256SUMS as the installer checks it, and put beside this one,
        which stays, as the installer does (PREFIX\VERSION, then
        PREFIX\bin\trinix.cmd runs it). A launcher the installer did not
        put there (an unpacked archive) only says what is new. The disks
        stay; inside trinix, `sysupdate` updates the base.

    The emulator (trivm.exe) and the firmware (bios.trx for trivm,
    bios.elf for riscv64; beside this script or in firmware\) come with
    the release. Disks live in %LOCALAPPDATA%\trinix\<machine>\disk.img
    and are kept across runs. trinix.cmd runs this script whatever the
    execution policy.

    Written for Windows PowerShell 5.1, which every Windows 10 and 11 has.
#>
param(
    [Parameter(Position = 0)][ValidateSet('run', 'init', 'where', 'update', 'grow', 'clean', 'help')][string]$Command = 'run',
    [ValidateSet('trivm', 'riscv64')][string]$Machine = 'trivm',
    [int]$Cpus = 4,
    [switch]$NoNet,
    [string[]]$Forward = @(),
    [string]$Disk = '',
    [string]$From = '',
    [switch]$Force,
    [string]$Version = '',
    [long]$Inodes = 0,
    [long]$Blocks = 0,
    [switch]$Yes,
    [switch]$OldDisks
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'      # Invoke-WebRequest is far slower with its progress bar
# Windows PowerShell 5.1 may offer only TLS 1.0 by default; the mirror wants 1.2
[Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

function Fail([string]$Message) {
    [Console]::Error.WriteLine("trinix: $Message")
    exit 1
}

#--- shared: the same text in install.ps1 and trinix.ps1, but for the indent (tests/launcher checks) ---
$site = if ($env:TRINIX_DOWNLOADS) { $env:TRINIX_DOWNLOADS.TrimEnd('/') } else { 'https://trinixos.com/get' }
$mirror = if ($env:TRINIX_MIRROR) { $env:TRINIX_MIRROR.TrimEnd('/') } else { 'https://mirror.trinixos.com' }

function Say([string]$m) { [Console]::Error.WriteLine("trinix: $m") }

function Fetch([string]$url, [string]$file) {
    try { Invoke-WebRequest -UseBasicParsing -UserAgent 'trinix-install' -Uri $url -OutFile $file }
    catch { Fail "cannot fetch $url ($($_.Exception.Message))" }
}

# the build for this machine: x86_64 or arm64
function Get-HostArch {
    $a = switch ($env:PROCESSOR_ARCHITECTURE) {
        'AMD64' { 'x86_64' }
        'ARM64' { 'arm64' }
        default { Fail "no trinix build for $($env:PROCESSOR_ARCHITECTURE)" }
    }
    # an x64 PowerShell on ARM64 Windows says AMD64: the machine says what it is
    if ($env:PROCESSOR_ARCHITEW6432 -eq 'ARM64') { $a = 'arm64' }
    return $a
}

# $ver, the newest release when it is empty
function Get-ReleaseVersion([string]$ver, [string]$tmp) {
    if (-not $ver) {
        $f = Join-Path $tmp 'latest'
        Fetch "$mirror/dist/latest" $f
        $ver = (Get-Content -Raw -LiteralPath $f).Trim()
    }
    if ($ver -notmatch '^\d+\.\d+\.\d+(-rc\.\d+)?$') { Fail "not a version: $ver" }
    return $ver
}

# release $ver for windows-$arch into $tmp, checked against SHA256SUMS: its path
function Get-Release([string]$ver, [string]$arch, [string]$tmp) {
    $name = "trinix-$ver-windows-$arch"
    $sums = Join-Path $tmp 'SHA256SUMS'
    Fetch "$mirror/dist/$ver/SHA256SUMS" $sums
    Say "the release's signature NOT checked (no minisign here): the archive is checked against SHA256SUMS from the same server"
    $want = $null
    foreach ($line in Get-Content -LiteralPath $sums) {
        $f = $line -split '\s+', 2
        if ($f.Count -eq 2 -and ($f[1] -eq "$name.zip" -or $f[1] -eq "*$name.zip")) { $want = $f[0].ToLower() }
    }
    if (-not $want) { Fail "$name.zip is not in the release's SHA256SUMS" }
    $zip = Join-Path $tmp "$name.zip"
    Fetch "$site/$ver/$name.zip" $zip
    $got = (Get-FileHash -Algorithm SHA256 -LiteralPath $zip).Hash.ToLower()
    if ($got -ne $want) { Fail "$name.zip does not match SHA256SUMS: not installing" }
    Say "SHA-256 checked against SHA256SUMS"
    return $zip
}

# unpack it into $prefix\$ver and point bin\trinix.cmd at its launcher: that folder
function Install-Release([string]$zip, [string]$ver, [string]$prefix) {
    $name = [IO.Path]::GetFileNameWithoutExtension($zip)
    $bin = Join-Path $prefix 'bin'
    $dest = Join-Path $prefix $ver
    $new = "$dest.new"
    New-Item -ItemType Directory -Force -Path $prefix, $bin | Out-Null
    if (Test-Path -LiteralPath $new) { Remove-Item -Recurse -Force -LiteralPath $new }
    Expand-Archive -LiteralPath $zip -DestinationPath $new
    if (-not (Test-Path -LiteralPath (Join-Path (Join-Path $new $name) 'trinix.ps1'))) { Fail "the archive has no launcher" }
    if (Test-Path -LiteralPath $dest) { Remove-Item -Recurse -Force -LiteralPath $dest }
    Move-Item -LiteralPath (Join-Path $new $name) -Destination $dest
    Remove-Item -Recurse -Force -LiteralPath $new
    # bin\trinix.cmd: the current release's launcher, whatever the execution
    # policy; one line, so a cmd.exe that runs `trinix update` reads no more
    # of the file once it is rewritten
    $ps1 = Join-Path $dest 'trinix.ps1'
    $cmd = "@powershell -NoProfile -ExecutionPolicy Bypass -File `"$ps1`" %* & exit /b`r`n"
    [IO.File]::WriteAllText((Join-Path $bin 'trinix.cmd'), $cmd, [Text.Encoding]::ASCII)
    return $dest
}
#--- end of the shared part ---

$Here = $PSScriptRoot
$Data = Join-Path $env:LOCALAPPDATA 'trinix'

# the emulator: trivm.exe beside this script ($env:TRINIX_EMULATOR for tests)
function Get-Emulator {
    if ($env:TRINIX_EMULATOR) { return $env:TRINIX_EMULATOR }
    $p = Join-Path $Here 'trivm.exe'
    if (-not (Test-Path -LiteralPath $p)) { Fail "no trivm.exe beside $PSCommandPath" }
    return $p
}

function Get-Firmware {
    $name = if ($Machine -eq 'riscv64') { 'bios.elf' } else { 'bios.trx' }
    foreach ($dir in @($Here, (Join-Path $Here 'firmware'))) {
        $p = Join-Path $dir $name
        if (Test-Path -LiteralPath $p) { return $p }
    }
    Fail "no firmware $name beside $PSCommandPath or in its firmware folder"
}

function Get-DiskPath {
    if ($Disk) { return $Disk }
    return Join-Path (Join-Path $Data $Machine) 'disk.img'
}

# --- init: a disk image in place ---

function Expand-Gzip([string]$Source, [string]$Target) {
    $in = [IO.File]::OpenRead($Source)
    try {
        $gz = New-Object IO.Compression.GZipStream($in, [IO.Compression.CompressionMode]::Decompress)
        $out = [IO.File]::Create($Target)
        try { $gz.CopyTo($out) } finally { $out.Dispose(); $gz.Dispose() }
    } finally { $in.Dispose() }
}

function Install-Image([string]$Source, [string]$Name, [string]$Target) {
    $tmp = "$Target.new"
    if (Test-Path -LiteralPath $tmp) { Remove-Item -LiteralPath $tmp -Force }
    if ($Name -match '\.img\.gz$') {
        Expand-Gzip $Source $tmp
    } elseif ($Name -match '\.zip$') {
        # the one .img entry, read straight into place: nothing of the
        # archive is unpacked anywhere else (no entry can reach out of a folder)
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zip = [IO.Compression.ZipFile]::OpenRead($Source)
        try {
            $imgs = @($zip.Entries | Where-Object { $_.FullName -match '\.img$' })
            if ($imgs.Count -ne 1) { Fail "$Name holds $($imgs.Count) .img files, not one" }
            $in = $imgs[0].Open()
            $out = [IO.File]::Create($tmp)
            try { $in.CopyTo($out) } finally { $out.Dispose(); $in.Dispose() }
        } finally { $zip.Dispose() }
    } elseif ($Name -match '\.img$') {
        Copy-Item -LiteralPath $Source -Destination $tmp
    } else {
        Fail "$Name is not a .img, .img.gz or .zip"
    }
    Move-Item -LiteralPath $tmp -Destination $Target -Force      # whole, or not at all
}

# the SHA-256 that the SHA256SUMS beside a URL gives its file, or '' without one
function Get-ExpectedHash([string]$Url) {
    $base = $Url.Substring(0, $Url.LastIndexOf('/') + 1)
    $name = $Url.Substring($Url.LastIndexOf('/') + 1)
    try { $sums = (Invoke-WebRequest -UseBasicParsing -Uri ($base + 'SHA256SUMS')).Content }
    catch { return '' }
    if ($sums -is [byte[]]) { $sums = [Text.Encoding]::UTF8.GetString($sums) }
    foreach ($line in ($sums -split "`n")) {
        $w = $line.Trim() -split '\s+\*?'
        if ($w.Count -eq 2 -and $w[1] -eq $name) { return $w[0].ToLower() }
    }
    Fail "SHA256SUMS at $base does not name $name"
}

function Invoke-Init {
    $target = Get-DiskPath
    if ((Test-Path -LiteralPath $target) -and -not $Force) {
        Fail "$target is there already: your files are on it (-Force to replace it)"
    }
    if (-not $From) {
        foreach ($n in @("trinix-$Machine.img.gz", "trinix-$Machine.img")) {    # an image the release brought
            $p = Join-Path (Join-Path $Here 'images') $n
            if (Test-Path -LiteralPath $p) { $From = $p; break }
        }
        $vf = Join-Path $Here 'VERSION'
        if (-not $From -and (Test-Path -LiteralPath $vf)) {      # this release's image on the mirror
            $v = (Get-Content -LiteralPath $vf -TotalCount 1).Trim()
            $From = "$site/$v/trinix-$v-$Machine.img.gz"
        }
        if (-not $From) { Fail "no image to start from: give -From FILE or URL (releases: https://trinixos.com)" }
    }
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
    if ($From -match '^https?://') {
        $name = $From.Substring($From.LastIndexOf('/') + 1)
        $dl = Join-Path ([IO.Path]::GetTempPath()) ("trinix-" + [guid]::NewGuid() + "-" + $name)
        try {
            Write-Host "trinix: fetching $From"
            Invoke-WebRequest -UseBasicParsing -Uri $From -OutFile $dl
            $want = Get-ExpectedHash $From
            if ($want) {
                $got = (Get-FileHash -Algorithm SHA256 -LiteralPath $dl).Hash.ToLower()
                if ($got -ne $want) { Fail "$name has SHA-256 $got, SHA256SUMS says $want" }
                Write-Host "trinix: SHA-256 checked against SHA256SUMS"
            } elseif (Test-Path -LiteralPath (Join-Path $Here 'release.pub')) {     # a release's launcher: never unchecked
                Fail "no SHA256SUMS beside ${From}: not installing an image that cannot be checked"
            } else {
                Write-Host "trinix: no SHA256SUMS beside it: not checked"
            }
            Install-Image $dl $name $target
        } finally {
            if (Test-Path -LiteralPath $dl) { Remove-Item -LiteralPath $dl -Force }
        }
    } else {
        if (-not (Test-Path -LiteralPath $From)) { Fail "no file $From" }
        Install-Image (Resolve-Path -LiteralPath $From).Path (Split-Path -Leaf $From) $target
    }
    Write-Host "trinix: $Machine disk ready: $target"
}

# --- update: a newer release of the emulator and this launcher ---

# release $A after release $B? (X.Y.Z-rc.N < X.Y.Z < X.Y.Z+1)
function Test-Newer([string]$A, [string]$B) {
    $ka = Get-VersionKey $A
    $kb = Get-VersionKey $B
    for ($i = 0; $i -lt 4; $i++) {
        if ($ka[$i] -ne $kb[$i]) { return ($ka[$i] -gt $kb[$i]) }
    }
    return $false
}

function Get-VersionKey([string]$V) {
    if ($V -notmatch '^(\d+)\.(\d+)\.(\d+)(-rc\.(\d+))?$') { Fail "not a version: $V" }
    $rc = [long]::MaxValue
    if ($Matches[5]) { $rc = [long]$Matches[5] }
    return @([long]$Matches[1], [long]$Matches[2], [long]$Matches[3], $rc)
}

function Invoke-Update {
    $vf = Join-Path $Here 'VERSION'
    if (-not (Test-Path -LiteralPath $vf)) { Fail "no VERSION beside ${PSCommandPath}: not a release's launcher" }
    $cur = (Get-Content -LiteralPath $vf -TotalCount 1).Trim()
    $null = Get-VersionKey $cur
    $arch = Get-HostArch
    $base = "your disks stay as they are ($Data); inside trinix, sysupdate updates the base"
    $tmp = Join-Path ([IO.Path]::GetTempPath()) ("trinix-update-" + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $tmp | Out-Null
    try {
        $ver = Get-ReleaseVersion $Version $tmp
        if (-not (Test-Newer $ver $cur)) {
            if ($Version) { Say "$ver is not newer than this trinix, ${cur}: nothing to do" }
            else { Say "trinix $cur is the newest release" }
            Say $base
            return
        }
        # the installer's layout: PREFIX\VERSION\trinix.ps1, PREFIX\bin\trinix.cmd
        $prefix = Split-Path -Parent $Here
        if ((Split-Path -Leaf $Here) -ne $cur -or
            -not (Test-Path -LiteralPath (Join-Path (Join-Path $prefix 'bin') 'trinix.cmd'))) {
            Say "trinix $ver is out (this is $cur, in $Here, which the installer did not put there): nothing changed"
            Say "to update, run the installer (irm https://trinixos.com/install.ps1 | iex), or unpack trinix-$ver-windows-$arch.zip from https://trinixos.com/download/"
            Say $base
            return
        }
        Say "updating trinix $cur to $ver for windows-$arch"
        $zip = Get-Release $ver $arch $tmp
        $dest = Install-Release $zip $ver $prefix
        Say "installed in $dest, now run by $(Join-Path (Join-Path $prefix 'bin') 'trinix.cmd'); $cur stays in $Here"
        Say $base
    } finally {
        Remove-Item -Recurse -Force -LiteralPath $tmp -ErrorAction SilentlyContinue
    }
}

# --- run ---

function Invoke-Run {
    $max = 8                                   # what trinix runs on (HARTS_MAX), either machine
    if ($Cpus -lt 1 -or $Cpus -gt $max) { Fail "-Cpus takes 1..$max on $Machine" }
    $target = Get-DiskPath
    if (-not (Test-Path -LiteralPath $target)) { Fail "no disk at ${target}: trinix init -Machine $Machine -From FILE|URL first" }
    $emu = Get-Emulator
    $fw = Get-Firmware
    # a disk of a trinix before 0.1.0-rc.22 (names of up to 23) is not read
    # by this one: kept aside, a new one is made from the release's image
    & $emu tfs ls $target / *> $null
    if ($LASTEXITCODE -ne 0) {
        Move-Item -LiteralPath $target -Destination "$target.old" -Force
        Say "$target has the file system of an older trinix; it is $target.old now"
        Invoke-Init
    }
    $a = @()
    if ($Machine -eq 'riscv64') { $a += @('-m', 'rv64', '--no-host-calls') }
    if ($Machine -eq 'trivm') { $a += @('-m', '387420489') }   # 3^18 trytes of RAM: three times the bare emulator's default
    $a += @('-c', "$Cpus")
    if (-not $NoNet) { $a += '-n' }
    foreach ($f in $Forward) {
        foreach ($x in ($f -split ',')) {
            if ($x -notmatch '^\d+:\d+$') { Fail "bad -Forward $x (hostport:guestport)" }
            $a += @('-N', $x)
        }
    }
    $a += @('-d', $target, $fw)
    & $emu @a
    exit $LASTEXITCODE
}

# --- grow: more inodes (and blocks) for a disk, in a copy ---

function Invoke-Grow {
    $target = Get-DiskPath
    if (-not (Test-Path -LiteralPath $target)) { Fail "no disk at ${target}: trinix init -Machine $Machine first" }
    $n = if ($Inodes -gt 0) { $Inodes } elseif ($Machine -eq 'riscv64') { 16384 } else { 19683 }
    $busy = Get-CimInstance Win32_Process -Filter "Name = 'trivm.exe'" -ErrorAction SilentlyContinue |
        Where-Object { $_.CommandLine -and $_.CommandLine.Contains($target) }
    if ($busy) { Fail "trinix is running on ${target}: shut it down first (shutdown inside)" }
    $emu = Get-Emulator
    $copy = "$target.grow"
    Say "growing $target (a copy first)"
    Copy-Item -LiteralPath $target -Destination $copy -Force
    & $emu tfs grow $copy "$Blocks" "$n"
    $ok = $LASTEXITCODE -eq 0
    if ($ok) { & $emu tfs fsck $copy | Out-Null; $ok = $LASTEXITCODE -eq 0 }
    if (-not $ok) {
        Remove-Item -LiteralPath $copy -Force -ErrorAction SilentlyContinue
        Fail "the grow failed: $target is as it was"
    }
    Move-Item -LiteralPath $copy -Destination $target -Force
    Say "${target}: $(& $emu tfs fsck $target | Select-Object -Last 1)"
}

function Invoke-Clean {
    $list = @()
    $vf = Join-Path $Here 'VERSION'
    $prefix = Split-Path -Parent $Here
    $cmdf = Join-Path (Join-Path $prefix 'bin') 'trinix.cmd'
    if ((Test-Path -LiteralPath $vf) -and (Test-Path -LiteralPath $cmdf)) {
        $cur = (Get-Content -LiteralPath $vf -TotalCount 1).Trim()
        $runs = Get-Content -LiteralPath $cmdf -Raw
        foreach ($v in Get-ChildItem -LiteralPath $prefix -Directory) {
            $n = $v.Name
            if ($n -notmatch '^\d+\.\d+\.\d+(-rc\.\d+)?(\.new)?$') { continue }
            if ($n -eq $cur -or $v.FullName -eq $Here -or $runs.Contains("\$n\")) { continue }
            $list += $v.FullName
        }
    }
    $disks = @((Join-Path (Join-Path $Data 'trivm') 'disk.img'), (Join-Path (Join-Path $Data 'riscv64') 'disk.img'), (Get-DiskPath))
    foreach ($d in $disks) {
        $more = @("$d.grow")
        if ($OldDisks) { $more += "$d.old" }
        foreach ($x in $more) {
            if ((Test-Path -LiteralPath $x -PathType Leaf) -and ($list -notcontains $x)) { $list += $x }
        }
    }
    $kept = @()
    if (-not $OldDisks) {
        foreach ($m in 'trivm', 'riscv64') {
            $o = (Join-Path (Join-Path $Data $m) 'disk.img') + '.old'
            if (Test-Path -LiteralPath $o -PathType Leaf) { $kept += "$o ($([math]::Ceiling((Get-Item -LiteralPath $o).Length / 1MB)) MB)" }
        }
    }
    $keptNote = "kept, as your files may be on them: $($kept -join ', '); -OldDisks removes them too"
    if ($list.Count -eq 0) {
        Say 'nothing to clean'
        if ($kept.Count -gt 0) { Say $keptNote }
        return
    }
    $total = 0
    foreach ($x in $list) {
        $k = (Get-ChildItem -LiteralPath $x -Recurse -File -Force -ErrorAction SilentlyContinue | Measure-Object -Property Length -Sum).Sum
        if (-not $k) { $k = (Get-Item -LiteralPath $x).Length }
        $total += $k
        Write-Host ('{0,8} MB  {1}' -f [math]::Ceiling($k / 1MB), $x)
    }
    if (-not $Yes) {
        Say "$([math]::Ceiling($total / 1MB)) MB in all; trinix clean -Yes removes them"
        if ($kept.Count -gt 0) { Say $keptNote }
        return
    }
    foreach ($x in $list) { Remove-Item -LiteralPath $x -Recurse -Force }
    Say "removed, $([math]::Ceiling($total / 1MB)) MB"
}

switch ($Command) {
    'run'   { Invoke-Run }
    'clean' { Invoke-Clean }
    'grow'  { Invoke-Grow }
    'init'  { Invoke-Init }
    'update' { Invoke-Update }
    'where' {
        Write-Host "emulator: $(Get-Emulator)"
        Write-Host "firmware: $(Get-Firmware)"
        $d = Get-DiskPath
        $state = if (Test-Path -LiteralPath $d) { '' } else { ' (none yet: trinix init)' }
        Write-Host "disk:     $d$state"
    }
    'help'  { Get-Help $PSCommandPath -Detailed }
}
