/* vt.h - the screen's terminals (vt.c): NVT of them, /dev/ttyv0..,
 * ttys[VT_TTY(i)], one shown at a time on a screen a driver attaches.
 *
 * A cell is a character and its colours, already resolved (bold
 * brightened, reverse swapped), so a driver only paints it: bits 0..20
 * the code point, 21..24 the foreground, 25..28 the background (indices
 * into the 16-colour palette), bit 29 underline. vt_glyph gives the
 * bitmap: from the loaded font (VT_SETFONT, vtfont(8)), else the
 * kernel's own ASCII and line drawing, else U+FFFD. */
#ifndef VT_H
#define VT_H

#define VT_TTY(i) (NPTY + 1 + (i))
#define VT_CP(c) ((long)((c) & 0x1fffff))
#define VT_FG(c) ((int)((c) >> 21 & 15))
#define VT_BG(c) ((int)((c) >> 25 & 15))
#define VT_UL(c) ((int)((c) >> 29 & 1))
#define VT_FONT_H 16                  /* glyphs are 8x16, a byte a row */

/* ioctls on a screen terminal */
#define VT_ACTIVATE 0x5606            /* show terminal arg + 1 (Linux's numbering) */
#define VT_GETACTIVE 0x5670           /* the shown terminal's index, into *arg */
#define VT_SETFONT 0x5671             /* arg: struct vt_font; root; count 0: the built-in font */
struct vt_font { long count, codes, bits; };   /* count glyphs; user addresses of 4-byte
                                                  code points, ascending, and of 16-byte bitmaps */

struct vt_ops {
    void (*draw)(int x, int y, unsigned int cell);          /* paint one cell */
    int (*scroll_up)(void);       /* move the whole screen up a row; 0: cannot, vt.c repaints */
    void (*cursor)(int x, int y, unsigned int cell, int on);
    void (*clear)(void);          /* every cell blank, before a full repaint */
};

void vt_attach(int cols, int rows, const struct vt_ops *ops);
int vt_screen(void);                 /* a screen is attached: the keyboard types into it */
void vt_klog(int c);                 /* the kernel's messages, shown on terminal 0 */
void vt_output(int vt, int c);       /* a byte written to ttyvN, after OPOST */
void vt_sync(int vt);                /* the end of a write: the cursor shows */
void vt_key(int c);                  /* a byte from a keyboard to the terminal shown */
void vt_switch(int n);
int vt_cursor_app(void);             /* DECCKM of the terminal shown: ESC O A for the arrows */
/* a mouse's report: motion in mouse counts, buttons (bit 0 left, 1
 * right, 2 middle) as they are now, wheel clicks (+ away from the user) */
void vt_mouse(int dx, int dy, int buttons, int wheel);
long vt_text(char *buf, long max);   /* the shown terminal's text (/proc/vt) */
const unsigned char *vt_glyph(long cp);
long vt_ioctl(int vt, long req, long va);
long vt_text_size(void);

#endif
