#!/bin/sh
# Host SIGTERM on either machine. The second run holds init in its shutdown
# hook so the second TERM can only exit by the host's forced path.
set -eu
D=$1.power.img
shift
T=out/tfs
cp "${D%.power.img}" "$D"
trap 'rm -f "$D" "$D.hook" "$D.log"' EXIT
printf 'echo host-power-hook\necho saved > /root/host-power\n' > "$D.hook"
$T put "$D" "$D.hook" /etc/rc.shutdown
drive() { timeout -k 5 130 python3 -I tests/lib/drive.py -t 60 -- "$@" -B single -d "$D"; }
if ! printf 'echo host-power-ready\n?^host-power-ready$\n!term\n?^host-power-hook$\n' |
    drive "$@" > "$D.log" 2>&1; then
    cat "$D.log"
    echo "FAIL host power: graceful SIGTERM"
    exit 1
fi
$T fsck "$D" > "$D.log" && grep -q '^file system marked clean' "$D.log" &&
    [ "$($T cat "$D" /root/host-power)" = saved ] || {
    cat "$D.log"
    echo "FAIL host power: shutdown hook or clean disk"
    exit 1
}
echo "ok   host SIGTERM runs rc.shutdown, exits 0 and leaves a clean disk"

# A request before init exists must get past both the menu and the kernel's
# early interrupt handling.
if ! printf '?Esc: boot menu\n^[\n?^boot menu$\n!term\n?^host-power-hook$\n' |
    timeout -k 5 150 python3 -I tests/lib/drive.py -t 40 -- "$@" -B 'single bootwait=60' -d "$D" > "$D.log" 2>&1; then
    cat "$D.log"
    echo "FAIL host power: SIGTERM in the firmware menu"
    exit 1
fi
$T fsck "$D" | grep -q '^file system marked clean'
echo "ok   SIGTERM at the firmware menu reaches init"

printf 'echo host-power-held\nsleep 120\n' > "$D.hook"
$T put "$D" "$D.hook" /etc/rc.shutdown
rc=0
printf 'echo host-power-ready\n?^host-power-ready$\n!term\n?^host-power-held$\n!term\n' |
    drive "$@" > "$D.log" 2>&1 || rc=$?
if [ "$rc" -ne 143 ]; then
    cat "$D.log"
    echo "FAIL host power: second SIGTERM returned $rc"
    exit 1
fi
echo "ok   second host SIGTERM terminates the emulator"
