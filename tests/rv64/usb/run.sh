#!/bin/sh
# A USB HID keyboard behind PCIe and xHCI on QEMU virt. The negative
# boots use the serial console; the positive one types only through
# QEMU's sendkey, on the monitor half of the serial/monitor stdio mux.
set -eu
cd "$(dirname "$0")/../../.."
O=out/test-rv64usb
V=out/riscv64/virt
QEMU=${QEMU_RISCV64:-qemu-system-riscv64}
BIOS=${OPENSBI_RISCV64:-}
if [ -z "$BIOS" ]; then
    for f in /usr/lib/riscv64-linux-gnu/opensbi/generic/fw_dynamic.bin \
        /usr/share/opensbi/generic/fw_dynamic.bin \
        /usr/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin \
        /opt/homebrew/share/qemu/opensbi-riscv64-generic-fw_dynamic.bin; do
        if [ -r "$f" ]; then BIOS=$f; break; fi
    done
fi
# The boardless half of the suite: parse a JH7110 PCIe node with the
# kernel's FDT parser and run host bring-up against a register model.
mkdir -p "$O"
python3 tests/rv64/usb/jhfdt.py "$O/jh7110.dtb"
${CC:-cc} -std=c11 -Wall -Wextra -Werror -D__riscv \
    tests/rv64/usb/jhmodel.c os/kernel/arch/riscv64/fdt.c \
    os/kernel/arch/riscv64/pcie-jh7110.c -o "$O/jhmodel"
"$O/jhmodel" "$O/jh7110.dtb" >/dev/null
# HID report descriptors of real devices (a receiver's mouse behind
# report ID 2, a boot mouse, a keyboard behind report ID 1, QEMU's) and
# reports from them, through the kernel's parser
${CC:-cc} -std=c11 -Wall -Wextra -Werror tests/rv64/usb/hidtest.c \
    os/kernel/arch/riscv64/hidparse.c -o "$O/hidtest"
"$O/hidtest" || exit 1
# keyboard layouts: kbdmap(8)'s parser on os/share/kbdmap and the
# kernel's tables
${CC:-cc} -std=c11 -Wall -Wextra -Werror -DKBDMAP_NO_MAIN tests/rv64/usb/kmtest.c os/sbin/kbdmap.c \
    os/kernel/arch/riscv64/keymap.c -o "$O/kmtest"
"$O/kmtest" os/share/kbdmap || exit 1

if ! command -v "$QEMU" >/dev/null; then
    echo "skip rv64usb (no qemu-system-riscv64)"
    exit 0
fi
if [ ! -r "$BIOS" ]; then
    echo "skip rv64usb (no OpenSBI fw_dynamic.bin)"
    exit 0
fi

${MAKE:-make} -s TARGET=riscv64 "$V/Image"
MACHINE=riscv64 sh os/mkdisk.sh "$O/root.img" > /dev/null

run_qemu()
{
    log=$1 append=$2 devices=$3 mux=$4
    shift 4
    python3 -I tests/lib/drive.py -t 60 -- "$QEMU" -M virt -m 512M -smp 1 \
        -display none -serial "$mux" -no-reboot -bios "$BIOS" \
        -kernel "$V/Image" -initrd "$O/root.img" -append "$append" \
        $devices >"$log" 2>&1
}

# With usb=0 the devices are present but the driver stays off.
if run_qemu "$O/noarg.log" 'single usb=0' '-device qemu-xhci -device usb-kbd' stdio <<'EOS'
?Type 'help'
echo BOOT""OK
?^BOOTOK$
shutdown 0
?trinix: shutdown
EOS
then
    ! grep -q 'usbkbd:' "$O/noarg.log" || { echo "FAIL rv64usb: USB keyboard ran with usb=0"; exit 1; }
else
    cat "$O/noarg.log"
    echo "FAIL rv64usb: boot with usb=0"
    exit 1
fi

# With no xHCI function (USB is on by default), the scan logs the miss and boot continues.
if run_qemu "$O/noxhci.log" 'single' '' stdio <<'EOS'
?Type 'help'
echo BOOT""OK
?^BOOTOK$
shutdown 0
?trinix: shutdown
EOS
then
    grep -q 'usb: no xHCI controller found' "$O/noxhci.log" ||
        { echo "FAIL rv64usb: no-xHCI boot lacked its log line"; exit 1; }
else
    cat "$O/noxhci.log"
    echo "FAIL rv64usb: boot with no xHCI"
    exit 1
fi

# An xHCI without a keyboard is a failing/absent device, not a boot failure.
if run_qemu "$O/nokbd.log" 'single' '-device qemu-xhci' stdio <<'EOS'
?Type 'help'
echo BOOT""OK
?^BOOTOK$
shutdown 0
?trinix: shutdown
EOS
then
    grep -q 'usb: no USB devices found' "$O/nokbd.log" ||
        { echo "FAIL rv64usb: keyboardless xHCI boot lacked its log line"; exit 1; }
else
    cat "$O/nokbd.log"
    echo "FAIL rv64usb: boot with xHCI and no keyboard"
    exit 1
fi

# mon:stdio starts on the serial side. ^A c switches to the monitor; the
# c that opens the first line is the mux command and the rest is monitor
# input. sendkey therefore never writes to the UART, and ^Ac goes back
# to the serial side typing nothing (a newline there would be an Enter
# racing the USB keys). Backspace edits the
# command before Enter; the UART is exercised afterwards. A second USB
# round presses Up and Enter, which must recall the command in the editor;
# the long command then crosses the 32-entry transfer-ring wrap.
if run_qemu "$O/usbkbd.log" 'single' '-device qemu-xhci -device usb-kbd' mon:stdio <<'EOS'
?usbkbd: HID boot keyboard
?Type 'help'
^A
csendkey e
sendkey c
sendkey h
sendkey o
sendkey spc
sendkey shift-u
sendkey shift-s
sendkey shift-b
sendkey x
sendkey backspace
sendkey shift-1
sendkey shift-o
sendkey shift-k
sendkey ret
^Ac
?^USB!OK$
^A
csendkey up
sendkey ret
^Ac
?^USB!OK$
^A
csendkey e
sendkey c
sendkey h
sendkey o
sendkey spc
sendkey w
sendkey r
sendkey a
sendkey p
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey a
sendkey ret
^Ac
?^wrapaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa$
echo uart""ok
?^uartok$
shutdown 0
?trinix: shutdown
EOS
then
    echo "ok   rv64usb direct keyboard input"
else
    cat "$O/usbkbd.log"
    echo "FAIL rv64usb: USB keyboard input (see $O/usbkbd.log)"
    exit 1
fi


# Every key the xterm entry of /etc/termcap names, the modifiers and the
# lock keys, read back as bytes in raw mode: the shell's line runs on the
# UART, the keys come through sendkey. Alt-F2 must send nothing (it picks
# a screen terminal). Ctrl-Space (NUL) is left out: the console's input
# path takes 0 for "nothing", so a NUL reaches only a screen terminal.
# What the UART left is read away first; ^Ac goes back from QEMU's
# monitor typing nothing into the guest (a newline there raced the USB
# keys on a slow host and once landed between ESC and [). Then
# typematic repeat: one `a` held 1.5 s gives at least twenty. A QEMU
# usb-mouse binds as usbmouse; its reports, with no screen to point on,
# change nothing.
python3 - <<'PY' > "$O/keys.drive"
keys = [
    ("up", "1b5b41"), ("ctrl-up", "1b5b313b3541"), ("home", "1b5b48"), ("end", "1b5b46"),
    ("insert", "1b5b327e"), ("delete", "1b5b337e"), ("pgup", "1b5b357e"), ("pgdn", "1b5b367e"),
    ("f1", "1b4f50"), ("shift-f1", "1b5b313b3250"), ("f5", "1b5b31357e"), ("f12", "1b5b32347e"),
    ("ctrl-f5", "1b5b31353b357e"), ("ctrl-c", "03"),
    ("ctrl-bracket_left", "1b"), ("ctrl-backslash", "1c"), ("ctrl-slash", "1f"),
    ("alt-x", "1b78"), ("backspace", "7f"), ("ctrl-backspace", "08"), ("shift-tab", "1b5b5a"),
    ("tab", "09"), ("ret", "0d"), ("kp_1", "1b5b46"), ("kp_5", "1b5b45"),
    ("num_lock", ""), ("kp_1", "31"), ("kp_add", "2b"), ("kp_enter", "0d"), ("num_lock", ""),
    ("less", "5c"), ("shift-less", "7c"), ("caps_lock", ""), ("a", "41"), ("caps_lock", ""),
    ("a", "61"), ("alt-f2", ""), ("esc", "1b"),
]
data = bytes.fromhex("".join(h for _, h in keys))
# od -b: a byte an octal number (with or without leading zeros)
want = " +".join("0*%o" % b for b in data)
raw = "stty raw -echo min 0 time 5; cat > /dev/null; stty min 1 time 0; echo RAW""READY; dd bs=1 count=%d 2>/dev/null | od -An -b | tr -s ' \\n' '  '; echo; stty sane"
print("?usbkbd: HID boot keyboard")
print("?usbmouse: HID boot mouse")
print("?Type 'help'")
print("cat /proc/bus/usb")
print("?driver=usbmouse product=QEMU USB Mouse$")
print(raw % len(data))
print("?^RAWREADY")
print("^A")
for i, (k, _) in enumerate(keys):
    print(("c" if i == 0 else "") + "sendkey " + k)
print("^Ac")
print("?^ *" + want + " *$")
# the repeats after the twentieth are read away (a second without one
# ends cat) so the next command starts clean
print((raw % 20).replace("; stty sane", "; stty min 0 time 10; cat > /dev/null; stty sane; echo DRA""INED"))
print("?^RAWREADY")
print("^A")
print("csendkey a 1500")
print("^Ac")
print("?^ *" + " +".join(["0*141"] * 20) + " *$")
print("?^DRAINED$")
# kernel.ctrlaltdel=0: Ctrl-Alt-Del is a key like the others
print("sysctl kernel.ctrlaltdel=0")
print("?^kernel.ctrlaltdel = 0$")
print(raw % 6)
print("?^RAWREADY")
print("^A")
print("csendkey ctrl-alt-delete")
print("^Ac")
print("?^ *0*33 +0*133 +0*63 +0*73 +0*67 +0*176 *$")
# layouts: us and ru with Alt-Shift between them; in ru ghbdtn types
# привет as UTF-8 and Ctrl-C is still ^C; back in us, a is a
print("kbdmap -l | tr '\\n' ' '; echo; kbdmap -s alt+shift us ru; echo kbdmap $?")
print("?^us ru *$")
print("?^kbdmap 0$")
ru = "привет".encode()
want_ru = " +".join("0*%o" % b for b in ru + b"\x03a")
print(raw % (len(ru) + 2))
print("?^RAWREADY")
print("^A")
print("csendkey alt-shift")
for k in "ghbdtn":
    print("sendkey " + k)
print("sendkey ctrl-c")
print("sendkey alt-shift")
print("sendkey a")
print("^Ac")
print("?^ *" + want_ru + " *$")
print("kbdmap -q")
print("?^1$")
print("^A")
print("cmouse_move 20 10")
print("mouse_button 1")
print("mouse_button 0")
print("^Ac")
print("echo mouse""ok")
print("?^mouseok$")
print("shutdown 0")
print("?trinix: shutdown")
PY

if run_qemu "$O/keys.log" 'single' '-device qemu-xhci -device usb-kbd -device usb-mouse' mon:stdio < "$O/keys.drive"
then
    ! grep -q 'interrupt transfer completion' "$O/keys.log" ||
        { echo "FAIL rv64usb: a HID transfer failed (see $O/keys.log)"; exit 1; }
    grep -q 'usbkbd: HID boot keyboard.*, report descriptor' "$O/keys.log" &&
        grep -q 'usbmouse: HID boot mouse.*, report descriptor' "$O/keys.log" ||
        { echo "FAIL rv64usb: the keyboard or mouse was not read by its report descriptor"; exit 1; }
    echo "ok   rv64usb keys (xterm sequences, modifiers, keypad, locks, repeat, Alt-Fn, kernel.ctrlaltdel=0, the ru layout) and a mouse"
else
    cat "$O/keys.log"
    echo "FAIL rv64usb: keys or mouse (see $O/keys.log)"
    exit 1
fi

# Ctrl-Alt-Del: init reboots in order (QEMU, with -no-reboot, then
# exits). Single-user, as the rest of the suite: init takes the request
# in any runlevel.
if run_qemu "$O/cad.log" 'single' '-device qemu-xhci -device usb-kbd' mon:stdio <<'EOS'
?usbkbd: HID boot keyboard
?Type 'help'
^A
csendkey ctrl-alt-delete
?trinix: reboot
EOS
then
    grep -q 'init.*rebooting\|trinix: reboot' "$O/cad.log" ||
        { echo "FAIL rv64usb: Ctrl-Alt-Del did not reboot (see $O/cad.log)"; exit 1; }
    echo "ok   rv64usb Ctrl-Alt-Del: an orderly reboot through init"
else
    cat "$O/cad.log"
    echo "FAIL rv64usb: Ctrl-Alt-Del (see $O/cad.log)"
    exit 1
fi

# The keyboard behind a USB hub: enumeration walks the hub, the same
# interrupt-in path types shell commands, and the proc files and the two
# user commands show both devices and the PCI function. A Python helper
# only keeps the repetitive sendkey lines readable; every wait is still
# for shell output.
python3 - <<'PY' > "$O/hub.drive"
keys = {" ": "spc", "\n": "ret", "/": "slash"}
def monitor_line(text):
    first = True
    for ch in text + "\n":
        key = keys.get(ch, ch)
        print(("c" if first else "") + "sendkey " + key)
        first = False
    print("^Ac")

print("?usbkbd: HID boot keyboard")
print("?Type 'help'")
rounds = [
    ("cat /proc/bus/usb", [
        r"^path=[0-9]+ dev=1 speed=1 id=0409:55aa class=09 driver=hub product=QEMU USB Hub$",
        r"^path=[0-9]+[.]2 dev=2 speed=1 id=0627:0001 class=00 driver=usbkbd product=QEMU USB Keyboard$",
    ]),
    ("lsusb", [
        r"^Bus 001 Device 001: ID 0409:55aa QEMU USB Hub$",
        r"^Bus 001 Device 002: ID 0627:0001 QEMU USB Keyboard$",
    ]),
    ("lspci", [r"^[0-9a-f:.]+ 0c0330: 1b36:000d$"]),
    ("echo hubok", [r"^hubok$"]),
]
for command, wants in rounds:
    print("^A")
    monitor_line(command)
    for want in wants:
        print("?" + want)
print("shutdown 0")
print("?trinix: shutdown")
PY

if run_qemu "$O/usbhub.log" 'single' '-device qemu-xhci -device usb-hub,id=hub,bus=usb-bus.0,port=1 -device usb-kbd,bus=usb-bus.0,port=1.2' mon:stdio < "$O/hub.drive"
then
    echo "ok   rv64usb (PCIe ECAM, xHCI, direct and hub HID keyboard input, /proc/bus, lsusb/lspci, negative boots)"
else
    cat "$O/usbhub.log"
    echo "FAIL rv64usb: USB keyboard behind a hub (see $O/usbhub.log)"
    exit 1
fi

# Two USB sticks (QEMU usb-storage) behind the hub: SCSI over Bulk-Only
# makes them sda and sdb. The guest reads the first MiB of each (their
# own contents: which is which), writes 64 KiB at 2 MiB of sdb and nine
# bytes at an odd offset (a partial sector); the host checks the images.
for n in 1 2; do
    python3 - "$O/stick$n.img" "$n" <<'PY'
import random, sys
r = random.Random(int(sys.argv[2]))
data = bytearray(r.randbytes(8 * 1024 * 1024))
data[0:16] = b"TRINIX-USB-STICK"
open(sys.argv[1], "wb").write(data)
PY
done
sum1=$(head -c 1048576 "$O/stick1.img" | shasum -a 256 | cut -c1-64)
sum2=$(head -c 1048576 "$O/stick2.img" | shasum -a 256 | cut -c1-64)
cp "$O/stick1.img" "$O/stick1.before"
cp "$O/stick2.img" "$O/stick2.before"
sticks="-drive if=none,id=s1,format=raw,file=$O/stick1.img -device usb-storage,bus=usb-bus.0,port=1.3,drive=s1"
sticks="$sticks -drive if=none,id=s2,format=raw,file=$O/stick2.img -device usb-storage,bus=usb-bus.0,port=1.4,drive=s2"
if run_qemu "$O/usbmsc.log" 'single' "-device qemu-xhci -device usb-hub,id=hub,bus=usb-bus.0,port=1 $sticks" stdio <<'EOS'
?usbmsc: .*/dev/sdb
?Type 'help'
dd if=/dev/sda bs=4096 count=256 2>/dev/null | sha256sum | sed 's/^/sda /'
?^sda [0-9a-f]{64}
dd if=/dev/sdb bs=4096 count=256 2>/dev/null | sha256sum | sed 's/^/sdb /'
?^sdb [0-9a-f]{64}
grep -c usbmsc /proc/bus/usb | sed 's/^/drivers /'
?^drivers
grep ' sd[ab]$' /proc/partitions
?sdb$
dd if=/bin/sh of=/tmp/w bs=4096 count=16 2>/dev/null && dd if=/tmp/w of=/dev/sdb bs=4096 seek=512 2>/dev/null && echo WROTE-BIG
?^WROTE-BIG
printf HELLO-USB | dd of=/dev/sdb bs=1 seek=3000001 2>/dev/null && sync && echo WROTE-SMALL
?^WROTE-SMALL
shutdown 0
?trinix: shutdown
EOS
then
    fail=0
    check() { grep -q "$2" "$O/usbmsc.log" || { echo "FAIL rv64usb: $1"; fail=1; }; }
    check "sda is not the first stick" "^sda $sum1"
    check "sdb is not the second stick" "^sdb $sum2"
    check "/proc/bus/usb does not show both sticks" "^drivers 2"
    check "/proc/partitions lacks sda" "  12 *[0-9]* *8192 sda"
    out/tfs cat "$O/root.img" /bin/sh | head -c 65536 > "$O/sh.head"
    dd if="$O/stick2.img" bs=4096 skip=512 count=16 2>/dev/null | cmp -s - "$O/sh.head" ||
        { echo "FAIL rv64usb: the 64 KiB written at 2 MiB are not in sdb"; fail=1; }
    [ "$(dd if="$O/stick2.img" bs=1 skip=3000001 count=9 2>/dev/null)" = HELLO-USB ] ||
        { echo "FAIL rv64usb: the partial-sector write is not in sdb"; fail=1; }
    # sda untouched, and around the two writes sdb neither
    cmp -s "$O/stick1.img" "$O/stick1.before" || { echo "FAIL rv64usb: sda changed"; fail=1; }
    python3 - "$O/stick2.before" "$O/stick2.img" <<'PY' || fail=1
import sys
a, b = open(sys.argv[1], "rb").read(), open(sys.argv[2], "rb").read()
spans = [(2 * 1024 * 1024, 2 * 1024 * 1024 + 65536), (3000001, 3000010)]
bad = [i for i in range(len(a)) if a[i] != b[i] and not any(lo <= i < hi for lo, hi in spans)]
if bad:
    print("FAIL rv64usb: sdb changed outside the writes, first at", bad[0])
    sys.exit(1)
PY
    [ $fail -eq 0 ] || { cat "$O/usbmsc.log"; exit 1; }
    echo "ok   rv64usb two USB sticks behind the hub: sda and sdb read, sdb written whole and partially"
else
    cat "$O/usbmsc.log"
    echo "FAIL rv64usb: USB mass storage (see $O/usbmsc.log)"
    exit 1
fi

# Hotplug: a stick added on the running system behind the hub becomes
# sda within the poll; taken away, sda goes and opening it fails. The
# monitor half of the mux adds and removes the device.
python3 - "$O/hot.img" <<'PY'
import random, sys
data = bytearray(random.Random(3).randbytes(4 * 1024 * 1024))
data[0:12] = b"HOTPLUG-DISK"
open(sys.argv[1], "wb").write(data)
PY
hotsum=$(head -c 1048576 "$O/hot.img" | shasum -a 256 | cut -c1-64)
if run_qemu "$O/usbhot.log" 'single' '-device qemu-xhci -device usb-hub,id=hub,bus=usb-bus.0,port=1' mon:stdio <<EOS
?Type 'help'
echo BEFORE""ADD
?^BEFOREADD
^A
cdrive_add 0 if=none,id=hs,format=raw,file=$O/hot.img
device_add usb-storage,bus=usb-bus.0,port=1.2,drive=hs,id=hs1
^Ac
?usbmsc: [0-9]+[.]2: .*/dev/sda
dd if=/dev/sda bs=4096 count=256 2>/dev/null | sha256sum | sed 's/^/hot /'
?^hot [0-9a-f]{64}
^A
cdevice_del hs1
^Ac
?/dev/sda gone
dd if=/dev/sda bs=512 count=1 >/dev/null 2>&1 || echo OPEN""FAILS
?^OPENFAILS
grep -c ' sda' /proc/partitions | sed 's/^/left /'
?^left
shutdown 0
?trinix: shutdown
EOS
then
    fail=0
    grep -q "^hot $hotsum" "$O/usbhot.log" || { echo "FAIL rv64usb: the hot-added stick read wrong"; fail=1; }
    grep -q "^left 0" "$O/usbhot.log" || { echo "FAIL rv64usb: sda still in /proc/partitions after removal"; fail=1; }
    grep -Eq "usb: device [0-9]+[.]2 .* gone" "$O/usbhot.log" || { echo "FAIL rv64usb: no removal line"; fail=1; }
    [ $fail -eq 0 ] || { cat "$O/usbhot.log"; exit 1; }
    echo "ok   rv64usb hotplug: a stick added behind the hub is sda and reads right; removed, it is gone"
else
    cat "$O/usbhot.log"
    echo "FAIL rv64usb: hotplug (see $O/usbhot.log)"
    exit 1
fi
