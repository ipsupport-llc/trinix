#!/bin/sh
# Craft the same two directory failures on either layout. Keep a file
# below the orphan, so recovery has to preserve the entire subtree.
set -eu
D=$1 L=$2
T=out/tfs
P=/home/fsck-dir-test
inum() { $T ls "$D" "$1" | awk -v name="$2" '$NF == name { print $1 }'; }

case $3 in
prepare)
    $T mkdir "$D" "$P"
    $T mkdir "$D" "$P/child"
    $T mkdir "$D" "$P/orphan"
    $T mkdir "$D" "$P/orphan/nested"
    $T put "$D" tests/lib/autologin "$P/marker"
    $T put "$D" tests/lib/autologin "$P/orphan/nested/marker"
    python3 -I tests/fsck/dir-damage.py "$D" "$L" \
        "$(inum /home fsck-dir-test)" "$(inum "$P" child)" "$(inum "$P" orphan)"
    ;;
host)
    sh "$0" "$D" "$L" prepare
    rc=0
    $T fsck "$D" > "$D.ck" || rc=$?
    [ "$rc" -eq 4 ]
    grep -q 'has no "\.\."' "$D.ck"
    grep -q 'is not in the tree' "$D.ck"
    rc=0
    $T fsck "$D" -p > "$D.ck" || rc=$?
    [ "$rc" -eq 1 ] || { cat "$D.ck"; exit 1; }
    sh "$0" "$D" "$L" verify
    rm -f "$D.ck"
    echo "ok   fsck $L restores .. and reconnects an orphan subtree"
    ;;
verify)
    $T fsck "$D" | grep -q 'in use; clean$'
    orphan=$($T ls "$D" /lost+found | awk '$2 == 1 && $NF ~ /^#[0-9]+$/ { print $NF }')
    [ "$($T cat "$D" "$P/child/../marker")" = "$(cat tests/lib/autologin)" ]
    [ "$($T cat "$D" "/lost+found/$orphan/nested/marker")" = "$(cat tests/lib/autologin)" ]
    [ "$($T cat "$D" "/lost+found/$orphan/nested/../nested/marker")" = "$(cat tests/lib/autologin)" ]
    ;;
esac
