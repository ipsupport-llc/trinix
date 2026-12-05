#!/bin/sh
# trinix.sh - build what changed, install it into the disk image, boot.
#
#   ./trinix.sh            boot (your files in the disk image are kept)
#   ./trinix.sh --arch M   the machine: trivm (the default) or riscv64
#                          (rv64 for short), the names `make TARGET=` takes;
#                          each machine has its own disk image,
#                          out/disk-MACHINE.img, kept between runs
#   ./trinix.sh --fresh    start over with a brand-new disk image
#   ./trinix.sh --single   boot single-user: a root shell, no /etc/rc
#                          (or Esc at the BIOS's prompt: the boot menu)
#   ./trinix.sh --cpus N   N harts (CPUs); default 4, or $TRIVM_CPUS (at
#                          most what the machine has)
#   ./trinix.sh --verbose  show the build's steps (also -v, --v): every
#                          compile, link and install command
#   ./trinix.sh --nonet    no NIC (the network is on by default where the
#                          machine has one: the host's network through
#                          the emulator's gateway)
#   ./trinix.sh -N 8080:80 forward 127.0.0.1:8080 on the host to port 80 in trinix
#   ./trinix.sh --disk N   a disk of N blocks (2187 trytes each on trivm,
#                          19683 at first, 59049 = 3x; 4096 bytes on
#                          riscv64): the image grows, the files kept
#
# What a machine needs (its disk, how the emulator runs it, how many
# harts, a NIC) comes from the Makefile (make machine-vars TARGET=M,
# from os/kernel/arch/M/Makefile.inc); this script knows no machine.
#
# Inside: 'help'. Ctrl-C stops the running program, 'shutdown' / 'halt'
# power off, 'reboot' restarts, Ctrl-] quits the emulator at once.
#
# While trinix runs, this script plays mirror.trinixos.com for pkg
# (docs/PKG.md): it serves out/mirror on the host's 127.0.0.1:8180
# ($TRINIX_MIRROR_PORT), where the disk's /etc/hosts and /etc/pkg.conf
# send pkg; another program already on that port is left alone.
set -e
cd "$(dirname "$0")"
ARCH=${TRINIX_ARCH:-trivm}
Q=-s                                    # make quietly; --verbose shows each step
BOOT=""
BLOCKS=""
FRESH=""
CPUS=${TRIVM_CPUS:-4}
NET="-n"
FWD=""
while [ $# -gt 0 ]; do
    case "$1" in
    --arch) ARCH="$2"; shift 2 ;;
    --fresh) FRESH=1; shift ;;
    --single) BOOT="-B single"; shift ;;
    --cpus) CPUS="$2"; shift 2 ;;
    --nonet) NET=""; shift ;;
    -v|--v|--verbose) Q=; shift ;;
    --disk) BLOCKS="$2"; shift 2 ;;
    -N) FWD="$FWD -N $2"; shift 2 ;;
    *) break ;;
    esac
done
[ "$ARCH" = rv64 ] && ARCH=riscv64
[ -f os/kernel/arch/$ARCH/Makefile.inc ] ||
    { echo "trinix.sh: no machine $ARCH (os/kernel/arch/*: $(ls os/kernel/arch | grep -v null | tr '\n' ' '))"; exit 2; }
# the build can take minutes the first time (the emulator, the
# toolchain, the kernel, every program); say so rather than look hung
if [ ! -x out/trivm ]; then
    echo "[trinix: the first build: the emulator, the toolchain, the kernel and every program; it takes a while${Q:+ (--verbose shows each step)}]"
fi
make $Q toolchain
eval "$(make -s --no-print-directory machine-vars TARGET=$ARCH)"
in_use() {
    if pgrep -f "[t]rivm .*-d $DISK( |$)" > /dev/null; then
        echo "[trinix: $DISK is in use by a running trivm; quit it first (Ctrl-])]"; exit 1
    fi
}
# the images' names before out/disk-MACHINE.img: out/disk.img (trivm),
# out/riscv64/disk.img; moved once, the files in them kept
for old in out/disk.img out/riscv64/disk.img; do
    case $old in out/disk.img) m=trivm ;; *) m=${old#out/}; m=${m%/disk.img} ;; esac
    if [ -f $old ] && [ ! -f out/disk-$m.img ]; then
        if pgrep -f "[t]rivm .*-d $old( |$)" > /dev/null; then
            echo "[trinix: $old is in use by a running trivm; quit it first (Ctrl-])]"; exit 1
        fi
        mv $old out/disk-$m.img
        rm -f out/.installed out/$m/.installed       # the next install brings it up to date
        echo "[trinix: $old is out/disk-$m.img now]"
    fi
done
[ -n "$FRESH" ] && { in_use; rm -f "$DISK" "$INSTALLED"; }
[ -n "$BLOCKS" ] && export TRINIX_DISK_BLOCKS="$BLOCKS"    # for a new image
# what the machine has
if [ "$CPUS" -gt "$HARTS_MAX" ]; then
    [ -n "$TRIVM_CPUS" ] || [ "$CPUS" != 4 ] && echo "[trinix: $ARCH has $HARTS_MAX hart(s); using $HARTS_MAX]"
    CPUS=$HARTS_MAX
fi
if [ "$EMU_NET" != yes ]; then
    [ -n "$FWD" ] && echo "[trinix: $ARCH has no NIC yet; -N ignored]"
    NET=""; FWD=""
elif [ -n "$FWD" ]; then
    NET="-n $FWD"
fi
if [ "$ARCH" = trivm ]; then
    # an image from before the current file system layout cannot be used:
    # keep it aside as disk.img.old and start a new one
    if [ -f "$DISK" ] && ! out/tfs ls "$DISK" / > /dev/null 2>&1; then
        mv "$DISK" "$DISK.old"
        rm -f "$INSTALLED"
        echo "[trinix: $DISK had the old file system layout; it is $DISK.old now, a new one is made]"
    fi
    # a disk with the first boot-block format (one kernel) gets kernel
    # slots A and B in place (tfs upgrade); the disk as it was is kept as
    # disk.img.v1
    if [ -f "$DISK" ] && out/tfs boot "$DISK" 2>/dev/null | grep -q '^format 0'; then
        in_use
        cp "$DISK" "$DISK.v1"
        out/tfs upgrade "$DISK" ||
            { echo "[trinix: the upgrade failed (no room? --disk 59049 grows the disk); $DISK.v1 is the disk before it]"; exit 1; }
        echo "[trinix: $DISK has kernel slots A and B now; the disk before is $DISK.v1]"
    fi
    # the TriLM model (make trilm) is not in the image yet: let the install run
    if [ -f out/trilm/trilm99m.tlm ] && [ -f "$DISK" ] &&
       ! out/tfs ls "$DISK" /var/db/nn 2>/dev/null | grep -q ' trilm99m.tlm$'; then
        rm -f "$INSTALLED"
    fi
else
    # a disk from before kernel slots on this machine (the emulator used
    # to load the kernel): kept aside as disk-MACHINE.img.old, a new one
    # is made, as above for trivm's old layout
    if [ -f "$DISK" ] && out/tfs boot "$DISK" 2>/dev/null | grep -q '^format 0'; then
        in_use
        mv "$DISK" "$DISK.old"
        rm -f "$INSTALLED"
        echo "[trinix: $DISK had no kernel slots; it is $DISK.old now, a new one is made]"
    fi
    # a disk of the file system before names of 255 (TFS8): kept aside too
    if [ -f "$DISK" ] && ! out/tfs ls "$DISK" / > /dev/null 2>&1; then
        in_use
        mv "$DISK" "$DISK.old"
        rm -f "$INSTALLED"
        echo "[trinix: $DISK had the old file system layout; it is $DISK.old now, a new one is made]"
    fi
fi
# a disk from before the base trees (a real /bin, no /system/A and B;
# docs/OS.md "The base: trees A and B"): kept aside as .old, a new one
# is made
if [ -f "$DISK" ] && out/tfs ls "$DISK" / 2>/dev/null | grep -q '^ *[0-9]* 1 .* bin$'; then
    in_use
    mv "$DISK" "$DISK.old"
    rm -f "$INSTALLED"
    echo "[trinix: $DISK had the layout before the base trees; it is $DISK.old now, a new one is made]"
fi
# a bigger disk first, so the install that follows has the room
if [ -n "$BLOCKS" ] && [ -f "$DISK" ]; then
    in_use
    out/tfs grow "$DISK" "$BLOCKS"
fi
echo "[trinix: building what changed for $ARCH and installing it into $DISK${Q:+ (--verbose shows each step)}]"
make $Q all TARGET=$ARCH
# the mock mirror: out/mirror on 127.0.0.1:8180 while trinix runs
MPORT=${TRINIX_MIRROR_PORT:-8180}
mirror=
if [ -d out/mirror ] && python3 -c "import socket,sys; s=socket.socket(); s.bind(('127.0.0.1', int(sys.argv[1])))" $MPORT 2>/dev/null; then
    python3 -I tests/lib/httpdir.py out/mirror $MPORT > /dev/null 2>&1 &
    mirror=$!
fi
echo "[trinix: $ARCH; Ctrl-] quits the emulator${mirror:+; packages: out/mirror as mirror.trinixos.com:$MPORT}]"
if [ -z "$mirror" ]; then exec out/trivm -c "$CPUS" $NET $BOOT $EMU_ARGS "$@"; fi
trap 'kill $mirror 2>/dev/null' EXIT INT TERM
out/trivm -c "$CPUS" $NET $BOOT $EMU_ARGS "$@"
