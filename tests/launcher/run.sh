#!/bin/sh
# tests/launcher/run.sh - the host's installer and `trinix update`, against
# a fake mirror.trinixos.com of releases made here (a stub emulator, the
# real launchers), served from out/test-launcher over HTTPS with a
# certificate of its own (CURL_CA_BUNDLE): install.sh piped to sh installs
# one release; `trinix update` says when it is the newest, takes newer
# ones in the release line's order (rc.9 < rc.10 < final < 0.1.10),
# refuses an archive that does not match SHA256SUMS and (with minisign)
# SHA256SUMS that the release key did not sign, leaves the disk and the
# old release alone, and changes nothing for a launcher the installer did
# not put in place. install.sh and trinix carry the same fetch-and-check
# code, and so do install.ps1 and trinix.ps1 (checked here). With pwsh
# (or docker with mcr.microsoft.com/powershell already pulled) the same
# for Windows: tests/launcher/ps.ps1 over plain HTTP. HOME and every
# TRINIX_* path point into out/test-launcher.
cd "$(dirname "$0")/../.."
R=$PWD
O=$R/out/test-launcher
rm -rf $O
mkdir -p $O/mirror/dist $O/stage $O/home $O/data/trivm
fail=0
ok() { echo "ok   launcher: $1"; }
bad() { echo "FAIL launcher: $1"; fail=1; }
for t in curl tar openssl python3; do
    command -v $t > /dev/null || { echo "FAIL launcher: no $t"; exit 1; }
done
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }

# the shared parts: the same text (but for the indent)
shared() { sed -n '/^ *#--- shared/,/^ *#--- end of the shared part/p' "$1" | sed 's/^ *//'; }
for p in install.sh:trinix install.ps1:trinix.ps1; do
    a=emulator/launcher/${p%:*} b=emulator/launcher/${p#*:}
    shared $a > $O/shared.a
    shared $b > $O/shared.b
    if [ "$(wc -l < $O/shared.a)" -gt 20 ] && cmp -s $O/shared.a $O/shared.b; then ok "$a and $b share their fetch and check"
    else bad "the shared parts of $a and $b differ"; diff $O/shared.a $O/shared.b | head -20; fi
done

# the release key, when there is a minisign to make and check signatures
pub=
if command -v minisign > /dev/null; then
    minisign -G -W -p $O/key.pub -s $O/key.sec > /dev/null 2>&1 || bad "minisign -G"
    pub=$(sed -n 2p $O/key.pub)
fi
sed "s|@RELEASE_PUB@|$pub|" emulator/launcher/install.sh > $O/install.sh    # as the site fills it in

HOSTS="macos-arm64 macos-x86_64 linux-x86_64 linux-arm64 windows-x86_64 windows-arm64"
release() {   # release VERSION: its archives for every host, SHA256SUMS, signed
    v=$1 d=$O/mirror/dist/$1
    rm -rf $d
    mkdir -p $d
    for h in $HOSTS; do
        n=trinix-$v-$h s=$O/stage/trinix-$v-$h
        rm -rf $s
        mkdir -p $s/firmware
        echo $v > $s/VERSION
        echo "bios.trx of $v" > $s/firmware/bios.trx
        echo "bios.elf of $v" > $s/firmware/bios.elf
        [ -z "$pub" ] || cp $O/key.pub $s/release.pub
        case $h in
        windows-*)
            cp emulator/launcher/trinix.ps1 emulator/launcher/trinix.cmd $s/
            echo "trivm.exe of $v" > $s/trivm.exe
            (cd $O/stage && python3 -I -m zipfile -c $d/$n.zip $n) ;;
        *)
            cp emulator/launcher/trinix $s/
            printf '#!/bin/sh\necho "trivm %s $*"\n' $v > $s/trivm
            chmod 755 $s/trinix $s/trivm
            tar -czf $d/$n.tar.gz -C $O/stage $n ;;
        esac
    done
    (cd $d && for f in *.tar.gz *.zip; do echo "$(sha $f)  $f"; done) > $d/SHA256SUMS
    [ -z "$pub" ] || minisign -S -s $O/key.sec -m $d/SHA256SUMS -t "trinix $v" > /dev/null 2>&1 || bad "minisign -S"
}
latest() { echo $1 > $O/mirror/dist/latest; }

openssl req -x509 -newkey rsa:2048 -nodes -keyout $O/tls.key -out $O/tls.pem -days 2 \
    -subj /CN=127.0.0.1 -addext subjectAltName=IP:127.0.0.1 > $O/openssl.log 2>&1 ||
    { echo "FAIL launcher: openssl req"; cat $O/openssl.log; exit 1; }
python3 -I tests/launcher/httpsdir.py $O/mirror $O/tls.pem $O/tls.key > $O/port 2> $O/https.log &
srv=$!
srv2=
ctr= psh=
trap 'kill $srv $srv2 $psh 2> /dev/null; wait $srv $srv2 2> /dev/null
      [ -z "$ctr" ] || env HOME=$RHOME docker rm -f $ctr > /dev/null 2>&1' EXIT
trap 'exit 1' INT TERM
i=0
while [ ! -s $O/port ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
[ -s $O/port ] || { echo "FAIL launcher: the mirror did not start"; cat $O/https.log; exit 1; }
U=https://127.0.0.1:$(cat $O/port)

RHOME=$HOME
export HOME=$O/home TRINIX_HOME=$O/data TRINIX_MIRROR=$U TRINIX_DOWNLOADS=$U/dist CURL_CA_BUNDLE=$O/tls.pem
unset TRINIX_PREFIX TRINIX_BIN TRINIX_VERSION TRINIX_NO_INIT TRINIX_EMULATOR XDG_DATA_HOME
P=$HOME/.trinix
T=$HOME/.local/bin/trinix
head -c 65536 /dev/urandom > $O/data/trivm/disk.img     # the user's disk: it must stay
disk=$(sha $O/data/trivm/disk.img)
now() { readlink $P/current; }
run() {       # run ARGS...: trinix's output in $O/out, its status returned
    "$@" > $O/out 2>&1
}
has() { grep -q -- "$1" $O/out; }
show() { sed 's/^/    /' $O/out; }
same() {      # same VERSION: current still points at it, the disk as it was, no half-installed ones
    [ "$(now)" = "$1" ] && [ "$(sha $O/data/trivm/disk.img)" = "$disk" ] && [ -z "$(ls -d $P/*.new 2> /dev/null)" ]
}

# install.sh, piped to sh as from curl
release 0.1.9-rc.9
latest 0.1.9-rc.9
run sh < $O/install.sh
if [ $? -eq 0 ] && same 0.1.9-rc.9 && [ -x $P/0.1.9-rc.9/trinix ] && [ -L $T ] && has "your disk stays"; then
    ok "install.sh piped to sh installs 0.1.9-rc.9, the disk stays"
else bad "install.sh"; show; fi
if [ -n "$pub" ]; then
    has "SHA256SUMS signed by the release key" && ok "install.sh checks the release's signature" || { bad "install.sh: signature"; show; }
else
    ok "install.sh: no minisign here, the signature not checked (skipped)"
fi

run $T update
[ $? -eq 0 ] && same 0.1.9-rc.9 && has "trinix 0.1.9-rc.9 is the newest release" && has "sysupdate updates the base" &&
    ok "update: the newest already, says so" || { bad "update when the newest"; show; }
run $T update --version 0.1.9-rc.8
[ $? -eq 0 ] && same 0.1.9-rc.9 && has "0.1.9-rc.8 is not newer than this trinix, 0.1.9-rc.9: nothing to do" &&
    ok "update --version: an older one is not taken" || { bad "update --version older"; show; }
run $T update --version 0.1
[ $? -ne 0 ] && same 0.1.9-rc.9 && has "not a version: 0.1" && ok "update --version: not a version refused" ||
    { bad "update --version 0.1"; show; }

release 0.1.9-rc.10
latest 0.1.9-rc.10
run $T update
if [ $? -eq 0 ] && same 0.1.9-rc.10 && [ -x $P/0.1.9-rc.9/trinix ] && has "updating trinix 0.1.9-rc.9 to 0.1.9-rc.10" &&
    has "sysupdate updates the base"; then ok "update: rc.9 to rc.10, the old one and the disk stay"
else bad "update to rc.10"; show; fi
run $T --nonet
[ $? -eq 0 ] && has "^trivm 0.1.9-rc.10 -m 387420489 -c 4 -d $O/data/trivm/disk.img $P/current/firmware/bios.trx" &&
    ok "trinix then runs the new emulator" || { bad "the new emulator"; show; }

# an archive that does not match SHA256SUMS
release 0.1.9
latest 0.1.9
cp $O/mirror/dist/0.1.9/SHA256SUMS $O/sums.good
for f in $O/mirror/dist/0.1.9/*.tar.gz $O/mirror/dist/0.1.9/*.zip; do cp $f $f.good; echo x >> $f; done
run $T update
[ $? -ne 0 ] && same 0.1.9-rc.10 && [ ! -e $P/0.1.9 ] && has "does not match SHA256SUMS: not installing" &&
    ok "update: an archive that does not match SHA256SUMS refused" || { bad "update with a bad archive"; show; }
for f in $O/mirror/dist/0.1.9/*.good; do mv $f ${f%.good}; done
# changed archives, and SHA256SUMS changed to match them, not signed again
if [ -n "$pub" ]; then
    d=$O/mirror/dist/0.1.9
    for f in $d/*.tar.gz $d/*.zip; do cp $f $f.good; echo x >> $f; done
    (cd $d && for f in *.tar.gz *.zip; do echo "$(sha $f)  $f"; done) > $d/SHA256SUMS
    run $T update
    [ $? -ne 0 ] && same 0.1.9-rc.10 && [ ! -e $P/0.1.9 ] && has "not signed by the release key: not installing" &&
        ok "update: SHA256SUMS not signed by the release key refused" || { bad "update with a bad signature"; show; }
    for f in $d/*.good; do mv $f ${f%.good}; done
    cp $O/sums.good $d/SHA256SUMS
else
    ok "update: no minisign here, the signature not checked (skipped)"
fi

run $T update
[ $? -eq 0 ] && same 0.1.9 && has "updating trinix 0.1.9-rc.10 to 0.1.9" && ok "update: rc.10 to the release, 0.1.9" ||
    { bad "update to 0.1.9"; show; }
[ -z "$pub" ] || { has "SHA256SUMS signed by the release key" && ok "update checks the signature with release.pub" ||
    { bad "update: signature"; show; }; }
run $T update --version 0.1.9-rc.10
[ $? -eq 0 ] && same 0.1.9 && has "not newer" && ok "update --version: a release candidate is older than its release" ||
    { bad "update --version rc after the release"; show; }
release 0.1.10
latest 0.1.10
run $T update
[ $? -eq 0 ] && same 0.1.10 && has "updating trinix 0.1.9 to 0.1.10" && ok "update: 0.1.9 to 0.1.10" ||
    { bad "update to 0.1.10"; show; }
run $T where
has "^emulator: $P/current/trivm" && ok "trinix where after the update" || { bad "where"; show; }

# a launcher the installer did not put in place: it only says what is new
latest 0.1.10
mkdir -p $O/loose
cp -R $P/0.1.9 $O/loose/trinix-0.1.9
(cd $O/loose && find . | sort) > $O/loose.before
run $O/loose/trinix-0.1.9/trinix update
rc=$?
(cd $O/loose && find . | sort) > $O/loose.after
[ $rc -eq 0 ] && same 0.1.10 && cmp -s $O/loose.before $O/loose.after && has "trinix 0.1.10 is out" &&
    has "nothing changed" && has "install.sh" && has "sysupdate" &&
    ok "update from an unpacked archive: says what is new, changes nothing" || { bad "update from an unpacked archive"; show; }
run sh emulator/launcher/trinix update
[ $? -ne 0 ] && has "not a release's launcher" && ok "update without VERSION (the source tree's launcher) refused" ||
    { bad "update without VERSION"; show; }

# Windows: trinix.ps1 and install.ps1 under PowerShell, over plain HTTP
IMG=mcr.microsoft.com/powershell
pw= host=127.0.0.1
if command -v pwsh > /dev/null; then
    pw="timeout -k 10 600 pwsh"
elif command -v docker > /dev/null; then          # with the user's HOME: docker's context is there
    case $(uname -m) in arm64|aarch64) a=arm64 ;; *) a=amd64 ;; esac
    for p in linux/$a linux/amd64; do
        env HOME=$RHOME timeout 30 docker image inspect --platform $p $IMG > /dev/null 2>&1 || continue
        net=--network=host
        [ "$(uname -s)" = Darwin ] && net= host=host.docker.internal       # a VM: the host by name
        # named, so the EXIT trap removes it whatever happens to this script;
        # --init, or pwsh as PID 1 ignores the signal timeout sends; no core
        # files (qemu writes them into the working directory)
        ctr=trinix-launcher-test-$$
        pw="env HOME=$RHOME timeout -k 10 600 docker run --rm --init --name $ctr --pull never --platform $p $net"
        pw="$pw --user $(id -u):$(id -g) --ulimit core=0 -e HOME=/tmp"
        # .NET's default heap reservation gets a second pwsh killed under
        # emulation, and 256 MB makes it hang: 1 GB
        pw="$pw -e DOTNET_GCHeapHardLimit=0x40000000 -v $R:$R -w $R $IMG pwsh"
        break
    done
fi
if [ -z "$pw" ]; then
    ok "powershell: no pwsh and no $IMG image here (skipped)"
else
    python3 -I tests/lib/httpdir.py $O/mirror > $O/port2 &
    srv2=$!
    i=0
    while [ ! -s $O/port2 ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
    $pw -NoProfile -NonInteractive -File tests/launcher/ps.ps1 -Root $R -Out $O/ps -Mirror http://$host:$(cat $O/port2) \
        > $O/ps.log 2>&1 &
    psh=$!                     # waited for in the background: a signal to this script ends it
    wait $psh
    rc=$?
    cat $O/ps.log
    [ $rc -eq 0 ] && grep -q "^ok   launcher: ps: " $O/ps.log || bad "powershell (exit $rc)"
fi

# trinix clean: lists earlier releases, half-unpacked ones and a grow's
# leftover copy (an old disk only with --old-disks), removes them with -y;
# this release, current and the disk stay
mkdir -p $P/0.1.9-rc.8.new
echo x > $O/data/trivm/disk.img.grow
echo y > $O/data/trivm/disk.img.old
keepnow=$(now)
run $T clean
if [ $? -eq 0 ] && has "/0.1.9-rc.8.new$" && has "/disk.img.grow$" && ! has "/disk.img.old$" && ! has "/$keepnow$" &&
    has "kept, as your files may be on them: .*disk.img.old (1 MB); --old-disks adds them" &&
    [ -d $P/0.1.9-rc.8.new ] && [ -f $O/data/trivm/disk.img.grow ]; then ok "clean: lists, removes nothing"
else bad "clean (list)"; show; fi
older=$(ls -d $P/0.1.* | grep -v "/$keepnow$" | grep -v '\.new$' | head -1)
run $T clean -y --old-disks
if [ $? -eq 0 ] && [ ! -e $P/0.1.9-rc.8.new ] && [ ! -e $O/data/trivm/disk.img.grow ] && [ ! -e $O/data/trivm/disk.img.old ] &&
    { [ -z "$older" ] || [ ! -e "$older" ]; } && [ "$(now)" = "$keepnow" ] && [ -x $P/$keepnow/trinix ] && [ "$(sha $O/data/trivm/disk.img)" = "$disk" ]; then
    ok "clean -y --old-disks: removes them; this release, current and the disk stay"
else bad "clean -y"; show; fi
run $T clean
[ $? -eq 0 ] && has "nothing to clean" && ok "clean: then nothing to clean" || { bad "clean again"; show; }

# trinix grow: disks made before 0.1.0-rc.18 (2187 inodes on trivm,
# 4096 on riscv64) get as many inodes as a new one, through the
# emulator's own tfs (trivm tfs grow), their files kept; again, nothing
# to do; and not while an emulator runs on the disk
grow_one() {   # grow_one MACHINE MKFS OLDINODES KERNEL WANT
    G=$O/grow-$1
    mkdir -p $G/$1
    out/tfs $2 $G/$1/disk.img 4000 $3 $4 > /dev/null || { bad "grow $1: mkfs"; return; }
    echo "kept by grow" > $G/mark
    out/tfs put $G/$1/disk.img $G/mark /mark
    out/tfs mkdir $G/$1/disk.img /d
    for i in $(seq 1 30); do out/tfs put $G/$1/disk.img $G/mark /d/f$i; done
    TRINIX_HOME=$G TRINIX_EMULATOR=$R/out/trivm sh emulator/launcher/trinix grow --machine $1 --blocks 5000 > $G/log 2>&1 ||
        { bad "grow $1: $(cat $G/log)"; return; }
    f=$(out/tfs fsck $G/$1/disk.img | tail -1)
    case "$f" in *"/$5 inodes, "*"/"*" data blocks in use; clean") ok "grow $1: $f" ;; *) bad "grow $1: fsck says $f" ;; esac
    [ "$(out/tfs cat $G/$1/disk.img /d/f30)" = "kept by grow" ] && [ "$(out/tfs cat $G/$1/disk.img /mark)" = "kept by grow" ] &&
        ok "grow $1: the files are there" || bad "grow $1: a file was lost"
    [ ! -e $G/$1/disk.img.grow ] || bad "grow $1: the copy is left over"
    TRINIX_HOME=$G TRINIX_EMULATOR=$R/out/trivm sh emulator/launcher/trinix grow --machine $1 > $G/log2 2>&1 &&
        grep -q "already" $G/log2 && ok "grow $1 again: nothing to do" || bad "grow $1 again: $(cat $G/log2)"
}
grow_one trivm mkfs 2187 out/kernel.trx 19682
grow_one riscv64 mkfs8 4096 out/riscv64/kernel.elf 16397
G=$O/grow-busy; mkdir -p $G/trivm; cp $O/grow-trivm/trivm/disk.img $G/trivm/disk.img
python3 -c 'import time; time.sleep(30)' -d $G/trivm/disk.img &   # as ps shows an emulator: "-d DISK"
busy=$!
sleep 1
if TRINIX_HOME=$G TRINIX_EMULATOR=$R/out/trivm sh emulator/launcher/trinix grow > $G/log 2>&1; then bad "grow ran beside a running emulator"
else grep -q "is running" $G/log && ok "grow: not while trinix runs on the disk" || bad "grow beside a running emulator: $(cat $G/log)"; fi
kill $busy 2> /dev/null

[ $fail -eq 0 ] && rm -rf $O
exit $fail
