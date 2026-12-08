#ifndef _WCTYPE_H
#define _WCTYPE_H
/* wctype.h - the case of a code point, beyond ASCII's tolower and
 * toupper: the simple mappings of the Unicode character database (one
 * code point to one), all scripts that have case. A code point without
 * a counterpart, a negative value and WEOF come back as they are.
 * Only the case mappings are here; the iswalpha family is not. On
 * trivm a char is a code point (up to 19682); a binary machine's text
 * is UTF-8, which the caller decodes first. os/lib/wctype.c, generated
 * by os/lib/mkwctype.py. */
typedef int wint_t;
#define WEOF (-1)
wint_t towlower(wint_t c);
wint_t towupper(wint_t c);
#endif
