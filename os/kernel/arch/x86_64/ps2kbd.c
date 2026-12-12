/* ps2kbd.c - the PS/2 keyboard on the i8042 (ports 0x60/0x64),
 * as Proxmox's noVNC types into it: scan codes as the bytes an
 * xterm sends, for the screen's terminal (vt.c), like the
 * riscv64 USB keyboard (usbkbd.c) - the same sequences, the
 * same Ctrl and Alt rules, Alt-F1..F4 switching terminals and
 * Ctrl-Alt-Del asking for a reboot. The controller is left (and
 * put) in its translating mode, so the codes read are scan code
 * set 1; set 2 untranslated never reaches this file. The
 * keyboard's own typematic repeat sends repeated make codes,
 * so no repeat is synthesized here.
 *
 * Polling, as the machine's interrupts go: x_ps2_poll (from
 * arch_irq_pending, under the big kernel lock) drains the
 * controller's output, one bounded pass a call, and hands the
 * bytes to vt_key. IRQ1 is unmasked too, so a key wakes an idle
 * CPU out of HLT at once.
 *
 * The mouse on the second port (status bit 5 marks its bytes) is put
 * in IntelliMouse mode when it takes the sample-rate knock (200, 100,
 * 80; ID 3: four-byte packets with the wheel), else the plain three
 * bytes; its packets go to /dev/mouse (mouse.c) for moused. A byte 0
 * without its always-set bit 3 is out of step and dropped until one
 * comes that has it. No IRQ12: the tick's poll reads it. */
#include "../../kernel.h"

#ifdef __x86_64__

#define KBD_DATA 0x60
#define KBD_STAT 0x64
#define KBD_CMD 0x64

static int kbd_ready;
static int aux_ready, aux_wheel, aux_n;
static unsigned char aux_pkt[4];
static int shift_l, shift_r, ctrl_l, ctrl_r, alt_l, alt_r, caps_lock, num_lock, e0;

static int wait_in(void)                /* the input buffer empties */
{
    for (long i = 0; i < 100000; i++)
        if (!(x_inb(KBD_STAT) & 2)) return 1;
    return 0;
}

static int wait_out(void)               /* a byte to read */
{
    for (long i = 0; i < 100000; i++)
        if (x_inb(KBD_STAT) & 1) return 1;
    return 0;
}

/* the mouse's next byte, keyboard bytes passed over; -1 when none comes */
static int aux_read(void)
{
    for (long i = 0; i < 100000; i++) {
        long st = x_inb(KBD_STAT);
        if (!(st & 1)) continue;
        long b = x_inb(KBD_DATA);
        if (st & 0x20) return (int)b;
    }
    return -1;
}

/* a command to the mouse (through 0xD4) and its ACK */
static int aux_cmd(int c)
{
    if (!wait_in()) return -1;
    x_outb(KBD_CMD, 0xD4);
    if (!wait_in()) return -1;
    x_outb(KBD_DATA, c);
    return aux_read() == 0xFA ? 0 : -1;
}

static void aux_start(void)
{
    if (!wait_in()) return;
    x_outb(KBD_CMD, 0xA8);                      /* the second port on */
    if (aux_cmd(0xF6) < 0) return;              /* defaults: no mouse answers, none is used */
    /* the IntelliMouse knock: rates 200, 100, 80, then its ID says 3 */
    int knock[3] = { 200, 100, 80 };
    for (int i = 0; i < 3; i++)
        if (aux_cmd(0xF3) < 0 || aux_cmd(knock[i]) < 0) return;
    if (aux_cmd(0xF2) < 0) return;
    aux_wheel = aux_read() == 3;
    if (aux_cmd(0xF4) < 0) return;              /* reporting on */
    aux_ready = 1;
    aux_n = 0;
}

/* a mouse byte; a whole packet goes to /dev/mouse: buttons in bits
 * 0-2 (left, right, middle), X and Y 9-bit two's complement (the signs
 * in bits 4 and 5, Y up positive), the wheel's fourth byte signed and
 * positive toward the user (as Linux's psmouse reads them) */
static void aux_byte(int b)
{
    if (aux_n == 0 && !(b & 0x08)) return;      /* out of step: wait for a first byte */
    aux_pkt[aux_n++] = (unsigned char)b;
    if (aux_n < (aux_wheel ? 4 : 3)) return;
    aux_n = 0;
    int h = aux_pkt[0];
    long dx = aux_pkt[1] - (h & 0x10 ? 256 : 0), dy = aux_pkt[2] - (h & 0x20 ? 256 : 0);
    if (h & 0xC0) dx = dy = 0;                  /* overflowed: the motion is not to be trusted */
    long wheel = aux_wheel ? -(long)(signed char)aux_pkt[3] : 0;
    mouse_input(h & 7, dx, -dy, wheel, 0, 0, 0, 0, 0);
}

void x_ps2_start(void)
{
    if (kbd_ready) return;
    kbd_ready = 1;
    /* drain what the firmware left, then the configuration:
     * the keyboard's interrupt on, its clock on, translation on */
    while (x_inb(KBD_STAT) & 1) x_inb(KBD_DATA);
    long cfg = -1;
    if (wait_in()) {
        x_outb(KBD_CMD, 0x20);          /* read the configuration byte */
        if (wait_out()) cfg = x_inb(KBD_DATA);
    }
    if (cfg < 0) cfg = 0x40;
    cfg |= 0x41;                        /* IRQ1, translation */
    cfg &= ~0x10;                       /* the keyboard's clock runs */
    if (wait_in()) {
        x_outb(KBD_CMD, 0x60);          /* write it back */
        if (wait_in()) x_outb(KBD_DATA, cfg);
    }
    if (wait_in()) x_outb(KBD_CMD, 0xAE);       /* the keyboard interface on */
    x_pic_unmask(1);                            /* IRQ1 wakes an idle CPU */
    aux_start();
    /* the LEDs follow the lock state from here (set_leds) */
}

static void set_leds(void)
{
    if (!wait_in()) return;
    x_outb(KBD_DATA, 0xED);
    if (!wait_out()) return;
    x_inb(KBD_DATA);                    /* the ACK (or whatever came) */
    if (!wait_in()) return;
    x_outb(KBD_DATA, caps_lock * 4 + num_lock * 2);
}

/* ---- the bytes a key sends (usbkbd.c's rules) ---- */

static void put_byte(int c, int alt)
{
    if (alt) vt_key(27);
    vt_key(c);
}

/* ESC [ ... final, with xterm's modifier parameter m (1: none) */
static void put_csi(int num, int m, int final)
{
    vt_key(27);
    vt_key('[');
    if (num >= 10) vt_key('0' + num / 10);
    if (num) vt_key('0' + num % 10);
    if (m > 1) {
        if (!num) vt_key('1');
        vt_key(';');
        vt_key('0' + m);
    }
    vt_key(final);
}

static void put_ss3(int final, int m, int ss3)
{
    if (m > 1 || !ss3) { put_csi(0, m, final); return; }
    vt_key(27);
    vt_key('O');
    vt_key(final);
}

/* set-1 make codes of the character keys (US layout) */
static int key_char(int code, int shift)
{
    static const char row1[] = "1234567890-=";
    static const char row1s[] = "!@#$%^&*()_+";
    static const char row2[] = "qwertyuiop[]";
    static const char row2s[] = "QWERTYUIOP{}";
    static const char row3[] = "asdfghjkl;'`";
    static const char row3s[] = "ASDFGHJKL:\"~";
    static const char row4[] = "\\zxcvbnm,./";
    static const char row4s[] = "|ZXCVBNM<>?";
    int c = 0;
    if (code >= 0x02 && code <= 0x0D) c = (shift ? row1s : row1)[code - 0x02];
    else if (code >= 0x10 && code <= 0x1B) c = (shift ? row2s : row2)[code - 0x10];
    else if (code >= 0x1E && code <= 0x29) c = (shift ? row3s : row3)[code - 0x1E];
    else if (code >= 0x2B && code <= 0x35) c = (shift ? row4s : row4)[code - 0x2B];
    else if (code == 0x39) c = ' ';
    else if (code == 0x56) c = shift ? '|' : '\\';       /* beside left Shift, ISO */
    if (caps_lock && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
        /* Caps Lock flips what Shift alone chose, for letters */
        if (shift && c >= 'A' && c <= 'Z') c += 'a' - 'A';
        else if (!shift && c >= 'a' && c <= 'z') c += 'A' - 'a';
    }
    return c;
}

/* Ctrl with a character, as xterm: -1 when it stays what it is */
static int ctrl_char(int c)
{
    if (c >= 'a' && c <= 'z') return c - 'a' + 1;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 1;
    switch (c) {
    case '@': case '2': case ' ': case '`': return 0;
    case '[': case '3': return 27;
    case '\\': case '4': return 28;
    case ']': case '5': return 29;
    case '^': case '6': return 30;
    case '_': case '7': case '/': return 31;
    case '8': case '?': return 127;
    }
    return -1;
}

/* a make code: an xterm sequence (or a vt switch, or the reboot) */
static void key_down(int code, int ext)
{
    int shift = shift_l || shift_r, ctrl = ctrl_l || ctrl_r, alt = alt_l || alt_r;
    int m = 1 + shift + 2 * alt + 4 * ctrl;              /* xterm's modifier parameter */
    int app = vt_cursor_app();
    switch (code) {
    case 0x2A: shift_l = 1; return;
    case 0x36: shift_r = 1; return;
    case 0x1D: if (ext) ctrl_r = 1; else ctrl_l = 1; return;
    case 0x38: if (ext) alt_r = 1; else alt_l = 1; return;
    case 0x3A: if (!ext) { caps_lock ^= 1; set_leds(); } return;
    case 0x45: if (!ext) { num_lock ^= 1; set_leds(); } return;
    case 0x46: return;                                   /* Scroll Lock: nothing */
    case 0x5B: case 0x5C: case 0x5D: return;             /* the GUI and menu keys */
    }
    if (!ext && code >= 0x3B && code <= 0x58) {          /* F1..F12 */
        static const int fnum[8] = { 15, 17, 18, 19, 20, 21, 23, 24 };
        int f = code <= 0x44 ? code - 0x3B : code == 0x57 ? 10 : code == 0x58 ? 11 : -1;
        if (f < 0) return;
        if (f < 4 && alt) { vt_switch(f); return; }      /* Alt-F1..F4 */
        if (f < 4) put_ss3('P' + f, m, 1);
        else put_csi(fnum[f - 4], m, '~');
        return;
    }
    if (ext || (!num_lock && code >= 0x47 && code <= 0x53)) {
        /* the navigation keys, and the keypad's without Num Lock */
        int nav = ext ? code : code;
        switch (nav) {
        case 0x47: put_ss3('H', m, app); return;         /* Home */
        case 0x48: put_ss3('A', m, app); return;         /* Up */
        case 0x49: put_csi(5, m, '~'); return;           /* Page Up */
        case 0x4B: put_ss3('D', m, app); return;         /* Left */
        case 0x4D: put_ss3('C', m, app); return;         /* Right */
        case 0x4F: put_ss3('F', m, app); return;         /* End */
        case 0x50: put_ss3('B', m, app); return;         /* Down */
        case 0x51: put_csi(6, m, '~'); return;           /* Page Down */
        case 0x52: put_csi(2, m, '~'); return;           /* Insert */
        case 0x53:                                       /* Delete */
            if (ctrl && alt && ctrlaltdel) { ctrlaltdel_request(); return; }
            put_csi(3, m, '~'); return;
        case 0x1C: put_byte('\r', alt); return;          /* the keypad's Enter */
        case 0x35: put_byte('/', alt); return;           /* the keypad's / */
        case 0x4C: if (!ext) put_csi(0, m, 'E'); return; /* the keypad's centre */
        }
        if (ext) return;                                 /* an E0 key not named */
    }
    switch (code) {
    case 0x01: put_byte(27, alt); return;
    case 0x0E: put_byte(ctrl ? 8 : 127, alt); return;
    case 0x0F: if (shift) put_csi(0, 1, 'Z'); else put_byte('\t', alt); return;
    case 0x1C: put_byte('\r', alt); return;
    case 0x37: put_byte('*', alt); return;
    case 0x4A: put_byte('-', alt); return;
    case 0x4E: put_byte('+', alt); return;
    }
    if (code >= 0x47 && code <= 0x53) {                  /* the keypad, Num Lock on */
        put_byte("789-456+1230."[code - 0x47], alt);
        return;
    }
    int c = key_char(code, shift);
    if (!c) return;
    if (ctrl) {
        int k = ctrl_char(c);
        if (k >= 0) c = k;
    }
    put_byte(c, alt);
}

static void key_up(int code, int ext)
{
    switch (code) {
    case 0x2A: shift_l = 0; break;
    case 0x36: shift_r = 0; break;
    case 0x1D: if (ext) ctrl_r = 0; else ctrl_l = 0; break;
    case 0x38: if (ext) alt_r = 0; else alt_l = 0; break;
    }
}

/* one byte off the controller, through the E0 prefixes; a Pause
 * (E1) drops its two following bytes by just ignoring them as
 * unknown codes */
static void kbd_byte(int b)
{
    if (b == 0xE0) { e0 = 1; return; }
    if (b == 0xE1) { e0 = 0; return; }
    if (b == 0xFA || b == 0xFE) { e0 = 0; return; }      /* ACK, resend */
    int ext = e0;
    e0 = 0;
    if (b & 0x80) key_up(b & 0x7F, ext);
    else key_down(b, ext);
}

/* arch_irq_pending's poll; 1 when a key's bytes went to a screen
 * terminal. Bounded a call; the rest waits for the next. */
int x_ps2_poll(void)
{
    if (!kbd_ready || !vt_screen()) return 0;
    int did = 0;
    for (long i = 0; i < 64; i++) {
        long st = x_inb(KBD_STAT);
        if (!(st & 1)) break;
        long b = x_inb(KBD_DATA);
        if (st & 0x20) {                        /* the mouse's */
            if (aux_ready) aux_byte((int)b);
            continue;
        }
        kbd_byte((int)b);
        did = 1;
    }
    return did;
}

#endif
