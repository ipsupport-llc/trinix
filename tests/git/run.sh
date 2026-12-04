#!/bin/sh
# tests/git/run.sh [trivm|riscv64] - suite git (rv64git on riscv64):
# git(1), the package git (pkg/src/git/git.ty), against the host's git
# over the smart HTTP protocol (tests/lib/githttpd.py serves git
# http-backend for repositories under $O/srv; the guest reaches it as
# 10.0.2.2). The host's git makes a repository (a file that changes over
# commits, so the packs carry deltas, and a file in Cyrillic), the
# guest clones it, and between the two boots the remote moves, so the
# pull of boot 2 has a fast-forward to make; then the guest commits and
# pushes to a bare repository the host checks with git fsck and git
# log; the guest's own .git comes out of the disk image with tfs and
# gets the same fsck.
cd "$(dirname "$0")/../.."
M=${1:-trivm}
timeout 60 python3 tests/git/review.py || exit 1
case $M in
trivm) N=git; emu="-n"; boot=out/bios.trx ;;
riscv64) N=rv64git; emu="-m rv64 --no-host-calls -n"; boot=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
O=out/test-$N
D=$O.img
rm -rf $O
mkdir -p $O
R=$(cat os/release)
[ -f out/mirror/releases/$R/$M/index ] || { echo "FAIL $N: no out/mirror (make mirror)"; exit 1; }
cp -R out/mirror $O/mirror

# the repositories the guest talks to: orig (clone source, then the
# pull's move) and bare.git (the push's target)
mkdir -p $O/srv
export GIT_AUTHOR_NAME=Host GIT_AUTHOR_EMAIL=h@host GIT_COMMITTER_NAME=Host GIT_COMMITTER_EMAIL=h@host
git init -q -b main --template= $O/srv/orig
(
    cd $O/srv/orig
    printf 'line one\nline two\n' > f.txt
    printf 'привет, тринекс\n' > cyr.txt
    printf 'delete me\n' > gone.txt
    seq 1 400 > big.txt
    git add -A && git commit -qm first
    for k in 2 3 4 5 6 7 8; do
        seq 1 400 | sed "s/^$((k))0\$/$k-edit/" > big.txt
        git commit -aqm "edit $k"
    done
    git repack -adq
    git config http.uploadpack true
)
git init -q --bare -b main --template= $O/srv/bare.git
git -C $O/srv/bare.git config http.receivepack true

python3 -I tests/lib/githttpd.py $O/srv > $O/gport &
gsrv=$!
python3 -I tests/lib/httpdir.py $O/mirror > $O/mport &
msrv=$!
python3 -I tests/lib/githostile.py > $O/hport &
hsrv=$!
trap 'kill $gsrv $msrv $hsrv 2>/dev/null; wait $gsrv $msrv $hsrv 2>/dev/null' EXIT INT TERM
TRINIX_NO_TRILM=1 MACHINE=$M sh os/mkdisk.sh $D > $O/mkdisk.log 2>&1 || { echo "FAIL $N: mkdisk"; cat $O/mkdisk.log; exit 1; }
out/tfs put $D tests/lib/autologin /etc/autologin
i=0
while { [ ! -s $O/gport ] || [ ! -s $O/mport ] || [ ! -s $O/hport ]; } && [ $i -lt 600 ]; do sleep 0.1; i=$((i + 1)); done
[ -s $O/gport ] && [ -s $O/mport ] && [ -s $O/hport ] || { echo "FAIL $N: the git server or the mirror did not start"; exit 1; }
printf 'mirror http://mirror.trinixos.com:%s/\n' $(cat $O/mport) > $O/pkg.conf
out/tfs put $D $O/pkg.conf /etc/pkg.conf
G=http://10.0.2.2:$(cat $O/gport)
H=http://10.0.2.2:$(cat $O/hport)
out/tfs put $D tests/git/review.ty /review.ty

# boot 1: install, clone, look around
timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console1.raw 2>&1 <<EOS
git help; echo "no git \$?"
pkg update > /dev/null; pkg install git; echo "install status \$?"
?^install status
git clone $G/orig /r; echo "clone status \$?"
?^clone status
cd /r; git log --oneline; git cat-file -t HEAD; git cat-file -p HEAD:cyr.txt; cat cyr.txt; echo CLONE-SEEN
?^CLONE-SEEN
git config user.name Guest; git config user.email g@trinix; git config user.name
git branch; git checkout -b side; git checkout main; echo BRANCHES-DONE
?^BRANCHES-DONE
ty /review.ty $H; echo "review status \$?"
?^review status
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console1.raw > $O/console1.log
L=$O/console1.log
fail=0
[ $rc -eq 0 ] || { echo "FAIL $N: boot 1 exited $rc (log $L)"; fail=1; }
check() {   # check LABEL REGEX [COUNT]
    n=$(grep -c -- "$2" $L)
    if [ "$n" = "${3:-1}" ]; then echo "ok   $N: $1"; else echo "FAIL $N: $1 ($n times '$2' in $L, wanted ${3:-1})"; fail=1; fi
}
check "review regressions finish" '^REVIEW-DONE$'
check "review regressions pass" '^FAIL review:' 0
check "review program runs" '^review status 0$'
check "git is not in the base" '^no git 127$'
check "pkg installs it" '^install status 0$'
check "clone over smart HTTP" "^Cloned into '/r' (.* objects, branch main)\$"
check "clone status 0" '^clone status 0$'
check "the remote's log" '^[0-9a-f]* first$'
check "HEAD is a commit" '^commit$'
check "a blob of HEAD's tree" '^привет, тринекс$' 2
check "config set and get" '^Guest$'
check "branch and checkout" '^Switched to a new branch .side.$'
check "and back to main" "^Switched to branch 'main'\$"

# the remote moves: a new commit in orig for the guest's pull
(
    cd $O/srv/orig
    echo pulled-change >> pulled.txt
    git add pulled.txt && git commit -qm "host pull commit"
)

# boot 2: pull the fast-forward, commit in the guest, push to the bare repo
timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console2.raw 2>&1 <<EOS
cd /r; git pull; echo "pull status \$?"; cat pulled.txt
?^pull status
echo guest-change >> f.txt; printf 'файл из триникса\n' > new.txt; mkdir sub; echo executable > sub/run; chmod +x sub/run; ln -s run sub/link; git rm gone.txt; git add -A; git status; git commit -m "guest commit"; echo "commit status \$?"
?^commit status
git log --oneline; git hash-object f.txt
git config remote.up.url $G/bare.git; git push up; echo "push status \$?"
?^push status
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console2.raw > $O/console2.log
L=$O/console2.log
[ $rc -eq 0 ] || { echo "FAIL $N: boot 2 exited $rc (log $L)"; fail=1; }
check "pull fast-forwards" '^pull status 0$'
check "the pulled file is there" '^pulled-change$'
check "status before commit" '^A  new.txt$'
check "the guest commits" '^commit status 0$'
check "its log has both" '^[0-9a-f]* guest commit$'
check "push over smart HTTP" '^push status 0$'

# the guest's .git out of the image: the host's git must agree with it
mkdir -p $O/repo
tfsget() {  # tfsget GUEST-DIR HOST-DIR [DEPTH]: a directory's files, recursively
    [ "${3:-0}" -ge 32 ] && return 0
    out/tfs ls "$D" "$1" 2>/dev/null | while read -r ino mode size name; do
        [ -z "$name" ] && continue
        [ "$name" = "." ] || [ "$name" = ".." ] && continue
        if [ "$mode" = 1 ]; then               # T_DIR; a file's ls also exits 0
            mkdir -p "$2/$name"
            tfsget "$1/$name" "$2/$name" $((${3:-0} + 1))
        else
            out/tfs getb "$D" "$1/$name" "$2/$name" 2>/dev/null
        fi
    done
}
tfsget /r/.git $O/repo/.git
# the guest's objects are packs without .idx (pack-fN/pack-lN.pack:
# a file name has 23 characters in trinix); index them for the host
for p in $O/repo/.git/objects/pack/*.pack; do git index-pack "$p" > /dev/null; done
if git -C $O/repo fsck > $O/fsck.out 2>&1; then
    echo "ok   $N: host fsck on the guest's repository"
else
    echo "FAIL $N: host fsck on the guest's repository"; cat $O/fsck.out; fail=1
fi
if git -C $O/repo ls-files -s > $O/index.out &&
    grep -q '^100755 .*sub/run$' $O/index.out &&
    grep -q '^120000 .*sub/link$' $O/index.out &&
    ! grep -q 'gone.txt$' $O/index.out; then
    echo "ok   $N: host reads index, nested executable, symlink and deletion"
else
    echo "FAIL $N: host index modes or deletion"; fail=1
fi
if git -C $O/repo log --oneline | grep -q "guest commit"; then
    echo "ok   $N: host log sees the guest's commit"
else
    echo "FAIL $N: host log sees the guest's commit"; fail=1
fi
out/tfs getb $D /r/f.txt $O/f.txt
gf=$(git hash-object $O/f.txt)
gh=$(printf 'line one\nline two\nguest-change\n' | git hash-object --stdin)
if [ "$gf" = "$gh" ]; then
    echo "ok   $N: the same file hashes the same in trinix and on the host"
else
    echo "FAIL $N: guest blob $gf, host $gh"; fail=1
fi

if git -C $O/srv/bare.git fsck > $O/fsck2.out 2>&1; then
    echo "ok   $N: host fsck on the bare repository"
else
    echo "FAIL $N: host fsck on the bare repository"; cat $O/fsck2.out; fail=1
fi
if git -C $O/srv/bare.git log --oneline main | grep -q "guest commit"; then
    echo "ok   $N: the bare repository's log has the guest's commit"
else
    echo "FAIL $N: the bare repository's log has the guest's commit"; fail=1
fi
if [ "$(git -C $O/srv/bare.git show main:new.txt 2>/dev/null)" = "файл из триникса" ]; then
    echo "ok   $N: the pushed Cyrillic file survives"
else
    echo "FAIL $N: the pushed Cyrillic file survives"; fail=1
fi
[ $fail -eq 0 ] || tail -40 $O/console1.log $O/console2.log
[ $fail -eq 0 ] && echo "ok   $N (review regressions; hostile HTTP; clone/pull/push; host fsck and index)"
[ $fail -eq 0 ] && rm -rf $O $D
exit $fail
