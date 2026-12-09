#!/bin/sh
# install.sh IMG [STAMP] - install kernel, programs, libraries, headers
# and sources into an existing trinix disk image. User files are kept.
# With STAMP (a file from the last install), only newer files are copied.
# install.sh --update IMG - an update of the base, A/B: the idle base
# tree (/system/A or B, the one the active slot does not use) is cleared
# and written in full, the kernel goes into the other slot bound to it,
# on trial; the next boot runs the new kernel and base together, and a
# fallback brings the old pair back (docs/OS.md "The base: trees A and B").
# MACHINE (trivm, the default, or riscv64) picks the build to install,
# as `make buildworld TARGET=MACHINE` made it: $O holds its objects, $X
# is its programs' suffix, $KFILE its kernel. Every machine's kernel
# goes into a kernel slot (A/B, <sys/boot.h>).
# A release image (release/build.py) sets TRINIX_PKG_KEY_NAME, the name
# the package key gets in /usr/share/pkg/keys (dev by default), and
# TRINIX_PKG_MIRROR_URL, the mirror /etc/pkg.conf names: then /etc/hosts
# no longer sends mirror.trinixos.com to the host (the mock mirror).
set -e
UPDATE=
[ "$1" = --update ] && { UPDATE=1; shift; }
IMG=$1
STAMP=$2
OUT=out
T=$OUT/tfs
MACHINE=${MACHINE:-trivm}
if [ $MACHINE = trivm ]; then O=$OUT/os; X=trx; KFILE=$OUT/kernel.trx; KCOPY=/boot/kernel
else O=$OUT/$MACHINE; X=elf; KFILE=$O/kernel.$X; KCOPY=/boot/kernel.$X; fi
put() {
    if [ -n "$STAMP" ] && [ -f "$STAMP" ] && [ ! "$1" -nt "$STAMP" ]; then return 0; fi
    $T put $IMG "$1" "$2"
}
# tree DIR DEST: DIR's files into DEST, the same tree below it (sorted,
# so parents come first); the directory layout is never listed here
tree() {
    for d in $(find $1 -type d | sort); do $T mkdir $IMG $2${d#$1}; done
    for f in $(find $1 -type f ! -name '.*' ! -name '*~' | sort); do put $f $2${f#$1}; done
}
# The layout (docs/OS.md "The base: trees A and B"): the base lives in a
# tree, /system/A or /system/B, which the kernel puts under /usr (tfs
# resolves /usr the same way: the active slot's tree, or $TFS_TREE);
# /bin, /sbin and /lib are links into it, and so are the base's scripts
# /etc/rc.d and /etc/defaults. /etc, /home, /var and /boot are outside
# the pair. A disk of the layout before (a real /bin) is not updated.
if $T ls $IMG / 2>/dev/null | grep -q '^ *[0-9]* 1 .* bin$'; then
    echo "install: $IMG has the layout before the base trees (a real /bin); make a new image (./trinix.sh --fresh)" >&2
    exit 1
fi
for d in /system /system/A /system/B /usr; do $T mkdir $IMG $d; done
if [ -n "$UPDATE" ]; then                          # write the idle tree, all of it
    act=$($T boot $IMG | sed -n 's/^active \([AB]\),.*/\1/p')
    cur=$($T boot $IMG | sed -n "s/^slot $act: .*, tree \([AB]\)\$/\1/p")
    [ "$cur" = A ] && idle=B || idle=A
    $T cleartree $IMG $idle
    export TFS_TREE=$idle
    STAMP=
    echo "install: updating base tree $idle (the running one is ${cur:-A})"
fi
for d in /usr/bin /usr/sbin /usr/libexec /usr/lib /usr/lib/modules /usr/include /usr/src /usr/share /usr/share/doc \
         /usr/share/doc/examples /usr/share/doc/handbook /usr/share/doc/reference /usr/share/man /usr/share/nn \
         /usr/share/pkg /usr/share/pkg/keys /usr/share/licenses \
         /usr/etc /usr/etc/defaults /usr/etc/rc.d; do
    $T mkdir $IMG $d
done
for d in /root /proc /boot /dev /tmp /etc /home /home/user /var /var/www /var/db /var/db/nn /dev/pts \
         /etc/dropbear /run /var/run /var/log; do
    $T mkdir $IMG $d
done
for l in bin sbin lib; do $T symlink $IMG /usr/$l /$l; done
for l in rc.d defaults; do $T symlink $IMG /usr/etc/$l /etc/$l; done
$T mknod $IMG /dev/console 1 0
$T mknod $IMG /dev/null 2 0
$T mknod $IMG /dev/tty 8 0                         # the controlling terminal
for i in 0 1 2 3 4 5 6 7; do                       # pseudo-terminals
    $T mknod $IMG /dev/pty$i 6 $i
    $T mknod $IMG /dev/pts/$i 7 $i
done
$T mknod $IMG /dev/zero 3 0
$T mknod $IMG /dev/random 4 0
$T mknod $IMG /dev/urandom 4 0
$T mknod $IMG /dev/bpf 9 0
$T mknod $IMG /dev/mmcblk1p1 10 0                    # a board's SD boot partition, raw (bootfat(8))
n=0
for d in a b c d e f g h; do                       # USB sticks, raw, in the order found (blkdev.c)
    $T mknod $IMG /dev/sd$d 12 $n
    n=$((n + 1))
done
for i in 0 1 2 3; do                               # the screen's terminals (vt.c)
    $T mknod $IMG /dev/ttyv$i 13 $i
done
$T mknod $IMG /dev/disk 5 0
for f in $O/bin/*.$X $O/tests/*.$X; do put $f /bin/$(basename $f .$X); done
for t in halt poweroff reboot; do put $O/bin/shutdown.$X /bin/$t; done
put $O/bin/top.$X /bin/htop
put $O/bin/more.$X /bin/less
# ports in /bin, except SFTP and packages (pkg/recipes: docs/PKG.md)
for f in $O/ports/*/*.$X; do
    [ -f $f ] || continue
    case $f in "$O/ports/sftp-server/sftp-server.$X")
        put "$f" /usr/libexec/sftp-server
        continue ;;
    esac
    [ -f pkg/recipes/$(basename $f .$X).recipe ] && continue
    put $f /bin/$(basename $f .$X)
done
[ -f $O/ports/dropbear/dbclient.$X ] && put $O/ports/dropbear/dbclient.$X /bin/ssh
for f in ports/*/install.trinix; do . $f; done     # ports' data files
# pkg (docs/PKG.md): the program, the release it serves, the keys it
# trusts; sysupdate(8) is pkg under another name (the base's updates)
put $O/pkg/pkg.$X /bin/pkg
$T symlink $IMG pkg /usr/bin/sysupdate
RELEASE=$(cat os/release)
CODENAME=$(cat os/codename 2>/dev/null || true)       # the release line's name besides its number
# the base's version (docs/PKG.md "The base set"): a release's X.Y.Z or
# X.Y.Z-rc.N ($TRINIX_VERSION: release/build.py), else a development
# build, X.Y-dev.N (N: the commits, as the kernel's build id counts them)
VERSION=${TRINIX_VERSION:-$RELEASE-dev.$(git rev-list --count HEAD 2>/dev/null || echo 0)}
echo "$VERSION" | grep -Eqx "$(echo $RELEASE | sed 's/\./\\./g')(\.[0-9]+(-rc\.[0-9]+)?|-dev\.[0-9]+)" ||
    { echo "install: version $VERSION is not one of release $RELEASE (X.Y.Z or X.Y.Z-rc.N)" >&2; exit 1; }
printf 'NAME=trinix\nID=trinix\nVERSION_ID=%s\nVERSION="%s"\nVERSION_CODENAME=%s\nPRETTY_NAME="trinix %s"\nTRINIX_VERSION=%s\nTRINIX_MACHINE=%s\n' \
    $RELEASE "$VERSION${CODENAME:+ ($CODENAME)}" "$(echo "$CODENAME" | tr 'A-Z' 'a-z')" \
    "$VERSION${CODENAME:+ ($CODENAME)}" $VERSION $MACHINE > $IMG.osrel
put $IMG.osrel /usr/lib/os-release
rm -f $IMG.osrel
[ -f out/pkg-key.pub ] && put out/pkg-key.pub /usr/share/pkg/keys/${TRINIX_PKG_KEY_NAME:-dev}.pub
if [ "$MACHINE" = riscv64 ]; then                  # the screen's fonts (vtfont(8)) and the USB keyboards' layouts; trivm has neither
    $T mkdir $IMG /usr/share/vtfont
    vtf=$IMG.unscii-16.vtf                         # beside the image: suites install at once
    python3 -I tools/mkfont.py vtf os/share/fonts/unscii-16.hex $vtf
    gzip -9nf $vtf
    put $vtf.gz /usr/share/vtfont/unscii-16.vtf.gz
    rm -f $vtf.gz
    $T mkdir $IMG /usr/share/kbdmap                 # keyboard layouts (kbdmap(8))
    for f in os/share/kbdmap/*.kbd; do put $f /usr/share/kbdmap/$(basename $f); done
fi
put os/share/doc/welcome /usr/share/doc/welcome
put os/share/doc/AGENTS.md /usr/share/doc/AGENTS.md
for f in os/share/doc/examples/*; do put $f /usr/share/doc/examples/$(basename $f); done
# the documentation: the handbook and the reference (docs/README.md);
# not the plans and logs, which are the project's history
for f in docs/handbook/*.md; do put $f /usr/share/doc/handbook/$(basename $f); done
for f in docs/OS.md docs/NET.md docs/ISA.md docs/ISA-RV64.md docs/TOOLCHAIN.md docs/TOOLCHAIN-RV64.md \
         docs/TOOLCHAIN-TARGETS.md docs/TRYTON.md docs/TRYTON-LIB.md docs/TRYTON-NET.md docs/TRYTON-TNN.md \
         docs/TRYTON-MEMORY.md; do
    put $f /usr/share/doc/reference/$(basename $f)
done
# the manual (man(7)): our pages and the ports' converted ones (make
# buildworld: out/man), less those a package ships (pkg/recipes)
for d in man/man[1-9] $OUT/man/man[1-9]; do
    [ -d $d ] || continue
    $T mkdir $IMG /usr/share/man/${d##*/}
    for f in $d/*.md; do
        grep -q "share/man/${d##*/}/${f##*/} " pkg/recipes/*.recipe && continue
        put $f /usr/share/man/${d##*/}/${f##*/}
    done
done
# the licenses (licenses/README.md): trinix's, and the text of each
# component of the base by others (and of a model it offers), as
# licenses/check.py reads licenses/components; a package carries its own
python3 -I licenses/check.py --disk $MACHINE > $IMG.lic || { echo "install: licenses/check.py failed"; rm -f $IMG.lic; exit 1; }
while read src dst; do put "$src" "$dst"; done < $IMG.lic
rm -f $IMG.lic
# the ternary networks and their programs, on every machine (on a
# binary machine libtnn computes through <tern.h>: the same logits,
# slowly; docs/ARCH-PORT.md "Model files")
for f in nn/digits.tnn nn/digits-test.txt; do put $f /var/db/nn/$(basename $f); done
put nn/trilm/trilm.ty /usr/share/nn/trilm.ty      # the programs are the base's;
put nn/trilm/serve.ty /usr/share/nn/serve.ty      # the weights are data, in /var/db/nn
# TriLM 99M (`make trilm`, not in git): only into an image with room for
# it (some 20000 blocks; the default test images have none and skip it).
# The one host file goes to every machine: tfs put turns its words
# into trytes on trivm and stores its bytes (BCT words) as they are on
# a binary TFS, and the loader reads either form (<tnn.h>). Installed
# whenever the image lacks it and has room (a disk grown later gets it
# on the next install), or when the model is newer than the last
# install. $TRINIX_NO_TRILM=1 leaves it out (suites that count free
# blocks, base sets: it lives outside the tree).
TLM=$OUT/trilm/trilm99m.tlm
[ -n "${TRINIX_NO_TRILM:-}" ] && TLM=/nonexistent
have=0
[ -f $TLM ] && $T ls $IMG /var/db/nn | grep -q ' trilm99m.tlm$' && have=1
if [ -f $TLM ] && { [ $have = 0 ] || [ -z "$STAMP" ] || [ ! -f "$STAMP" ] || [ $TLM -nt "$STAMP" ]; }; then
    if [ $MACHINE = trivm ]; then need=$(( $(wc -c < $TLM) / 5832 + 500 ))   # host bytes -> trytes -> 2187-tryte blocks
    else need=$(( $(wc -c < $TLM) / 4096 + 500 )); fi                        # the bytes as they are, 4096-byte blocks
    free=$($T fsck $IMG 2>/dev/null | sed -n 's/.* \([0-9]*\)\/\([0-9]*\) data blocks.*/\2 \1/p' | { read a b; echo $(( ${a:-0} - ${b:-0} )); })
    if [ $have = 1 ] || [ "${free:-0}" -ge $need ]; then
        $T put $IMG $TLM /var/db/nn/trilm99m.tlm
        $T put $IMG nn/trilm/LICENSE /var/db/nn/trilm.LICENSE
        $T put $IMG nn/trilm/NOTICE /var/db/nn/trilm.NOTICE
    else
        echo "install: TriLM not installed: it needs $need free blocks, the image has ${free:-0}; run ./trinix.sh --disk 59049"
    fi
fi
# the kernel into a slot (the other one, on trial, unless it is there
# already) and its symbols as /boot/kernel.<slot>.map, which insmod links
# modules against; /boot/kernel.map is the newest kernel's
$T kernel $IMG $KFILE $O/kernel.map
put $KFILE $KCOPY                                  # the file itself, for make kernel's comparison
for f in $O/modules/*.o; do [ -f $f ] || continue; put $f /lib/modules/$(basename $f); done
$T put $IMG $O/kernel.map /boot/kernel.map
for f in $O/sbin/*.$X; do put $f /sbin/$(basename $f .$X); done
put $O/sbin/mount.$X /sbin/umount
put $O/sbin/init.$X /sbin/telinit
for t in tas tld trc; do put $O/usr/$t.$X /bin/$t; done
put $O/usr/fsck.$X /sbin/fsck
[ -f $O/usr/kzip.$X ] && put $O/usr/kzip.$X /bin/kzip   # riscv64: compresses a kernel built here
put $O/lib/crt0.o /usr/lib/crt0.o
put $O/lib/libc.a /usr/lib/libc.a
tree os/include /usr/include
# /usr/src mirrors the repository's sources without the os/ level
# (os/lib/x.c is /usr/src/lib/x.c, tools/ is /usr/src/tools): the paths
# os/gensrcmk.sh writes into /usr/src/Makefile (the machine's own build)
for d in kernel lib bin sbin tests boot; do tree os/$d /usr/src/$d; done
# a machine that links modules into its kernel (KERN_BUILTIN) builds them
# from /usr/src/modules
if grep -q '^KERN_BUILTIN *= *[a-z]' os/kernel/arch/$MACHINE/Makefile.inc 2>/dev/null; then
    tree os/modules /usr/src/modules
fi
tree tools /usr/src/tools
put $O/src.mk /usr/src/Makefile
# /etc: keep the user's own copies (passwd, shadow, group, hostname, profile, rc*) once they exist
# An rc.net from before the services (it started httpd and dropbear
# itself) is replaced: they are in /etc/rc.d now, off until rc.conf
# enables them (docs/OS.md "Services").
if [ -z "$UPDATE" ] && $T cat $IMG /etc/rc.net 2>/dev/null | grep -q '^ *dropbear -r /etc/dropbear/ed25519_key'; then
    put os/etc/rc.net /etc/rc.net
fi
# So is one from before riscv64 had a network: it stopped at once
# where there are no loadable modules, so eth0 was never set up there
# (on trivm that file still works and is kept).
if [ -z "$UPDATE" ] && [ "$MACHINE" != trivm ] && $T cat $IMG /etc/rc.net 2>/dev/null | grep -q '|| exit 0   # a machine without loadable modules yet'; then
    put os/etc/rc.net /etc/rc.net
fi
# Replace the stock fixed-address script during an in-place install.
# A trial base can roll back to a tree without /etc/defaults/rc.net.
if [ -z "$UPDATE" ] && [ "$($T cat $IMG /etc/rc.net 2>/dev/null | cksum)" = "2682898323 574" ]; then
    put os/etc/rc.net /etc/rc.net
fi
# the system's own accounts (httpd) join a kept passwd, shadow and group
for f in passwd shadow group; do
    if $T ls $IMG /etc | grep -q " $f\$" && ! $T cat $IMG /etc/$f | grep -q '^httpd:'; then
        { $T cat $IMG /etc/$f; grep '^httpd:' os/etc/$f; } > $IMG.$f
        put $IMG.$f /etc/$f
        rm -f $IMG.$f
    fi
done
for f in os/etc/*; do
    b=$(basename $f)
    [ -f $f ] || continue
    case $b in passwd|shadow|group|hostname|profile|rc|rc.conf|crontab|rc.shutdown|rc.local|rc.net|hosts|resolv.conf|pkg.conf|jail.conf) $T ls $IMG /etc | grep -q " $b\$" && continue ;; esac
    if [ $b = motd ]; then             # the greeting names the release, and the machine but on trivm
        if [ $MACHINE = trivm ]; then sed "s/@RELEASE@/$(cat os/release)/" $f > $IMG.motd
        else sed -e "s/@RELEASE@/$(cat os/release)/" -e "s/on a balanced ternary machine/on $MACHINE/" $f > $IMG.motd; fi
        put $IMG.motd /etc/motd
        rm -f $IMG.motd
        continue
    fi
    if [ -n "$TRINIX_PKG_MIRROR_URL" ] && [ $b = pkg.conf ]; then    # a release: the real mirror
        { grep '^#' $f | head -2; echo "mirror $TRINIX_PKG_MIRROR_URL"; } > $IMG.pkgconf
        put $IMG.pkgconf /etc/pkg.conf
        rm -f $IMG.pkgconf
        continue
    fi
    if [ -n "$TRINIX_PKG_MIRROR_URL" ] && [ $b = hosts ]; then
        grep -v 'mirror\.trinixos\.com' $f > $IMG.hosts
        put $IMG.hosts /etc/hosts
        rm -f $IMG.hosts
        continue
    fi
    put $f /etc/$b
done
# the services: their defaults and scripts are the system's (replaced)
for f in os/etc/defaults/*; do put $f /etc/defaults/$(basename $f); done
for f in os/etc/rc.d/*; do put $f /etc/rc.d/$(basename $f); done
# ownership and modes
$T chmod $IMG 700 /root
$T chown $IMG 1000 1000 /home/user
$T chmod $IMG 777 /tmp
$T chmod $IMG 600 /dev/disk
$T chmod $IMG 600 /dev/mmcblk1p1
for d in a b c d e f g h; do $T chmod $IMG 600 /dev/sd$d; done
$T chmod $IMG 700 /etc/dropbear
$T ls $IMG /etc | grep -q " shadow$" && $T chmod $IMG 600 /etc/shadow
for f in su passwd; do $T chmod $IMG 4755 /bin/$f; done
# the web root of httpd (/etc/rc.d/httpd); the user's own pages stay
# the machine named on the start page (install(8) keeps an edited one)
if ! $T ls $IMG /var/www | grep -q " index.html$"; then
    case $MACHINE in
    trivm) m="a balanced-ternary machine" ;;
    riscv64) m="RISC-V (riscv64)" ;;
    *) m=$MACHINE ;;                  # a port names itself until it is listed here
    esac
    # beside the image, not in $OUT: suites make disks side by side
    sed "s/@MACHINE@/$m/" os/www/index.html > $IMG.index.html
    $T put $IMG $IMG.index.html /var/www/index.html
    rm -f $IMG.index.html
fi
# the default packages (pkg/default), on a disk that has no packages yet,
# or whose staging stopped half way (/pkg/db/staged says "started"):
# what pkg did since is the user's and stays
if ! $T ls $IMG /pkg/db 2>/dev/null | grep -q " pkg.sqlite$" ||
    [ "$($T cat $IMG /pkg/db/staged 2>/dev/null)" = started ]; then
    sh pkg/stage.sh $IMG $MACHINE $RELEASE || exit 1
fi

