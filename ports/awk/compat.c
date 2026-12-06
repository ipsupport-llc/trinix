/* compat.c - towupper and towlower for awk's toupper() and tolower()
 * on trinix, whose libc has no <wctype.h> (compat.h, TRINIX.md): ASCII,
 * Latin-1, Greek and Cyrillic; other code points are left as they are.
 * trinix's own file. */
#include <ctype.h>
#include "compat.h"

int towupper(int c)
{
	if (c < 128) return toupper(c);
	if ((c >= 0xE0 && c <= 0xFE && c != 0xF7) ||      /* Latin-1 */
	    (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) ||   /* Greek */
	    (c >= 0x430 && c <= 0x44F))                   /* Cyrillic */
		return c - 32;
	if (c >= 0x450 && c <= 0x45F) return c - 80;      /* Cyrillic Ѐ-Џ */
	return c;
}

int towlower(int c)
{
	if (c < 128) return tolower(c);
	if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) ||
	    (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) ||
	    (c >= 0x410 && c <= 0x42F))
		return c + 32;
	if (c >= 0x400 && c <= 0x40F) return c + 80;
	return c;
}
