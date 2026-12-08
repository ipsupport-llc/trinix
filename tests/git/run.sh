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
# GIT_PART=v0: the clone, fetch and pull over protocol v0 (70000 refs
# advertised); GIT_PART=review: review.ty in the guest; unset, the rest.
# Each part has its own disk, repositories and servers and runs beside
# the others (tests/run-all.sh: git, gitv0, gitreview and their rv64).
PART=${GIT_PART:-core}
if [ "$M" = trivm ] && [ "$PART" = core ]; then
    timeout 240 python3 tests/git/review.py || exit 1     # host-side, once
fi
case $M in
trivm) N=git; emu="-n"; boot=out/bios.trx ;;
riscv64) N=rv64git; emu="-m rv64 --no-host-calls -n"; boot=out/riscv64/bios.elf ;;
*) exit 2 ;;
esac
case $PART in core) ;; v0) N=${N}v0 ;; review) N=${N}review ;; *) echo "FAIL $N: GIT_PART is v0 or review"; exit 2 ;; esac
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
    printf 'higher Unicode: \360\237\231\202\n' > high.txt
    seq 1 400 > big.txt
    git add -A && git commit -qm first
    for k in 2 3 4 5 6 7 8; do
        seq 1 400 | sed "s/^$((k))0\$/$k-edit/" > big.txt
        git commit -aqm "edit $k"
    done
    git branch remote-topic
    git tag host-light
    git tag -a host-tag -m "host annotation"
    tip=$(git rev-parse HEAD) || exit 1
    # 70000 pull refs written into packed-refs at once (update-ref makes
    # each a file first: minutes on a busy CI disk); without "sorted" in
    # its header git sorts them, and pack-refs writes the file sorted
    git pack-refs --all || exit 1
    p=$(git rev-parse --git-dir)/packed-refs
    { sed '1s/ sorted//' "$p"; awk -v tip="$tip" 'BEGIN { for (i=1; i<=70000; i++) print tip " refs/pull/" i "/head" }'; } > "$p.new" &&
        mv "$p.new" "$p" || exit 1
    git pack-refs --all || exit 1
    git repack -adq || exit 1
    git config http.uploadpack true
) || exit 1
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
fail=0
check() {   # check LABEL REGEX [COUNT]
    n=$(grep -c -- "$2" $L)
    if [ "$n" = "${3:-1}" ]; then echo "ok   $N: $1"; else echo "FAIL $N: $1 ($n times '$2' in $L, wanted ${3:-1})"; fail=1; fi
}
clean() { sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/$1.raw > $O/$1.log; }

if [ "$PART" = v0 ]; then
    timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console1.raw 2>&1 <<EOS
pkg update > /dev/null; pkg install git; echo "install status \$?"
?^install status
git clone $G/v0/orig /legacy; echo "v0 clone status \$?"
?^v0 clone status
shutdown 0
EOS
    rc=$?
    clean console1; L=$O/console1.log
    [ $rc -eq 0 ] || { echo "FAIL $N: boot 1 exited $rc (log $L)"; fail=1; }
    check "pkg installs git" '^install status 0$'
    check "v0 clone with 70000 pull refs" '^v0 clone status 0$'
        if [ "$M" = trivm ]; then
        check "a lossy warning for the clone" '^git: warning: high.txt cannot be represented exactly on trivm$'
    fi
    ( cd $O/srv/orig && echo pulled-change >> pulled.txt && git add pulled.txt && git commit -qm "host pull commit" )
    timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console2.raw 2>&1 <<EOS
cd /legacy; git fetch; echo "v0 fetch status \$?"; git pull; echo "v0 pull status \$?"; test -f pulled.txt; echo "v0 pulled file \$?"
?^v0 pulled file
shutdown 0
EOS
    rc=$?
    clean console2; L=$O/console2.log
    [ $rc -eq 0 ] || { echo "FAIL $N: boot 2 exited $rc (log $L)"; fail=1; }
    check "v0 fetch with 70000 pull refs" '^v0 fetch status 0$'
    check "v0 pull with 70000 pull refs" '^v0 pull status 0$'
    check "v0 pull checks out the update" '^v0 pulled file 0$'
    [ $fail -eq 0 ] || tail -20 $O/console1.log $O/console2.log
    [ $fail -eq 0 ] && echo "ok   $N (protocol v0: clone, fetch and pull with 70000 refs advertised)" && rm -rf $O $D
    exit $fail
fi
if [ "$PART" = review ]; then
    timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console1.raw 2>&1 <<EOS
pkg update > /dev/null; pkg install git; echo "install status \$?"
?^install status
ty /review.ty $H; echo "review status \$?"
?^review status
shutdown 0
EOS
    rc=$?
    clean console1; L=$O/console1.log
    [ $rc -eq 0 ] || { echo "FAIL $N: the boot exited $rc (log $L)"; fail=1; }
    check "pkg installs git" '^install status 0$'
    check "review regressions finish" '^REVIEW-DONE$'
    check "review regressions pass" '^FAIL review:' 0
    check "review program runs" '^review status 0$'
    # the repositories review.ty made, out of the image: the host's git agrees
    for repo in checks daily; do
        python3 -I tests/git/export.py "$D" "/$repo/.git" "$O/$repo/.git" || exit 1
        if git -C "$O/$repo" fsck > "$O/$repo.fsck" 2>&1; then
            echo "ok   $N: host fsck on $repo"
        else echo "FAIL $N: host fsck on $repo"; cat "$O/$repo.fsck"; fail=1; fi
    done
    [ $fail -eq 0 ] || tail -30 $L
    [ $fail -eq 0 ] && echo "ok   $N (review.ty: the review regressions in the guest)" && rm -rf $O $D
    exit $fail
fi

# boot 1: install, clone, look around
timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console1.raw 2>&1 <<EOS
git help; echo "no git \$?"
pkg update > /dev/null; pkg install git; echo "install status \$?"
?^install status
git clone $G/v2/orig /r; echo "clone status \$?"
?^clone status
cd /r; git status > /tmp/git-status; test "\$(cat /tmp/git-status)" = "On branch main"; echo "fresh status clean \$?"
git diff > /tmp/git-diff; test ! -s /tmp/git-diff; echo "fresh diff empty \$?"
echo edited > high.txt; git diff; echo "edited diff status \$?"; git restore high.txt; echo "Unicode restore status \$?"
git status > /tmp/git-status; test "\$(cat /tmp/git-status)" = "On branch main"; echo "restored status clean \$?"
git branch -r; git branch -a; echo REMOTES-DONE
?^REMOTES-DONE
cd /r; git tag -l; git checkout host-tag; git checkout main; git log --oneline; git cat-file -t HEAD; git cat-file -p HEAD:cyr.txt; cat cyr.txt; echo CLONE-SEEN
?^CLONE-SEEN
git config user.name Guest; git config user.email g@trinix; git config user.name
git branch; git checkout -b side; git checkout main; echo BRANCHES-DONE
?^BRANCHES-DONE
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
check "git is not in the base" '^no git 127$'
check "pkg installs it" '^install status 0$'
check "v2 clone with 70000 pull refs" "^Cloned into '/r' (.* objects, branch main)\$"
check "clone status 0" '^clone status 0$'
check "fresh checkout status is clean" '^fresh status clean 0$'
check "fresh checkout diff is empty" '^fresh diff empty 0$'
check "diff of edited Unicode file exits cleanly" '^edited diff status 0$'
check "restore of Unicode file succeeds" '^Unicode restore status 0$'
check "restored Unicode file is clean" '^restored status clean 0$'
check "remote-only branches" '^  origin/remote-topic$'
check "all branches include remotes" '^  remotes/origin/remote-topic$'
if [ "$M" = trivm ]; then
    check "one lossy warning per write (the clone and the restore)" '^git: warning: high.txt cannot be represented exactly on trivm$' 2
    check "trivm diff reports the unsupported text" '^Files a/high.txt and b/high.txt cannot be shown on trivm$'
else
    check "no lossy checkout warning on riscv64" '^git: warning: high.txt' 0
    check "riscv64 diff shows the edit" '^[+]edited$'
fi
check "the remote's log" '^[0-9a-f]* first$'
check "HEAD is a commit" '^commit$'
check "a blob of HEAD's tree" '^привет, тринекс$' 2
check "config set and get" '^Guest$'
check "branch and checkout" '^Switched to a new branch .side.$'
check "and back to main" "^Switched to branch 'main'\$" 2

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
printf '*.tmp\n!keep.tmp\nbuild/\n' > .gitignore; echo ignored > junk.tmp; echo included > keep.tmp; mkdir build; echo ignored > build/file
cd sub; echo nested > local; git add ./local ../keep.tmp; cd ..; git add -A; git commit -m "ignore and subdirectory"; git tag -a guest-tag -m "guest annotation"; git tag guest-light HEAD~1; git tag -l; git checkout guest-tag; git checkout main; echo FEATURES-DONE
?^FEATURES-DONE
git config remote.up.url $G/bare.git; git push up; echo "push status \$?"
?^push status
git push up guest-tag; git push up guest-light; echo TAGS-PUSHED
?^TAGS-PUSHED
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

# A small update must not re-fetch the clone's history.
out/tfs getb $D /r/.git/objects/pack/pack-f0.pack $O/clone.pack
out/tfs getb $D /r/.git/objects/pack/pack-f1.pack $O/update.pack
initial=$(wc -c < $O/clone.pack)
update=$(wc -c < $O/update.pack)
if [ "$update" -lt "$initial" ] && [ "$update" -lt 1024 ]; then
    echo "ok   $N: incremental pack $update bytes (clone $initial bytes)"
else echo "FAIL $N: incremental pack $update bytes (clone $initial bytes)"; fail=1; fi

# Both sides move: pull must create a merge and send both histories.
git clone -q $O/srv/bare.git $O/peer
(
    cd $O/peer
    echo host-divergence > host.txt
    git add host.txt && git commit -qm "host divergence" && git push -q
    git tag -a remote-tag -m "remote annotation" && git push -q origin remote-tag
)
timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console3.raw 2>&1 <<EOS
cd /r; echo guest-divergence > local.txt; git add local.txt; git commit -m "guest divergence"; git pull up; echo "merge pull status \$?"; cat host.txt; git tag -l
?^merge pull status
git push up; echo "merge push status \$?"
?^merge push status
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console3.raw > $O/console3.log
L=$O/console3.log
[ $rc -eq 0 ] || { echo "FAIL $N: boot 3 exited $rc"; fail=1; }
check "diverged pull merges" '^merge pull status 0$'
check "merge pushes" '^merge push status 0$'
check "remote tag fetched" '^remote-tag$'
check "merged remote file" '^host-divergence$'

# Overlapping edits: abort once, then resolve in trinix and push.
(
    cd $O/peer
    git pull -q --ff-only
    echo remote-conflict > f.txt
    git commit -aqm "remote conflict" && git push -q
)
timeout 1200 python3 -I tests/lib/drive.py -t 900 -- out/trivm $emu -d $D $boot > $O/console4.raw 2>&1 <<EOS
cd /r; echo guest-conflict > f.txt; git add f.txt; git commit -m "guest conflict"; git pull up; echo "conflict pull status \$?"; git status; cat f.txt; git commit -m unresolved; echo "unresolved status \$?"
?^unresolved status
git merge --abort; cat f.txt; git pull up; echo resolved-conflict > f.txt; git add f.txt; git commit -m "resolved merge"; git push up; echo "resolved push status \$?"
?^resolved push status
shutdown 0
EOS
rc=$?
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g; s/^[^ ]*[$#] //' $O/console4.raw > $O/console4.log
L=$O/console4.log
[ $rc -eq 0 ] || { echo "FAIL $N: boot 4 exited $rc"; fail=1; }
check "conflicting pull stops" '^conflict pull status 1$'
check "unmerged status" '^UU f.txt$'
check "conflict markers" '^<<<<<<< HEAD$'
check "unresolved commit refused" '^unresolved status 1$'
check "abort restores ours" '^guest-conflict$' 2
check "resolved merge pushes" '^resolved push status 0$'

# the guest's .git out of the image: the host's git must agree with it
mkdir -p $O/repo
python3 -I tests/git/export.py "$D" /r/.git "$O/repo/.git" || exit 1
# The guest supplies Git pack indexes; the host must accept them directly.
for p in $O/repo/.git/objects/pack/*.idx; do
    git verify-pack "$p" > /dev/null 2>&1 || { echo "FAIL $N: pack index $p"; fail=1; }
done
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
gh=$(printf 'resolved-conflict\n' | git hash-object --stdin)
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
if git -C $O/srv/bare.git cat-file -p guest-tag | grep -q 'guest annotation' &&
    git -C $O/srv/bare.git rev-parse guest-light > /dev/null &&
    [ "$(git -C $O/srv/bare.git show main:f.txt)" = "resolved-conflict" ] &&
    [ "$(git -C $O/srv/bare.git rev-list --parents -1 main | wc -w | tr -d ' ')" = 3 ]; then
    echo "ok   $N: host reads pushed tags and resolved merge parents"
else echo "FAIL $N: pushed tags or resolved merge"; fail=1; fi
if git -C $O/repo ls-files | grep -q '^sub/local$' &&
    git -C $O/repo ls-files | grep -q '^keep.tmp$' &&
    ! git -C $O/repo ls-files | grep -E '^(junk.tmp|build/file)$'; then
    echo "ok   $N: subdirectory paths and ignore rules"
else echo "FAIL $N: subdirectory paths or ignore rules"; fail=1; fi
[ $fail -eq 0 ] || tail -40 $O/console1.log $O/console2.log $O/console3.log $O/console4.log
[ $fail -eq 0 ] && echo "ok   $N (clone, pull, commit, push; ignore and paths; incremental fetch; merge/conflict/abort; tags; host fsck and indexes)"
[ $fail -eq 0 ] && rm -rf $O $D
exit $fail
