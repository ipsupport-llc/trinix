/* vgacon.c - the VGA text screen behind the screen's terminals
 * (vt.c): 80x25 cells at physical 0xB8000, the hardware cursor
 * through the CRTC (ports 0x3D4/0x3D5). This is what Proxmox's
 * noVNC shows for its default display: SeaBIOS leaves mode 3 set
 * up, so the driver only writes cells - a character byte (the
 * code point where it is printable ASCII, a few line-drawing
 * characters as their CP437 codes, else '?') and an attribute
 * (the vt colours reordered to VGA's, the background's bright
 * bit dropped: the attribute's fourth background bit is blink
 * in the BIOS mode). The keyboard is the PS/2 one's (ps2kbd.c);
 * the serial console is untouched beside it, and /etc/ttys runs
 * a login on each. */
#include "../../kernel.h"

#ifdef __x86_64__

#define VGA ((volatile unsigned short *)P2V(0xB8000L))
#define COLS 80
#define ROWS 25

/* vt colour index (ANSI order) to VGA's (blue and red swapped) */
static const unsigned char vga_col[16] = { 0, 4, 2, 6, 1, 5, 3, 7, 8, 12, 10, 14, 9, 13, 11, 15 };

static unsigned short vga_cell(unsigned int cell)
{
    long cp = VT_CP(cell);
    int c;
    if (cp >= 32 && cp < 127) c = (int)cp;
    else if (cp == 0x2500 || cp == 0x2501) c = 0xC4;    /* ─ */
    else if (cp == 0x2502 || cp == 0x2503) c = 0xB3;    /* │ */
    else if (cp == 0x250C) c = 0xDA;
    else if (cp == 0x2510) c = 0xBF;
    else if (cp == 0x2514) c = 0xC0;
    else if (cp == 0x2518) c = 0xD9;
    else if (cp == 0x251C) c = 0xC3;
    else if (cp == 0x2524) c = 0xB4;
    else if (cp == 0x252C) c = 0xC2;
    else if (cp == 0x2534) c = 0xC1;
    else if (cp == 0x253C) c = 0xC5;
    else if (cp == 0x2550) c = 0xCD;
    else if (cp == 0x2551) c = 0xBA;
    else if (cp == 0x2591) c = 0xB0;
    else if (cp == 0x2592) c = 0xB1;
    else if (cp == 0x2593) c = 0xB2;
    else if (cp == 0x2588) c = 0xDB;
    else if (cp == 0x25A0) c = 0xFE;
    else if (cp == 0x2190) c = 0x1B;
    else if (cp == 0x2191) c = 0x18;
    else if (cp == 0x2192) c = 0x1A;
    else if (cp == 0x2193) c = 0x19;
    else c = '?';
    int at = vga_col[VT_FG(cell)] + (vga_col[VT_BG(cell)] & 7) * 16;
    return (unsigned short)(c + at * 256);
}

static void op_draw(int x, int y, unsigned int cell)
{
    if (x < 0 || y < 0 || x >= COLS || y >= ROWS) return;
    VGA[y * COLS + x] = vga_cell(cell);
}

static int op_scroll_up(void)
{
    for (long i = 0; i < (ROWS - 1) * COLS; i++) VGA[i] = VGA[i + COLS];
    for (long i = (ROWS - 1) * COLS; i < ROWS * COLS; i++) VGA[i] = 0x0720;
    return 1;
}

static void op_cursor(int x, int y, unsigned int cell, int on)
{
    (void)cell;
    long pos = on && x >= 0 && x < COLS && y >= 0 && y < ROWS ? y * COLS + x : ROWS * COLS;
    x_outb(0x3D4, 14);
    x_outb(0x3D5, pos / 256);
    x_outb(0x3D4, 15);
    x_outb(0x3D5, pos % 256);
    /* the cursor's shape: an underline, on */
    x_outb(0x3D4, 10);
    x_outb(0x3D5, 14);
    x_outb(0x3D4, 11);
    x_outb(0x3D5, 15);
}

static void op_clear(void)
{
    for (long i = 0; i < ROWS * COLS; i++) VGA[i] = 0x0720;
}

static const struct vt_ops vga_ops = { op_draw, op_scroll_up, op_cursor, op_clear };

void x_ps2_start(void);                 /* ps2kbd.c */

/* kmain, after tty_init: the screen's terminals and their
 * keyboard. A VGA is a PC's furniture (Proxmox's default
 * display, QEMU's std): attach unconditionally - without one
 * the writes land in the memory hole and the logins on ttyvN
 * simply never see a key. */
void x_screen_start(void)
{
    vt_attach(COLS, ROWS, &vga_ops);
    if (vt_screen()) {
        x_ps2_start();
        kprintf("vga: text console 80x25, PS/2 keyboard\n");
    }
}

#endif
