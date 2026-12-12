# VT(4)

## NAME

vt, ttyv - the screen's terminals

## SYNOPSIS

    /dev/ttyv0 ... /dev/ttyv3    (character, major 13)
    /proc/vt

## DESCRIPTION

On a machine with a screen (the VisionFive 2's HDMI output, QEMU's
bochs-display) the kernel runs four terminals on it, one shown at a
time; Alt+F1 to Alt+F4 on a USB keyboard, or chvt(8), shows another.
Each is a terminal with its own line discipline (tty(4)) and its own
size, the screen's in characters of 8x16 pixels (240x67 at 1920x1080,
128x48 at 1024x768). The keyboard types into the terminal shown. The
kernel's messages appear on ttyv0 as well as on the console. Without a
screen, opening one fails with ENXIO.

The terminals understand the sequences of termcap(5)'s xterm entry:
cursor motion, erasing, inserting and deleting characters and lines,
scrolling and scroll regions, SGR (bold, dim, underline, reverse and
colours; 256-colour and direct colours are brought to the nearest of
the 16), saving the cursor, the cursor-key mode, autowrap, cursor
visibility, the alternate screen, the cursor position report
(ESC [ 6 n), device attributes, and DEC line drawing. Text is UTF-8.
Sequences they do not know are skipped whole.

The kernel's own font has ASCII and line drawing; vtfont(8) loads one
with more (Latin, Cyrillic, Greek), and the vtfont service does at
boot (rc.conf(5): `vtfont_font`). A character no font has shows as a
box.

ioctls on a screen terminal (root): `VT_ACTIVATE` (0x5606) with N
shows terminal N - 1; `VT_GETACTIVE` (0x5670) stores the index of the
one shown; `VT_SETFONT` (0x5671) loads a font (struct vt_font: the
glyph count and the user addresses of the code points, ascending, and
of 16 bytes a glyph; a count of 0 goes back to the kernel's font).

/proc/vt (root) is the text of the terminal shown: a line "vt N cursor
X Y size COLSxROWS", then its rows without trailing blanks.

The mouse is moused(8)'s: it draws the pointer and a selection through
mouse(4)'s ioctls, and types pastes and mouse reports in; a program
asks for those reports and for bracketed paste with xterm's private
modes 1000, 1002, 1003, 1006 and 2004.

## SEE ALSO

tty(4), console(4), mouse(4), moused(8), chvt(8), vtfont(8), ttys(5), termcap(5)
