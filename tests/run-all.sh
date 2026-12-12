#!/bin/sh
# tests/run-all.sh - run every test suite at once (each one uses its own
# disk image) and report them in a fixed order. The wall time is that of
# the slowest suite (selfhost) instead of the sum. TEST_JOBS=N runs at
# most N suites at a time, for a small machine whose suites would
# otherwise outrun their own timeouts (a 3-core CI runner); unset, all.
# TEST_SET=trivm, riscv64 or x86_64 runs only one machine's share,
# for CI jobs side by side: riscv64 the suites named rv64*, x86_64
# those named x86*, trivm the rest; unset, all.
# TEST_SHARD=K/N runs the K-th of N parts of that, the parts about
# equal in time by tests/durations (the longest suite first, each to
# the part with the least so far), for N CI jobs where there were one.
# TEST_ONLY="pkg rv64pkg ..." runs just those (a package-only update).
cd "$(dirname "$0")/.."
L=out/test-logs
mkdir -p $L
# a suite's disk images (some 330 MB each) go as soon as it ends, green
# or red; its log stays. Run a suite alone (sh tests/X/run.sh) to keep
# its image to look at.
images() {   # images NAME: remove that suite's images
    d=out/test-$1
    rm -f $d.img* $d-*.img*
    case $1 in
    fsck) d="$d out/test-fsck8" ;;
    smpos) rm -f out/test-os4.img*; d="$d out/test-os4" ;;
    smpself) rm -f out/test-self4.img* out/test-self4-* ;;
    smpselfsys) rm -f out/test-selfsys4.img* out/test-selfsys4-* ;;
    selfsys) rm -f out/test-selfsys.img* out/test-selfsys-* ;;
    rv64smpself) rm -f out/test-rv64smpself.img* ;;
    rv64smpselfsys) rm -f out/test-rv64smpselfsys.img* ;;
    rv64selfsys) rm -f out/test-rv64selfsys.img* ;;
    esac
    for x in $d; do [ -d $x ] && find $x -type f -name '*.img*' -exec rm -f {} +; done
    return 0
}
inset() {   # inset NAME: in this TEST_SET
    case "${TEST_SET:-all}" in
    all) return 0 ;;
    riscv64) case $1 in rv64*) return 0 ;; esac; return 1 ;;
    x86_64) case $1 in x86*) return 0 ;; esac; return 1 ;;
    trivm) case $1 in rv64*|x86*) return 1 ;; esac; return 0 ;;
    *) echo "run-all: TEST_SET is trivm, riscv64, x86_64 or unset" >&2; exit 2 ;;
    esac
}
shard=
if [ -n "$TEST_SHARD" ]; then   # this part's suites, from the run lines below
    k=${TEST_SHARD%/*} n=${TEST_SHARD#*/}
    case "$k/$n" in [1-9]/[1-9]) [ "$k" -le "$n" ] ;; *) false ;; esac ||
        { echo "run-all: TEST_SHARD is K/N, 1 <= K <= N <= 9" >&2; exit 2; }
    for x in $(sed -n 's/^run \([a-z0-9]*\) .*/\1/p' tests/run-all.sh); do
        inset $x && echo $x
    done > $L/suites
    shard=$(awk -v k=$k -v n=$n '
        FILENAME == ARGV[1] { if ($0 !~ /^#/) t[$1] = $2; next }
        { name[++m] = $1; w[m] = ($1 in t) ? t[$1] : 300 }
        END {
            for (i = 1; i <= m; i++) {          # the longest first; by name on a tie
                b = 0
                for (j = 1; j <= m; j++)
                    if (!done[j] && (!b || w[j] > w[b] || (w[j] == w[b] && name[j] < name[b]))) b = j
                done[b] = 1
                p = 1                           # to the part with the least so far
                for (q = 2; q <= n; q++) if (sum[q] < sum[p]) p = q
                sum[p] += w[b]
                if (p == k) printf "%s ", name[b]
            }
        }' tests/durations $L/suites)
    echo "run-all: part $TEST_SHARD of ${TEST_SET:-all}: $shard"
fi
picked() {   # picked NAME: in TEST_ONLY if set, in this TEST_SET, in this TEST_SHARD
    if [ -n "$TEST_ONLY" ]; then
        case " $TEST_ONLY " in *" $1 "*) ;; *) return 1 ;; esac
    fi
    inset "$1" || return 1
    [ -z "$TEST_SHARD" ] && return 0
    case " $shard " in *" $1 "*) return 0 ;; esac
    return 1
}
run() {   # run NAME COMMAND...
    name=$1; shift
    picked "$name" || return 0
    if [ -n "$TEST_JOBS" ]; then      # the suites still running, by pid (dash's jobs -p says none)
        while :; do
            n=0
            for p in $pids; do kill -0 $p 2>/dev/null && n=$((n + 1)); done
            [ $n -lt "$TEST_JOBS" ] && break
            sleep 1
        done
    fi
    ( s=$(date +%s); "$@" > $L/$name.log 2>&1; rc=$?; images $name
      t=$(( $(date +%s) - s ))
      echo "$rc $t" > $L/$name.rc
      # progress as each suite ends; the logs follow at the end
      if [ $rc -eq 0 ]; then echo "done $name (${t}s)"; else echo "done $name (${t}s, FAILED $rc)"; fi ) &
    pids="$pids $!"
    ran="$ran $name"
}
pids=
ran=
rm -f $L/*.rc
run tri   out/test_tri
run rv64csr out/test_rv64csr
run isa   sh tests/isa/run.sh
run cc    sh tests/cc/run.sh
run tools sh tests/tools/run.sh
run arch  sh tests/arch/clang.sh
run tern  sh tests/arch/tern.sh
run os    sh tests/os/run.sh
run sh    env SUITE_MACHINES=trivm sh tests/sh/run.sh
run rv64sh env SUITE_MACHINES=riscv64 sh tests/sh/run.sh
run self  env SELF_PART=tools sh tests/self/run.sh
run selfsys env SELF_PART=system SELF_IMG=out/test-selfsys.img sh tests/self/run.sh
run tty   python3 -I tests/tty/run.py
run blkdev sh tests/blkdev/run.sh
run ttyedit env SUITE_MACHINES=trivm python3 -I tests/ttyedit/run.py
run rv64ttyedit env SUITE_MACHINES=riscv64 python3 -I tests/ttyedit/run.py
run more  python3 -I tests/more/run.py
run man   env SUITE_MACHINES=trivm sh tests/man/run.sh
run rv64man env SUITE_MACHINES=riscv64 sh tests/man/run.sh
run licenses env SUITE_MACHINES=trivm sh tests/licenses/run.sh
run rv64licenses env SUITE_MACHINES=riscv64 sh tests/licenses/run.sh
run fsck  sh tests/fsck/run.sh
run bootfat python3 -I tests/bootfat/run.py
run newfsmsdos sh tests/newfs_msdos/run.sh
run boot  sh tests/boot/run.sh
run baseab sh tests/baseab/run.sh
run zip   sh tests/zip/run.sh
run launcher sh tests/launcher/run.sh
run smp   sh tests/smp/run.sh
run smpos env TRIVM_CPUS=4 OS_IMG=out/test-os4.img sh tests/os/run.sh
run smpself env SELF_PART=tools TRIVM_CPUS=4 MAKEJ=-j4 SELF_IMG=out/test-self4.img sh tests/self/run.sh
run smpselfsys env SELF_PART=system TRIVM_CPUS=4 MAKEJ=-j4 SELF_IMG=out/test-selfsys4.img sh tests/self/run.sh
run threads sh tests/threads/run.sh
run posix sh tests/posix/run.sh
run jail env JAIL_PART=sem sh tests/jail/run.sh
run jailmk env JAIL_PART=mk sh tests/jail/run.sh
run jailfull env JAIL_PART=full sh tests/jail/run.sh
run agent sh tests/agent/run.sh
run games sh tests/games/run.sh
run git   sh tests/git/run.sh
run gitv0 env GIT_PART=v0 sh tests/git/run.sh
run gitreview env GIT_PART=review sh tests/git/run.sh
run jobs  sh tests/jobs/run.sh
run nn    sh tests/nn/run.sh
run net   sh tests/net/run.sh
run inet  sh tests/inet/run.sh
run httpd sh tests/httpd/run.sh
run rv64httpd sh tests/httpd/run.sh riscv64
run x86httpd sh tests/httpd/run.sh x86_64
run bpf   sh tests/bpf/run.sh
run tcpdump sh tests/tcpdump/run.sh
run dhcp  sh tests/dhcp/run.sh
run link  sh tests/link/run.sh
run forward sh tests/forward/run.sh
run pf sh tests/pf/run.sh
run router sh tests/router/run.sh
run ntp sh tests/ntp/run.sh
run ty    sh tests/ty/run.sh
run rv64ty env TY_PART=programs sh tests/ty/run.sh riscv64
run rv64tygc env TY_PART=stress sh tests/ty/run.sh riscv64
run tynet env TY_PART=normal sh tests/ty/net.sh
run tynetgc env TY_PART=stress sh tests/ty/net.sh
run tynetgc2 env TY_PART=stress2 sh tests/ty/net.sh
run crypto env CRYPTO_PART=light sh tests/crypto/run.sh
run cryptobn env CRYPTO_PART=math sh tests/crypto/run.sh
run sqlite sh tests/sqlite/run.sh
run ssh   sh tests/ssh/run.sh
run trilm sh tests/trilm/run.sh
run openai sh tests/openai/run.sh
run tlz   sh tests/tlz/run.sh
run rv64  python3 -I tests/rv64/core/run.py
run rv64enc sh tests/rv64/enc/run.sh
run rv64cc sh tests/rv64/cc/run.sh
run x86cc sh tests/x86/cc/run.sh
run x86enc sh tests/x86/enc/run.sh
run x86boot sh tests/x86/boot/run.sh
run x86qga sh tests/x86/qga/run.sh
run x86balloon sh tests/x86/balloon/run.sh
run x86clock sh tests/x86/clock/run.sh
run x86inet sh tests/x86/inet/run.sh
run x86pkg sh tests/x86/pkg/run.sh
run x86sysupdate sh tests/x86/sysupdate/run.sh
run x86smp sh tests/x86/smp/run.sh
run x86disk sh tests/x86/disk/run.sh
run x86scsi sh tests/x86/scsi/run.sh
run x86vga sh tests/x86/vga/run.sh
run rv64os sh tests/rv64/os/run.sh
run rv64virt sh tests/rv64/virt/run.sh
run rv64power sh tests/rv64/power/run.sh
run rv64sd sh tests/rv64/sd/run.sh
run rv64gpio sh tests/rv64/gpio/run.sh
run rv64i2c sh tests/rv64/i2c/run.sh
run rv64periph sh tests/rv64/periph/run.sh
run ports sh tests/ports/run.sh trivm
run rv64ports sh tests/ports/run.sh riscv64
run rv64usb sh tests/rv64/usb/run.sh
run rv64disks sh tests/rv64/disks/run.sh
run rv64vt sh tests/rv64/vt/run.sh
run rv64bootfat sh tests/bootfat/guest.sh
run rv64gmac sh tests/rv64/gmac/run.sh
run rv64netlock sh tests/rv64/netlock/run.sh
run rv64inet sh tests/rv64/inet/run.sh
run rv64link sh tests/link/run.sh riscv64
run rv64forward sh tests/forward/run.sh riscv64
run rv64pf sh tests/pf/run.sh riscv64
run rv64router sh tests/router/run.sh riscv64
run rv64bpf sh tests/bpf/run.sh riscv64
run rv64tcpdump sh tests/tcpdump/run.sh riscv64
run rv64iperf3 sh tests/iperf3/run.sh
run rv64dhcp sh tests/rv64/dhcp/run.sh
run rv64ntp sh tests/ntp/run.sh riscv64
run rv64ssh sh tests/rv64/ssh/run.sh
run rv64self env SELF_PART=tools sh tests/rv64/self/run.sh
run rv64selfsys env SELF_PART=system SELF_IMG=out/test-rv64selfsys.img SELF_OUT=out/test-rv64selfsys sh tests/rv64/self/run.sh
run rv64boot sh tests/rv64/boot/run.sh
run rv64smp sh tests/rv64/smp/run.sh
run rv64smpself env SELF_PART=tools TRIVM_CPUS=4 MAKEJ=-j4 SELF_IMG=out/test-rv64smpself.img SELF_OUT=out/test-rv64smpself sh tests/rv64/self/run.sh
run rv64smpselfsys env SELF_PART=system TRIVM_CPUS=4 MAKEJ=-j4 SELF_IMG=out/test-rv64smpselfsys.img SELF_OUT=out/test-rv64smpselfsys sh tests/rv64/self/run.sh
run rv64threads sh tests/rv64/threads/run.sh
run rv64posix sh tests/rv64/posix/run.sh
run rv64jail env JAIL_PART=sem sh tests/rv64/jail/run.sh
run rv64jailmk env JAIL_PART=mk sh tests/rv64/jail/run.sh
run rv64jailfull env JAIL_PART=full sh tests/rv64/jail/run.sh
run rv64agent sh tests/rv64/agent/run.sh
run rv64games sh tests/rv64/games/run.sh
run rv64git sh tests/rv64/git/run.sh
run rv64gitv0 env GIT_PART=v0 sh tests/rv64/git/run.sh
run rv64gitreview env GIT_PART=review sh tests/rv64/git/run.sh
run rv64jobs sh tests/rv64/jobs/run.sh
run rv64trilm sh tests/rv64/trilm/run.sh
run rv64tlz sh tests/rv64/tlz/run.sh
run doas  python3 -I tests/doas/run.py trivm
run rv64doas python3 -I tests/doas/run.py riscv64
run pkg   env PKG_PART=main sh tests/pkg/run.sh
run pkgbig env PKG_PART=big sh tests/pkg/run.sh
run rv64pkg env PKG_PART=main sh tests/rv64/pkg/run.sh
run rv64pkgbig env PKG_PART=big sh tests/rv64/pkg/run.sh
run sysupdate sh tests/sysupdate/run.sh
run rv64sysupdate sh tests/rv64/sysupdate/run.sh
run utils sh tests/utils/run.sh
run rv64utils sh tests/rv64/utils/run.sh
wait
fail=0
for n in $ran; do   # every suite run() started, in the order started
    read rc secs < $L/$n.rc
    cat $L/$n.log
    [ "$rc" -eq 0 ] || { echo "FAIL suite $n (exit $rc, log $L/$n.log)"; fail=1; }
    printf '     (%s: %ss)\n' $n $secs
done
# whatever image a suite left under another name
rm -f out/test-*.img out/test-*.img.new
[ $fail -eq 0 ] && echo "all tests passed"
exit $fail
