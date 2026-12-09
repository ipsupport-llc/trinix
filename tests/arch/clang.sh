#!/bin/sh
# tests/arch/clang.sh - clang syntax check of every C file trc compiles
# for trinix: kernel, modules, BIOS, libc, programs, ports and the guest
# toolchain (docs/ARCH.md, step 0.2). It keeps trc-only syntax and
# trivm-only assumptions that a C compiler rejects from creeping in.
#
# The files and their flags come from the Makefile itself (`make -Bn`
# prints every trc command of the build). Each is parsed by clang for a
# binary target (riscv64 when clang knows it, else the host), with
# __trinix__ defined and __trivm__ not, so the OS paths are checked and
# the ternary ones are not. The ternary builtins are not declared: code
# outside __trivm__ reaches them through <tern.h> (step C3), so a bare
# __tdot there is an error. Errors are keyed by the file they are in and their message
# (no line numbers); tests/arch/clang-allow.txt lists the known ones
# with a reason. A new error fails the check; a listed one that is gone
# is reported, to be removed from the list.
#
# Skips (exit 0) when no clang (or cc that is clang) is found.
cd "$(dirname "$0")/../.."
W=out/archcheck
ALLOW=tests/arch/clang-allow.txt
J=${ARCHCHECK_JOBS:-8}

cc_for() {    # the first compiler that parses C for TARGET ("" = host)
    for c in ${CLANG:-clang cc}; do
        echo 'int x;' | $c -fsyntax-only ${1:+--target=$1} -x c - 2>/dev/null && { echo $c; return; }
    done
}
TARGET=riscv64-unknown-elf
CC_=$(cc_for $TARGET)
[ -n "$CC_" ] || { TARGET=; CC_=$(cc_for ""); }
if [ -z "$CC_" ] || ! $CC_ --version 2>/dev/null | grep -q clang; then
    echo "skip archcheck (no clang)"
    exit 0
fi

rm -rf $W && mkdir -p $W
# every trc command of the build, as "-I ... -D ... file.c" (trc's
# --target is not clang's: it goes)
{
    ${MAKE:-make} --no-print-directory -Bn buildkernel buildworld 2>/dev/null |
        sed -n 's/^out\/trc //p'
    ${MAKE:-make} --no-print-directory -Bn TARGET=riscv64 buildkernel buildworld 2>/dev/null |
        sed -nE '/ os\/(kernel|boot|modules)\/arch\/riscv64\//s/^out\/trc /-U__trinix_archcheck__ -D__riscv /p'
} | sed 's/--target=[^ ]* //; s/ -o [^ ]*\.tas / /' > $W/cmds
n=$(wc -l < $W/cmds | tr -d " ")
[ "$n" -gt 0 ] || { echo "FAIL archcheck: no trc commands from make -Bn"; exit 1; }

FLAGS="-fsyntax-only ${TARGET:+--target=$TARGET} -ffreestanding -nostdinc -std=gnu11
 -fno-color-diagnostics -fno-caret-diagnostics -ferror-limit=0
 -Wno-everything -Werror=implicit-function-declaration -Werror=implicit-int
 -Werror=int-conversion -Werror=incompatible-function-pointer-types
 -D__trinix__ -D__trinix_archcheck__"

# J lanes, one clang at a time each; a file's diagnostics go to its own log
i=0
while [ $i -lt $J ]; do
    awk -v j=$J -v i=$i '(NR - 1) % j == i { print NR, $0 }' $W/cmds |
    while read id args; do
        case "$args" in                   # the kernel's kprintf formats
        *os/kernel/*|*os/modules/*) F="$FLAGS -Werror=format" ;;
        *) F=$FLAGS ;;
        esac
        $CC_ $F $args > $W/$id.log 2>&1 || echo "$args" > $W/$id.bad
    done &
    i=$((i + 1))
done
wait

# "file<TAB>message" for every error, paths without "dir/..", the
# warning option dropped; one line per distinct error
cat $W/*.log | sed -n -E 's/^([^ :]+):[0-9]+:[0-9]+: (fatal )?error: (.*)$/\1	\3/p' |
    sed -E "s/^(.*	)implicit declaration of function ('[^']*').*/\1call to undeclared function \2/" |
    sed -E 's/ \[-W[^]]*\]$//; :a
s#[^/	]+/\.\./##; ta' | sort -u > $W/errors

# clang failed without an error in a file (a bad flag, a crash): that is
# not a known error, whatever the list says
odd=0
for b in $(ls $W | grep '\.bad$'); do
    l=$W/${b%.bad}.log
    grep -Eq '^[^ :]+:[0-9]+:[0-9]+: (fatal )?error: ' $l && continue
    echo "FAIL archcheck: clang failed on $(cat $W/$b): $(head -1 $l)"
    odd=$((odd + 1))
done

# compare with the allowlist: FILE | MESSAGE PREFIX | REASON
awk -F'\t' -v allow=$ALLOW '
BEGIN {
    while ((getline l < allow) > 0) {
        if (l ~ /^[ \t]*(#|$)/) continue
        split(l, f, / \| /)
        na++; af[na] = f[1]; am[na] = f[2]; used[na] = 0
    }
}
{
    ok = 0
    for (k = 1; k <= na; k++)
        if ($1 == af[k] && index($2, am[k]) == 1) { ok = 1; used[k] = 1 }
    if (ok) known++
    else { print "FAIL archcheck: " $1 ": " $2; bad++ }
}
END {
    for (k = 1; k <= na; k++)
        if (!used[k] && !odd) print "note archcheck: no longer seen, drop from " allow ": " af[k] " | " am[k]
    printf "%s archcheck (clang %s: %d files, %d known errors in %d allowlist entries, %d new, %d failed)\n", \
        bad + odd ? "FAIL" : "ok  ", target, files, known, na, bad, odd
    exit bad + odd > 0
}' target="${TARGET:-host}" files=$n odd=$odd $W/errors
