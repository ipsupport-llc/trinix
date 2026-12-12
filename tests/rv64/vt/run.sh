#!/bin/sh
# Suite rv64vt: the screen's terminals (os/kernel/vt.c) on QEMU virt
# with bochs-display (os/kernel/arch/riscv64/fbcon.c) and a USB
# keyboard: logins on the screen from /etc/defaults/ttys, the kernel's
# messages on terminal 0, the xterm sequences of /etc/termcap read back
# through /proc/vt, the reply to a cursor report, the alternate screen, a
# scroll region, scrolling the whole screen by the scan-out offset (the
# picture from QEMU's screendump against the font), a loaded font
# (vtfont, Cyrillic), switching terminals (chvt), typing into the
# terminal shown, and the mouse: selection and paste, SGR reports.
set -eu
cd "$(dirname "$0")/../../.."
N=rv64vt
O=out/test-$N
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
if ! command -v "$QEMU" >/dev/null || [ ! -r "$BIOS" ]; then
    echo "skip $N (no qemu-system-riscv64 or OpenSBI)"
    exit 0
fi
rm -rf "$O"
mkdir -p "$O"
${MAKE:-make} -s TARGET=riscv64 "$V/Image"
MACHINE=riscv64 sh os/mkdisk.sh "$O/root.img" > "$O/mkdisk.log" 2>&1 || { echo "FAIL $N: mkdisk"; cat "$O/mkdisk.log"; exit 1; }
out/tfs put "$O/root.img" tests/lib/autologin /etc/autologin
# the Image's own map, as make rv64virt puts it: /etc/rc.net's insmod
# links the modules against it (the disk's kernel.elf is another link)
out/tfs put "$O/root.img" "$V/kernel.map" /boot/kernel.map
# ttyv3 has no login: the suite writes to it and reads its replies
sed 's/^ttyv3 .*/ttyv3     \/sbin\/login      xterm   off/' os/etc/defaults/ttys > "$O/ttys"
out/tfs put "$O/root.img" "$O/ttys" /etc/ttys
P="$PWD/$O"

# romfile=: the virt machine runs no option ROM, and a QEMU without its
# vgabios files (Ubuntu's qemu-system-misc without recommends) fails on it
python3 -I tests/lib/drive.py -t 120 -- "$QEMU" -M virt -m 512M -smp 2 \
    -display none -serial mon:stdio -no-reboot -bios "$BIOS" \
    -kernel "$V/Image" -initrd "$O/root.img" -append 'usb=1' \
    -device bochs-display,romfile= -device qemu-xhci -device usb-kbd -device usb-mouse > "$O/console.raw" 2>&1 <<EOS || true
?usbkbd: HID boot keyboard
?fb: bochs-display 1024x768, 128x48 text
echo BOOT""OK
?^BOOTOK\$
head -1 /proc/vt; grep -c 'fb: bochs-display' /proc/vt | sed 's/^/klog-on-vt0 /'
?^klog-on-vt0
ls -l /dev/ttyv0 | sed 's/.* 13, *0 .*/ttyv0-node/'
?ttyv0
chvt 4; printf '\033[2J\033[HA\033[5;10HXY\033[2;1H\033[1;31mRED\033[0m\033[3;1Habcdef\033[3;3H\033[2P\033[4;1Hxyz\033[4;2H\033[2@' > /dev/ttyv3; sed -n 1,6p /proc/vt | sed 's/^/S1 /'; echo S1""END
?^S1END\$
stty raw -echo < /dev/ttyv3; printf '\033[7;5H\033[6n' > /dev/ttyv3; dd bs=1 count=6 < /dev/ttyv3 2>/dev/null | od -An -tx1 | sed 's/^/DSR /'; stty sane < /dev/ttyv3; echo DSR""END
?^DSREND\$
printf '\033[?1049h\033[HALT\033[?1049l' > /dev/ttyv3; sed -n 2,3p /proc/vt | sed 's/^/ALT /'; echo ALT""END
?^ALTEND\$
printf '\033[2J\033[10;12r\033[12;1Hr1\nr2\nr3\033[r\033[H' > /dev/ttyv3; sed -n 10,13p /proc/vt | sed 's/^/REG /'; echo REG""END
?^REGEND\$
i=0; while [ \$i -lt 100 ]; do echo "line \$i" > /dev/ttyv3; i=\$((i+1)); done; tail -3 /proc/vt | sed 's/^/SCR /'; echo SCR""END
?^SCREND\$
^A
cscreendump $P/scroll.ppm
^Ac
echo DUMP""1
?^DUMP1\$
vtfont unscii-16; echo "vtfont \$?"
?^vtfont 0
printf '\033[2J\033[HПривет, мир\n' > /dev/ttyv3; sed -n 2p /proc/vt | sed 's/^/CYR /'; echo CYR""END
?^CYREND\$
^A
cscreendump $P/cyr.ppm
^Ac
echo DUMP""2
?^DUMP2\$
i=0; while [ ! -e /var/run/moused.ready ] && [ \$i -lt 20 ]; do sleep 1; i=\$((i+1)); done; ls /var/run/moused.ready > /dev/null 2>&1 && echo "MOUSED"" UP"; echo M""DONE
?^MDONE\$
printf '\033[2J\033[HCOPYME\n' > /dev/ttyv3; stty raw -echo < /dev/ttyv3; (dd bs=1 count=6 < /dev/ttyv3 2>/dev/null > /tmp/paste &); echo M""ARMED
?^MARMED\$
^A
cmouse_move -2000 -2000
^Ac
sleep 1; echo M0
?^M0\$
^A
cmouse_button 1
^Ac
sleep 1; echo M1
?^M1\$
^A
cmouse_move 47 0
^Ac
sleep 1; echo M2
?^M2\$
^A
cmouse_button 0
^Ac
sleep 1; echo M3
?^M3\$
^A
cmouse_button 4
^Ac
sleep 1; echo M4
?^M4\$
^A
cmouse_button 0
^Ac
sleep 1; echo M5
?^M5\$
i=0; while [ ! -s /tmp/paste ] && [ \$i -lt 20 ]; do sleep 1; i=\$((i+1)); done; sleep 1; echo "PASTE \$(cat /tmp/paste)"
?^PASTE
printf '\033[2J\033[Halpha beta-gamma delta\n' > /dev/ttyv3; stty raw -echo < /dev/ttyv3; (dd bs=1 count=10 < /dev/ttyv3 2>/dev/null > /tmp/word &); echo W""ARMED
?^WARMED\$
^A
cmouse_move -2000 -2000
^Ac
sleep 1; echo W""HOME
?^WHOME\$
^A
cmouse_move 64 0
^Ac
sleep 1; echo W0
?^W0\$
^A
cmouse_button 1
mouse_button 0
mouse_button 1
mouse_button 0
^Ac
sleep 1; echo W1
?^W1\$
^A
cmouse_button 4
mouse_button 0
^Ac
i=0; while [ \$(wc -c < /tmp/word) -lt 10 ] && [ \$i -lt 20 ]; do sleep 1; i=\$((i+1)); done; echo "WORD \$(cat /tmp/word)"
?^WORD
printf '\033[?2004h' > /dev/ttyv3; (dd bs=1 count=34 < /dev/ttyv3 2>/dev/null > /tmp/line &); echo L""ARMED
?^LARMED\$
^A
cmouse_move 0 0
^Ac
sleep 1; echo L0
?^L0\$
^A
cmouse_button 1
mouse_button 0
mouse_button 1
mouse_button 0
mouse_button 1
mouse_button 0
^Ac
sleep 1; echo L1
?^L1\$
^A
cmouse_button 4
mouse_button 0
^Ac
i=0; while [ \$(wc -c < /tmp/line) -lt 34 ] && [ \$i -lt 20 ]; do sleep 1; i=\$((i+1)); done; echo "LINE \$(tr '\033' E < /tmp/line)"; printf '\033[?2004l' > /dev/ttyv3
?^LINE
printf '\033[?1049h' > /dev/ttyv3; (dd bs=1 count=9 < /dev/ttyv3 2>/dev/null > /tmp/wheel &); echo H""ARMED
?^HARMED\$
^A
cmouse_move 0 0 -1
^Ac
i=0; while [ \$(wc -c < /tmp/wheel) -lt 9 ] && [ \$i -lt 20 ]; do sleep 1; i=\$((i+1)); done; echo "WHEEL \$(tr '\033' E < /tmp/wheel)"; printf '\033[?1049l' > /dev/ttyv3
?^WHEEL
^A
cmouse_move -2000 -2000
^Ac
sleep 1; echo P""HOME
?^PHOME\$
^A
cmouse_move 47 0
^Ac
sleep 1; echo P""BACK
?^PBACK\$
printf '\033[?1000h\033[?1006h' > /dev/ttyv3; (dd bs=1 count=18 < /dev/ttyv3 2>/dev/null > /tmp/rep &); echo R""ARMED
?^RARMED\$
^A
cmouse_button 1
^Ac
sleep 1; echo N0X
?^N0X\$
^A
cmouse_button 0
^Ac
sleep 1; echo N1X
?^N1X\$
i=0; while [ \$(wc -c < /tmp/rep) -lt 18 ] && [ \$i -lt 20 ]; do sleep 1; i=\$((i+1)); done; echo "REP \$(tr '\033' E < /tmp/rep)"; printf '\033[?1000l\033[?1006l' > /dev/ttyv3; stty sane < /dev/ttyv3
?^REP
chvt 1; head -1 /proc/vt | sed 's/^/BACK /'; echo BACK""END
?^BACKEND\$
sysctl kernel.irq.usb=1; echo IRQ""SET
?^IRQSET\$
^A
csendkey e
sendkey c
sendkey h
sendkey o
sendkey spc
sendkey shift-k
sendkey shift-b
sendkey shift-d
sendkey ret
^Ac
i=0; while ! grep -q '^KBD\$' /proc/vt && [ \$i -lt 20 ]; do sleep 1; i=\$((i+1)); done; grep -c '^KBD\$' /proc/vt | sed 's/^/kbd-on-screen /'
?^kbd-on-screen
grep -E ' usb |^THR' /proc/interrupts | sed 's/^/INTR /'; echo INTR""END
?^INTREND\$
shutdown 0
?trinix: shutdown
EOS
sed -E 's/\x1b\[[0-9;?]*[A-Za-z]//g; s/\r//g' "$O/console.raw" > "$O/console.log"
L=$O/console.log
fail=0
has() { if grep -Eq -- "$2" "$L"; then echo "ok   $N: $1"; else echo "FAIL $N: $1 (no /$2/ in $L)"; fail=1; fi; }
has "the screen and its text: 128x48 on terminal 0" '^vt 0 cursor [0-9]+ [0-9]+ size 128x48$'
has "the kernel's messages on terminal 0" '^klog-on-vt0 1$'
has "/dev/ttyv0 is char 13,0" '^ttyv0-node$'
has "CUP, SGR and text land where they are sent" '^S1 A$'
has "bold red text reads back as text" '^S1 RED$'
has "DCH deletes two characters" '^S1 abef$'
has "ICH inserts two blanks" '^S1 x  yz$'
has "CUP to row 5 column 10" '^S1          XY$'
has "DSR 6n answers the cursor's place" '^DSR +1b +5b +37 +3b +35 +52$'
has "the alternate screen leaves the main one as it was" '^ALT RED$'
has "a scroll region scrolls only itself" '^REG r1$'
has "LF at the region's bottom scrolls it" '^REG r3$'
has "100 lines scroll the whole screen" '^SCR line 99$'
has "a loaded font: vtfont" '^vtfont 0$'
has "UTF-8 Cyrillic reads back as it was written" '^CYR Привет, мир$'
has "moused starts at boot (rc.d AUTO: a screen)" '^MOUSED UP$'
has "the mouse selects text and the middle button pastes it" '^PASTE COPYME$'
has "a double click selects a word (beta-gamma)" '^WORD beta-gamma$'
has "a triple click the line, pasted bracketed (2004)" '^LINE E\[200~alpha beta-gamma deltaE\[201~$'
has "the wheel toward the user in a full-screen program: three down arrows" '^WHEEL (E\[B){3}$'
has "a program that asks gets SGR mouse reports" '^REP E\[<0;6;1ME\[<0;6;1m$'
has "chvt 1 shows terminal 0 again" '^BACK vt 0 '
has "the USB keyboard types into the terminal shown" '^kbd-on-screen [1-9]'
has "kernel.irq.usb=1: hart 1 takes the keyboard's interrupts" '^INTR +[0-9]+: +[0-9]+ +[1-9][0-9]* +PLIC +usb \(kernel\.irq hart 1\)$'
has "every hart's PLIC context lets every source through" '^INTR THR: +0 +0 +PLIC'
python3 -I tests/rv64/vt/screen.py "$O/scroll.ppm" "$O/cyr.ppm" os/share/fonts/unscii-16.hex || fail=1
[ $fail -eq 0 ] && echo "ok   $N"
[ $fail -eq 0 ]
