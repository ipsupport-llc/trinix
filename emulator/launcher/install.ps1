# install.ps1 - install trinix on Windows (10 and 11, x64 and ARM64):
#
#     irm https://trinixos.com/install.ps1 | iex
#
# It finds this machine's processor and the newest release
# (https://mirror.trinixos.com/dist/latest, or $env:TRINIX_VERSION),
# fetches that release's emulator archive and its SHA256SUMS, checks the
# archive against them, unpacks it into %LOCALAPPDATA%\trinix\VERSION,
# puts %LOCALAPPDATA%\trinix\bin (a trinix.cmd that runs the current
# release's launcher) on the user's PATH, and runs `trinix init`, which
# fetches and checks the disk. Run it again for a newer release; the
# disk stays (`trinix init -Force` replaces it). $env:TRINIX_NO_INIT=1
# skips the disk. `trinix update` does the same for a newer release.
#
# Everything is in one script block, called on the last line: a
# download cut short runs nothing. Written for Windows PowerShell 5.1.

& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

    function Fail([string]$m) { Say $m; throw "trinix: $m" }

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

    $arch = Get-HostArch
    $tmp = Join-Path ([IO.Path]::GetTempPath()) ("trinix-install-" + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $tmp | Out-Null
    try {
        $ver = Get-ReleaseVersion $env:TRINIX_VERSION $tmp
        Say "installing trinix $ver for windows-$arch"
        $zip = Get-Release $ver $arch $tmp

        $prefix = if ($env:TRINIX_PREFIX) { $env:TRINIX_PREFIX } else { Join-Path $env:LOCALAPPDATA 'trinix' }
        $bin = Join-Path $prefix 'bin'
        $dest = Install-Release $zip $ver $prefix
        $ps1 = Join-Path $dest 'trinix.ps1'
        Say "installed in $dest; $(Join-Path $bin 'trinix.cmd') runs it"

        $path = [Environment]::GetEnvironmentVariable('Path', 'User')
        if (-not $path) { $path = '' }
        if (($path -split ';') -notcontains $bin) {
            [Environment]::SetEnvironmentVariable('Path', ($path.TrimEnd(';') + ";$bin").TrimStart(';'), 'User')
            Say "added $bin to your PATH (new terminals see it)"
        }
        $env:Path = "$env:Path;$bin"

        if (-not $env:TRINIX_NO_INIT) {
            $where = & powershell -NoProfile -ExecutionPolicy Bypass -File $ps1 where
            if ($where -match '\(none yet') {
                & powershell -NoProfile -ExecutionPolicy Bypass -File $ps1 init
                if ($LASTEXITCODE -ne 0) { Fail "trinix init failed" }
            } else {
                Say "your disk stays as it is; trinix init -Force replaces it with $ver's"
            }
        }
        Say "done: open a new terminal and run trinix"
    } finally {
        Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue
    }
}
