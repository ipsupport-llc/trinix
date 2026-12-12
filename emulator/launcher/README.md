# trinix

trinix is a small Unix-like operating system for trivm, a
balanced-ternary computer, and for 64-bit RISC-V. This archive holds the
emulator that runs it, the firmware of both machines and `trinix`, the
launcher. The disk images are separate downloads; `trinix init`
fetches the one of this release.

## Start

The installer does all of this, and puts `trinix` on the PATH:
`curl -fsSL https://trinixos.com/install.sh | sh` on macOS and Linux,
`irm https://trinixos.com/install.ps1 | iex` in PowerShell on Windows
(install.sh and install.ps1 in the source tree). By hand, from this
archive's folder:

macOS and Linux:

    ./trinix init            # fetch and check the trivm disk of this release
    ./trinix                 # boot it: 4 harts, the network on

Windows (PowerShell or cmd):

    trinix init
    trinix

The riscv64 machine: `trinix init --machine riscv64`, then
`trinix --machine riscv64` (on Windows `-Machine riscv64`). Inside,
`help` lists what there is; `shutdown` powers off; Ctrl-] leaves the
emulator at once. Your disk is kept between runs: in
`~/Library/Application Support/trinix` on macOS,
`~/.local/share/trinix` on Linux, `%LOCALAPPDATA%\trinix` on Windows.
`trinix where` shows the paths; `trinix help` every option.

To stop it from macOS or Linux, send SIGTERM to the emulator process
(the launcher runs it in place). The guest stops its services, runs
/etc/rc.shutdown and marks the disk clean. SIGHUP also asks for this
shutdown. A further SIGTERM or SIGHUP forces an exit, as does Ctrl-].
On Windows, a console close or shutdown notification requests the same
guest shutdown if Windows delivers the event and allows time for it
to complete.

`trinix clean` lists what can go and the room it takes: earlier
releases that `trinix update` left beside this one, half-unpacked ones,
and the copy an interrupted `trinix grow` left; `--old-disks` adds the
disks set aside as `disk.img.old` when this trinix could not read them
(your files may be on them). `trinix clean -y` removes what it lists
(Windows: `-Yes`, `-OldDisks`). This release and your disk stay.

## Update

    trinix update            # the newest release, when it is newer than this one

On an installed trinix (the installer's `~/.trinix` or
`%LOCALAPPDATA%\trinix`) it fetches the new release's archive for this
machine, checks it as the installer does and puts it beside this one,
which stays; `trinix` then runs the new one. `--version V` (on Windows
`-Version V`) asks for a given release. From an unpacked archive it
only says what is new: unpack the new archive, or install with the
installer. Your disk stays as it is; inside trinix, `sysupdate`
updates the base system on it.

## A bigger disk

    trinix grow              # as many inodes as a new disk has (19683; riscv64 16384)
    trinix grow --blocks N   # and N blocks

With trinix shut down. A disk made before 0.1.0-rc.18 has 2187 inodes
(riscv64: 4096), which two base trees nearly fill: run `trinix grow`
once, after `trinix update`, before the next `sysupdate` or `mkjail`.
The disk is grown in a copy beside it, which then takes its place.

## Checking a download

Every release file is listed in SHA256SUMS, signed with the release
key (release.pub here, and on https://trinixos.com):

    minisign -Vm SHA256SUMS -p release.pub
    shasum -a 256 -c SHA256SUMS --ignore-missing

`trinix init` and `trinix update` check the SHA-256 of what they fetch,
and on macOS and Linux the signature too when minisign is installed.

## More

The handbook: https://trinixos.com/handbook/. The source of this
release: trinix-src-VERSION.tar.gz beside this archive. LICENSE and
NOTICE are the terms of the code here and of the third-party parts.
