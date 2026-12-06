#!/bin/sh
# tests/run-all.sh - run every test suite at once (each one uses its own
# disk image) and report them in a fixed order. The wall time is that of
# the slowest suite (selfhost) instead of the sum. TEST_JOBS=N runs at
# most N suites at a time, for a small machine whose suites would
# otherwise outrun their own timeouts (a 3-core CI runner); unset, all.
# TEST_SET=trivm or riscv64 runs only half of them, for two CI jobs side
# by side: riscv64 the suites named rv64*, trivm the rest; unset, all.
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
    smp) rm -f out/test-os4.img* out/test-self4.img* ;;
    esac
    for x in $d; do [ -d $x ] && find $x -type f -name '*.img*' -exec rm -f {} +; done
    return 0
}
picked() {   # picked NAME: in TEST_ONLY if set, and in this TEST_SET
    if [ -n "$TEST_ONLY" ]; then
        case " $TEST_ONLY " in *" $1 "*) ;; *) return 1 ;; esac
    fi
    case "${TEST_SET:-all}" in
    all) return 0 ;;
    riscv64) case $1 in rv64*) return 0 ;; esac; return 1 ;;
    trivm) case $1 in rv64*) return 1 ;; esac; return 0 ;;
    *) echo "run-all: TEST_SET is trivm, riscv64 or unset" >&2; exit 2 ;;
    esac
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
      echo "$rc $(( $(date +%s) - s ))" > $L/$name.rc ) &
    pids="$pids $!"
}
pids=
rm -f $L/*.rc
run tri   out/test_tri
run rv64csr out/test_rv64csr
run isa   sh tests/isa/run.sh
run cc    sh tests/cc/run.sh
run tools sh tests/tools/run.sh
run arch  sh tests/arch/clang.sh
run tern  sh tests/arch/tern.sh
run os    sh tests/os/run.sh
run sh    sh tests/sh/run.sh
run self  sh tests/self/run.sh
run tty   python3 -I tests/tty/run.py
run ttyedit python3 -I tests/ttyedit/run.py
run more  python3 -I tests/more/run.py
run man   sh tests/man/run.sh
run licenses sh tests/licenses/run.sh
run fsck  sh tests/fsck/run.sh
run boot  sh tests/boot/run.sh
run baseab sh tests/baseab/run.sh
run zip   sh tests/zip/run.sh
run launcher sh tests/launcher/run.sh
run smp   sh tests/smp/run.sh
run threads sh tests/threads/run.sh
run posix sh tests/posix/run.sh
run jail sh tests/jail/run.sh
run agent sh tests/agent/run.sh
run git   sh tests/git/run.sh
run jobs  sh tests/jobs/run.sh
run nn    sh tests/nn/run.sh
run net   sh tests/net/run.sh
run inet  sh tests/inet/run.sh
run dhcp  sh tests/dhcp/run.sh
run ntp sh tests/ntp/run.sh
run ty    sh tests/ty/run.sh
run rv64ty sh tests/ty/run.sh riscv64
run tynet sh tests/ty/net.sh
run crypto sh tests/crypto/run.sh
run sqlite sh tests/sqlite/run.sh
run ssh   sh tests/ssh/run.sh
run trilm sh tests/trilm/run.sh
run openai sh tests/openai/run.sh
run tlz   sh tests/tlz/run.sh
run rv64  python3 -I tests/rv64/core/run.py
run rv64enc sh tests/rv64/enc/run.sh
run rv64cc sh tests/rv64/cc/run.sh
run rv64os sh tests/rv64/os/run.sh
run rv64virt sh tests/rv64/virt/run.sh
run rv64power sh tests/rv64/power/run.sh
run rv64sd sh tests/rv64/sd/run.sh
run rv64gmac sh tests/rv64/gmac/run.sh
run rv64inet sh tests/rv64/inet/run.sh
run rv64dhcp sh tests/rv64/dhcp/run.sh
run rv64ntp sh tests/ntp/run.sh riscv64
run rv64ssh sh tests/rv64/ssh/run.sh
run rv64self sh tests/rv64/self/run.sh
run rv64boot sh tests/rv64/boot/run.sh
run rv64smp sh tests/rv64/smp/run.sh
run rv64threads sh tests/rv64/threads/run.sh
run rv64posix sh tests/rv64/posix/run.sh
run rv64jail sh tests/rv64/jail/run.sh
run rv64agent sh tests/rv64/agent/run.sh
run rv64git sh tests/rv64/git/run.sh
run rv64jobs sh tests/rv64/jobs/run.sh
run rv64trilm sh tests/rv64/trilm/run.sh
run rv64tlz sh tests/rv64/tlz/run.sh
run doas  python3 -I tests/doas/run.py trivm
run rv64doas python3 -I tests/doas/run.py riscv64
run pkg   sh tests/pkg/run.sh
run rv64pkg sh tests/rv64/pkg/run.sh
run sysupdate sh tests/sysupdate/run.sh
run rv64sysupdate sh tests/rv64/sysupdate/run.sh
run utils sh tests/utils/run.sh
run rv64utils sh tests/rv64/utils/run.sh
wait
fail=0
for n in tri rv64csr isa cc tools arch tern os sh self tty ttyedit more man licenses fsck boot baseab zip launcher smp threads posix jail agent git jobs nn net inet dhcp ntp ty rv64ty tynet crypto sqlite ssh trilm openai tlz rv64 rv64enc rv64cc rv64os rv64virt rv64power rv64sd rv64gmac rv64inet rv64dhcp rv64ntp rv64ssh rv64self rv64boot rv64smp rv64threads rv64posix rv64jail rv64agent rv64git rv64jobs rv64trilm rv64tlz pkg rv64pkg utils rv64utils sysupdate rv64sysupdate; do
    picked $n || continue
    read rc secs < $L/$n.rc
    cat $L/$n.log
    [ "$rc" -eq 0 ] || { echo "FAIL suite $n (exit $rc, log $L/$n.log)"; fail=1; }
    printf '     (%s: %ss)\n' $n $secs
done
# whatever image a suite left under another name
rm -f out/test-*.img out/test-*.img.new
[ $fail -eq 0 ] && echo "all tests passed"
exit $fail
