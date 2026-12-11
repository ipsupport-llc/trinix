# VTFONT(8)

## NAME

vtfont - load the screen's font

## SYNOPSIS

    vtfont NAME | FILE
    vtfont -d
    vtfont -l

## DESCRIPTION

**vtfont** gives the screen's terminals (vt(4)) a font: NAME is a font
in /usr/share/vtfont (NAME.vtf.gz or NAME.vtf), FILE a path; a file
ending in .gz is read through gzip. Every terminal shows it at once.
**-d** goes back to the kernel's own font (ASCII and line drawing),
**-l** lists the fonts there are. Root only.

The vtfont service loads `vtfont_font` (rc.conf(5); unscii-16 by
default) at boot when there is a screen.

A font file is "VTF1", the glyph count and the height (16) as 4-byte
little-endian words, the code points (4 bytes each, ascending), then
16 bytes a glyph, a byte a row with bit 7 the leftmost pixel.
tools/mkfont.py in the source tree writes them from a .hex font.

## EXIT STATUS

0 when the font is loaded; 1 on an error (no screen, not a font file,
not root).

## FILES

/usr/share/vtfont/unscii-16.vtf.gz: unscii-16 by Viznut (public
domain), 2997 glyphs: Latin, Cyrillic, Greek, line and block drawing,
symbols.

## SEE ALSO

vt(4), chvt(8), rc.conf(5)
