#!/bin/sh
# tests/licenses/run.sh - the licenses (licenses/README.md):
# - licenses/check.py: the manifest against the tree, the header scan;
# - the manifest's components and where they go against this suite's
#   own list (tests/licenses/want);
# - the header scan finds a notice of others planted in a port and in
#   trinix's own code, and lets a known one and trinix's own pass;
# - a new disk of each machine has trinix's LICENSE and NOTICE and the
#   texts check.py --disk names (the base's, the model's on trivm) in
#   /usr/share/licenses, and the default packages theirs in
#   /pkg/share/licenses (screen also its SOURCE note), each the same as
#   in the tree;
# - pkg (pkg/pkg.ty under the host's python3, from out/mirror) installs
#   lua, which no disk comes with, and its text is there.
cd "$(dirname "$0")/../.."
fail=0
O=out/test-licenses${SUITE_MACHINES:+-$(echo $SUITE_MACHINES | tr " " -)}
rm -rf $O
mkdir -p $O
python3 -I licenses/check.py || fail=1
# the manifest against the list kept here
grep -v '^#' tests/licenses/want > $O/want.list
if python3 -I licenses/check.py --list > $O/have.list && cmp -s $O/want.list $O/have.list; then
    echo "ok   licenses: the components and where they go are tests/licenses/want's"
else
    echo "FAIL licenses: licenses/components and tests/licenses/want differ:"; diff $O/want.list $O/have.list; fail=1
fi
# the header scan, on planted files
printf '/*\n * Copyright (c) 2019 Jane Roe <jane@example.org>\n *\n * Redistribution and use in source and binary forms, with or without\n */\n' > $O/foreign.c
printf '/* Copyright 2026 IPSupport LLC */\n' > $O/own.c
printf '/*\n * Copyright (c) 1998 Todd C. Miller <Todd.Miller@courtesan.com>\n */\n' > $O/known.c
scan() { python3 -I licenses/check.py --scan-as $1 $2 > $O/scan.out 2>&1; }
scan ports/sbase/libutil/planted.c $O/foreign.c && { echo "FAIL licenses: a foreign notice in a port passed the scan"; fail=1; }
scan emulator/src/planted.c $O/foreign.c && { echo "FAIL licenses: a foreign notice in trinix's code passed the scan"; fail=1; }
scan emulator/src/planted.c $O/own.c || { echo "FAIL licenses: trinix's own notice failed the scan"; cat $O/scan.out; fail=1; }
scan ports/sbase/libutil/planted.c $O/known.c || { echo "FAIL licenses: a notice licenses/sbase.txt has failed the scan"; cat $O/scan.out; fail=1; }
[ $fail -eq 0 ] && echo "ok   licenses: the header scan finds notices of others, in a port and in trinix's code"
# the disks
for M in ${SUITE_MACHINES:-trivm riscv64}; do   # run-all: licenses and rv64licenses
    D=$O/$M.img
    MACHINE=$M sh os/mkdisk.sh $D > $O/$M.mkdisk.log 2>&1 || { echo "FAIL licenses: mkdisk $M"; fail=1; continue; }
    n=0
    # each "file text" pair: the disk's file equals the tree's text
    { python3 -I licenses/check.py --disk $M | awk '{ print $2, $1 }'
      # the default packages (pkg/default) bring theirs, linked into /pkg/share/licenses:
      # a component's text, or (trinix's own) LICENSE
      grep -v '^#' pkg/default | while read p; do
          t=$(python3 -I -c 'import sys; sys.path.insert(0, "licenses"); import check
for c in check.load():
    if c["in"] == "package " + sys.argv[1]: print(c["text"])' $p)
          echo "/pkg/share/licenses/$p ${t:-LICENSE}"
      done
    } > $O/want
    while read f text; do
        if out/tfs cat $D $f > $O/got 2>/dev/null && cmp -s $O/got "$text"; then
            n=$((n + 1))
        else
            echo "FAIL licenses: $M disk: $f is not $text"; fail=1
        fi
    done < $O/want
    if out/tfs cat $D /pkg/share/licenses/screen.SOURCE > $O/got 2>/dev/null && grep -q "Corresponding Source" $O/got; then
        n=$((n + 1))
    else
        echo "FAIL licenses: $M disk: no /pkg/share/licenses/screen.SOURCE"; fail=1
    fi
    rm -f $D $D.new $O/got
    [ $fail -eq 0 ] && echo "ok   licenses: a $M disk has $n texts in /usr/share/licenses and /pkg/share/licenses"
done
# lua through pkg, on the host, from the mirror make mirror built
R=$(cat os/release)
for M in ${SUITE_MACHINES:-trivm riscv64}; do   # run-all: licenses and rv64licenses
    [ -f out/mirror/releases/$R/$M/index ] || { echo "FAIL licenses: no out/mirror for $M (make mirror)"; fail=1; continue; }
    P=$O/pkg-$M
    mkdir -p $P/usr/share/pkg/keys $P/usr/lib
    cp out/pkg-key.pub $P/usr/share/pkg/keys/dev.pub
    printf 'VERSION_ID=%s\nTRINIX_MACHINE=%s\n' $R $M > $P/usr/lib/os-release
    pkg() { PYTHONPATH=$PWD/tests/ty python3 pkg/pkg.ty --root $P --mirror file:$PWD/out/mirror/ "$@" > $O/pkg.out 2>&1; }
    if [ $M = trivm ]; then out/tfs tbytes ports/lua/LICENSE > $O/lua.want; else cp ports/lua/LICENSE $O/lua.want; fi
    # the profile's link names the file as trinix sees it: under the root here
    if pkg update && pkg install lua && l=$(readlink $P/pkg/profiles/$R/share/licenses/lua) && cmp -s $P$l $O/lua.want; then
        echo "ok   licenses: pkg install lua on $M brings its text"
    else
        echo "FAIL licenses: pkg install lua on $M: share/licenses/lua"; cat $O/pkg.out; fail=1
    fi
done
# (the trivm half runs it: it builds trivm packages)
case " ${SUITE_MACHINES:-trivm riscv64} " in *" trivm "*)
# a GPL package that changed only by its source note (another commit)
# keeps its old file, and so its hash; a real change makes a new one
R=$O/recipes; M=$O/mirror; rm -rf $R $M; mkdir -p $R
cp pkg/recipes/screen.recipe $R/
h() { sed -n '/^package screen$/,/^end$/s/^file \([^ ]*\) .*/\1/p' $M/releases/0.1/trivm/index; }
TRINIX_SOURCE_COMMIT=1111111111111111111111111111111111111111 TRINIX_SOURCE_URL=https://example.org/src/a.tar.gz \
    python3 -I pkg/mkmirror.py --machine trivm --release 0.1 $M $R > $O/mm1.out 2>&1 && h1=$(h)
# as in a release's build: the index seeded, the old file only on the published mirror
rm -rf $O/prev; mkdir -p $O/prev; mv $M/files $O/prev/files; mkdir $M/files
TRINIX_SOURCE_COMMIT=2222222222222222222222222222222222222222 TRINIX_SOURCE_URL=https://example.org/src/b.tar.gz \
TRINIX_PREVIOUS_MIRROR=$O/prev python3 -I pkg/mkmirror.py --machine trivm --release 0.1 $M $R > $O/mm2.out 2>&1 && h2=$(h)
[ -f "$M/files/$h2.tpk" ] || h2="missing-file"
sed 's/^summary = /summary = changed: /' pkg/recipes/screen.recipe > $R/screen.recipe
TRINIX_SOURCE_COMMIT=2222222222222222222222222222222222222222 TRINIX_SOURCE_URL=https://example.org/src/b.tar.gz \
    python3 -I pkg/mkmirror.py --machine trivm --release 0.1 $M $R > $O/mm3.out 2>&1 && h3=$(h)
if [ -n "$h1" ] && [ "$h1" = "$h2" ] && [ -n "$h3" ] && [ "$h3" != "$h2" ] && grep -q "kept" $O/mm2.out; then
    echo "ok   licenses: screen changed only by its source note keeps its package; a real change does not"
else
    echo "FAIL licenses: the source note reuse ($h1 / $h2 / $h3; $O/mm*.out)"; fail=1
fi
rm -rf $R $M $O/prev
;; esac
[ $fail -eq 0 ]
