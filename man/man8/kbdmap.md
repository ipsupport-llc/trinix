# KBDMAP(8)

## NAME

kbdmap - keyboard layouts for USB keyboards

## SYNOPSIS

    kbdmap [-s SWITCH] LAYOUT [LAYOUT2]
    kbdmap -s SWITCH
    kbdmap -n 1 | 2
    kbdmap -q
    kbdmap -l

## DESCRIPTION

**kbdmap** gives the USB keyboards a layout, or two to switch between:
LAYOUT is a name in /usr/share/kbdmap (NAME.kbd) or a path; `us` is the
kernel's own. Keys type the layout's characters, as UTF-8, into the
screen's terminals (vt(4)) or the console. Ctrl and Alt combinations
always use the US characters, so Ctrl-C is ^C in every layout.

**-s** sets the chord that switches between the two layouts: `alt+shift`
or `ctrl+shift` (the second modifier pressed with no other key),
`capslock` (Caps Lock switches; Shift-Caps Lock is still Caps Lock) or
`none`. Scroll Lock's LED is on while the second layout is in use.
**-n** picks a layout, **-q** prints the one in use (1 or 2), **-l**
lists the layouts there are. Loading layouts starts with the first.
Root only for all but **-q** and **-l**.

The kbdmap service loads `kbdmap_layouts` with `kbdmap_switch`
(rc.conf(5); `us` and `alt+shift` by default: `sysrc kbdmap_layouts="us ru"`
adds Russian) at boot when there is a screen or a USB keyboard.

A layout file is text, a key a line: the key's character in the US
layout (unshifted: a..z, 0..9, `- = [ ] \ ; ' ` , . /`, or `iso` for the
key beside left Shift on ISO keyboards), the character it gives, the
one with Shift (each a UTF-8 character or U+XXXX), and `caps` when Caps
Lock acts as Shift on it. Lines starting with # are comments. Keys a
file does not name keep the US characters.

## EXIT STATUS

0 on success; 1 on an error (no such layout, a bad line, not root); 2
for a usage error.

## FILES

/usr/share/kbdmap/ru.kbd: Russian, JCUKEN, as on a standard PC
keyboard.

## SEE ALSO

vt(4), console(4), vtfont(8), rc.conf(5)
