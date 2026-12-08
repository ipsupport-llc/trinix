/* usbkbd.c - HID boot-protocol keyboards: their reports as the bytes an
 * xterm sends, for the screen's terminal (vt.c) when there is a screen
 * and for the console otherwise.
 *
 * What a key sends follows /etc/termcap's xterm entry and xterm itself:
 * letters, digits and punctuation in the US layout (Caps Lock for the
 * letters), Enter CR, Backspace DEL (Ctrl-Backspace BS), Tab (Shift-Tab
 * ESC [ Z), Escape; the arrows, Home and End as ESC O x in the terminal's
 * cursor-key mode (DECCKM) and ESC [ x otherwise; Insert, Delete, Page
 * Up and Down as ESC [ 2 ~, 3, 5, 6; F1-F4 ESC O P-S, F5-F12 ESC [ 15 ~
 * .. 24 ~; with Shift, Alt or Ctrl those keys carry xterm's modifier
 * parameter (ESC [ 1 ; 5 A is Ctrl-Up). Ctrl makes control characters of
 * letters and of @ [ \ ] ^ _ / ? ` and 2-8 as xterm does; Alt puts ESC
 * before a character. The keypad gives digits with Num Lock and the
 * navigation keys without. Alt-F1..F4 (Ctrl-Alt too) shows terminal 1..4
 * and sends nothing. Ctrl-Alt-Del (the keypad's Del without Num Lock
 * too) asks init for an orderly reboot, as `reboot` does, unless
 * kernel.ctrlaltdel is 0: then it is ESC [ 3 ; 7 ~ like any key.
 *
 * Layouts (kbdmap(8), keymap.c): two slots, each the built-in US layout
 * when empty; a loaded one gives its own characters, as UTF-8, for the
 * keys it names, Shift and Caps Lock as it says. Ctrl and Alt always
 * work on the US characters (Ctrl-C is ^C in any layout). A chord
 * switches between the two (Alt-Shift, Ctrl-Shift, or Caps Lock, whose
 * own job then needs Shift); Scroll Lock's LED is on while the second
 * is in use.
 *
 * Typematic repeat is the host's work with a boot keyboard: the last key
 * pressed repeats after 500 ms, 30 times a second, until it or another
 * key changes (the lock keys and Alt-Fn do not repeat). The lock state is
 * one for all keyboards; usbd shows it on their LEDs (usb.c).
 *
 * Reports arrive in the xHCI event dispatch (hart 0's tick or the
 * controller's interrupt); their bytes wait in a queue until
 * usb_hid_flush, at the end of that dispatch, hands them on. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "usb.h"
#include "keymap.h"

#define USBKQ 256

static unsigned char kq[USBKQ];
static unsigned int kq_head, kq_tail, kq_console;   /* kq_console: bytes the console has yet to take */
static int caps_lock, num_lock;
/* two layouts (kbdmap(8)): an empty slot is the built-in US layout; the
 * one in use, and the chord that switches between them */
static struct kbd_layout layouts[2];
static int layout, switch_mode = KBD_SWITCH_NONE;
static int mods;                         /* the modifiers of the last report */
static int rep_code;                     /* the key that repeats, 0: none */
static long rep_due;

#define REPEAT_DELAY 500
#define REPEAT_EVERY 33

#define M_CTRL 0x11
#define M_SHIFT 0x22
#define M_ALT 0x44

/* a whole key's bytes or none: a sequence is never cut */
static void kq_puts(const char *s, int n)
{
    if (USBKQ - (kq_tail - kq_head) < (unsigned int)n) return;
    for (int i = 0; i < n; i++) kq[kq_tail++ % USBKQ] = (unsigned char)s[i];
}

static void put_byte(int c, int alt)
{
    char b[2];
    int n = 0;
    if (alt) b[n++] = 27;
    b[n++] = (char)c;
    kq_puts(b, n);
}

/* ESC [ ... final, with xterm's modifier parameter m (1: none) */
static void put_csi(int num, int m, int final)
{
    char b[16];
    int n = 0;
    b[n++] = 27;
    b[n++] = '[';
    if (num >= 10) b[n++] = (char)('0' + num / 10);
    if (num) b[n++] = (char)('0' + num % 10);
    if (m > 1) {
        if (!num) b[n++] = '1';
        b[n++] = ';';
        b[n++] = (char)('0' + m);
    }
    b[n++] = (char)final;
    kq_puts(b, n);
}

/* the arrows, Home, End, F1-F4: ESC O x unmodified (the arrows and Home
 * and End only in cursor-key mode, F1-F4 always), else ESC [ 1 ; m x */
static void put_ss3(int final, int m, int ss3)
{
    if (m > 1 || !ss3) { put_csi(0, m, final); return; }
    char b[3] = { 27, 'O', (char)final };
    kq_puts(b, 3);
}

static int usage_char(int code, int shift)
{
    static const char digits[] = "1234567890";
    static const char digits_shift[] = "!@#$%^&*()";
    static const char punct[12] = { '-', '=', '[', ']', '\\', '#', ';', '\'', '`', ',', '.', '/' };
    static const char punct_shift[12] = { '_', '+', '{', '}', '|', '~', ':', '"', '~', '<', '>', '?' };
    if (code >= 0x04 && code <= 0x1d) {
        int c = 'a' + code - 0x04;
        if (shift ^ caps_lock) c += 'A' - 'a';
        return c;
    }
    if (code >= 0x1e && code <= 0x27) return shift ? digits_shift[code - 0x1e] : digits[code - 0x1e];
    if (code >= 0x2d && code <= 0x38) return shift ? punct_shift[code - 0x2d] : punct[code - 0x2d];
    if (code == 0x64) return shift ? '|' : '\\';     /* the key beside left Shift on ISO boards */
    return 0;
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

static void emit_key(int code, int m_bits)
{
    int shift = (m_bits & M_SHIFT) != 0, ctrl = (m_bits & M_CTRL) != 0, alt = (m_bits & M_ALT) != 0;
    int m = 1 + shift + 2 * alt + 4 * ctrl;              /* xterm's modifier parameter */
    int app = vt_cursor_app();
    static const char arrows[4] = { 'C', 'D', 'B', 'A' };          /* 0x4f..0x52 */
    static const int fnum[8] = { 15, 17, 18, 19, 20, 21, 23, 24 }; /* F5..F12 */
    if (code >= 0x59 && code <= 0x63 && !num_lock) {     /* the keypad's navigation keys */
        static const unsigned char nav[11] = { 0x4d, 0x51, 0x4e, 0x50, 0, 0x4f, 0x4a, 0x52, 0x4b, 0x49, 0x4c };
        if (!nav[code - 0x59]) { put_csi(0, m, 'E'); return; }   /* 5: the keypad's centre */
        code = nav[code - 0x59];
    }
    switch (code) {
    case 0x28: case 0x58: put_byte('\r', alt); return;
    case 0x29: put_byte(27, alt); return;
    case 0x2a: put_byte(ctrl ? 8 : 127, alt); return;
    case 0x2b: if (shift) put_csi(0, 1, 'Z'); else put_byte('\t', alt); return;
    case 0x2c: put_byte(ctrl ? 0 : ' ', alt); return;
    case 0x49: put_csi(2, m, '~'); return;
    case 0x4a: put_ss3('H', m, app); return;
    case 0x4b: put_csi(5, m, '~'); return;
    case 0x4c: put_csi(3, m, '~'); return;
    case 0x4d: put_ss3('F', m, app); return;
    case 0x4e: put_csi(6, m, '~'); return;
    case 0x4f: case 0x50: case 0x51: case 0x52: put_ss3(arrows[code - 0x4f], m, app); return;
    case 0x54: put_byte('/', alt); return;
    case 0x55: put_byte('*', alt); return;
    case 0x56: put_byte('-', alt); return;
    case 0x57: put_byte('+', alt); return;
    }
    if (code >= 0x3a && code <= 0x3d) { put_ss3('P' + code - 0x3a, m, 1); return; }
    if (code >= 0x3e && code <= 0x45) { put_csi(fnum[code - 0x3e], m, '~'); return; }
    if (code >= 0x59 && code <= 0x63) { put_byte("1234567890."[code - 0x59], alt); return; }
    if (!ctrl && !alt) {                        /* the layout's character, as UTF-8 */
        unsigned int cp = keymap_char(&layouts[layout], code, shift, caps_lock);
        if (cp) {
            char b[4];
            kq_puts(b, keymap_utf8(cp, b));
            return;
        }
    }
    int c = usage_char(code, shift);           /* US: also every Ctrl and Alt combination */
    if (!c) return;
    if (ctrl) {
        int k = ctrl_char(c);
        if (k >= 0) c = k;
    }
    put_byte(c, alt);
}

static int repeats(int code)
{
    return code != 0x39 && code != 0x53 && code != 0x47 && code != 0x46 && code != 0x48 &&
           code < 0xe0;
}

static void lock_changed(void)
{
    wakeup(xhci_port_chan());               /* usbd shows it on the LEDs */
}

/* a key went down */
static void switch_layout(void)
{
    if (!layouts[1].loaded && !layouts[0].loaded) return;   /* US alone: nothing to switch to */
    layout ^= 1;
    lock_changed();                             /* Scroll Lock's LED shows the second layout */
}

static void key_down(int code, int m_bits)
{
    if (code == 0x39 && switch_mode == KBD_SWITCH_CAPSLOCK && !(m_bits & M_SHIFT)) {
        switch_layout();                        /* Shift-Caps Lock is still Caps Lock */
        rep_code = 0;
        return;
    }
    if (code == 0x39) { caps_lock ^= 1; lock_changed(); rep_code = 0; return; }
    if (code == 0x53) { num_lock ^= 1; lock_changed(); rep_code = 0; return; }
    if (code >= 0x3a && code <= 0x3d && (m_bits & M_ALT)) {      /* Alt-F1..F4: a terminal */
        vt_switch(code - 0x3a);
        rep_code = 0;
        return;
    }
    if ((code == 0x4c || (code == 0x63 && !num_lock)) && (m_bits & M_CTRL) && (m_bits & M_ALT) &&
        ctrlaltdel) {                                            /* Ctrl-Alt-Del: a reboot */
        ctrlaltdel_request();
        rep_code = 0;
        return;
    }
    emit_key(code, m_bits);
    rep_code = repeats(code) ? code : 0;
    rep_due = arch_clock_ms() + REPEAT_DELAY;
}

static int pressed(const unsigned char *report, int code)
{
    for (int i = 2; i < 8; i++) if (report[i] == code) return 1;
    return 0;
}

/* A keyboard whose report descriptor parsed: its report brought to the
 * boot layout (modifiers, a reserved byte, the first six keys); 0 for a
 * report that is not the keyboard's (consumer keys on another ID) */
static int to_boot(struct usb_hid *h, int len, unsigned char *out)
{
    int skip = h->layout.ids ? 1 : 0;
    if (len <= skip) return 0;
    const struct hid_kbd_report *k = hid_kbd_of(&h->layout, skip ? h->report[0] : 0);
    if (!k) return 0;
    const unsigned char *data = h->report + skip;
    struct hid_field slot = k->keys;
    out[0] = (unsigned char)hid_get(data, len - skip, &k->mods);
    out[1] = 0;
    for (int i = 0; i < 6; i++, slot.bit += slot.size)
        out[2 + i] = i < k->keys_count ? (unsigned char)hid_get(data, len - skip, &slot) : 0;
    return 1;
}

/* Boot layout: byte 0 modifiers, byte 1 reserved, bytes 2..7 the keys
 * held. A keydown is a key that was not in this keyboard's previous
 * report; a repeating key that is no longer held stops. */
void usb_kbd_report(struct usb_hid *h, int len)
{
    unsigned char boot[8], *r = h->report, *prev = h->prev;
    if (h->parsed) {
        if (!to_boot(h, len, boot)) return;
        r = boot;
    } else if (len < 8) return;
    if (r[2] == 1 && r[3] == 1) {           /* rollover: no reliable keydowns */
        for (int i = 0; i < 8; i++) prev[i] = r[i];
        return;
    }
    /* the switch chord: when its second modifier goes down with no other key */
    int chord = switch_mode == KBD_SWITCH_ALT_SHIFT ? M_ALT : switch_mode == KBD_SWITCH_CTRL_SHIFT ? M_CTRL : 0;
    if (chord && (r[0] & chord) && (r[0] & M_SHIFT) && !((prev[0] & chord) && (prev[0] & M_SHIFT)) &&
        !r[2])
        switch_layout();
    mods = r[0];
    if (rep_code && pressed(prev, rep_code) && !pressed(r, rep_code)) rep_code = 0;
    for (int i = 2; i < 8; i++) {
        int code = r[i];
        if (code > 3 && !pressed(prev, code)) key_down(code, r[0]);
    }
    for (int i = 0; i < 8; i++) prev[i] = r[i];
}

/* a keyboard went away or failed: whatever it held is released */
void usb_kbd_gone(void) { rep_code = 0; }

/* hart 0's tick: the held key's repeats */
void usb_kbd_tick(long now)
{
    if (!rep_code || now < rep_due) return;
    emit_key(rep_code, mods);
    rep_due = now + REPEAT_EVERY;
}

/* the LEDs' output report: bit 0 Num Lock, bit 1 Caps Lock */
int usb_kbd_leds(void) { return num_lock | caps_lock << 1 | layout << 2; }

/* kbdmap(8)'s calls, on the console or a screen terminal (tty.c) */
long rv_kbd_ioctl(long req, long va)
{
    switch (req) {
    case KBD_SETMAP: {
        struct kbd_map m;
        if (cur->uid != 0) return -EPERM;
        if (copyin(cur, (char *)&m, va, sizeof m) < 0) return -EFAULT;
        if (m.slot < 0 || m.slot > 1 || m.count < 0 || m.count > KEYMAP_USAGES) return -EINVAL;
        static struct kbd_key keys[KEYMAP_USAGES];
        if (m.count && copyin(cur, (char *)keys, m.keys, m.count * (long)sizeof keys[0]) < 0) return -EFAULT;
        struct kbd_layout *l = &layouts[m.slot];
        if (keymap_set(l, keys, m.count) < 0) return -EINVAL;
        if (layout == m.slot && !l->loaded && m.slot == 1) { layout = 0; lock_changed(); }
        return 0;
    }
    case KBD_SETSWITCH:
        if (cur->uid != 0) return -EPERM;
        if (va < KBD_SWITCH_NONE || va > KBD_SWITCH_CAPSLOCK) return -EINVAL;
        switch_mode = (int)va;
        return 0;
    case KBD_SELECT:
        if (cur->uid != 0) return -EPERM;
        if (va < 0 || va > 1) return -EINVAL;
        if (layout != va) { layout = (int)va; lock_changed(); }
        return 0;
    case KBD_GETSTATE: {
        long n = layout;
        return copyout(cur, va, (char *)&n, sizeof n) < 0 ? -EFAULT : 0;
    }
    }
    return -ENOTTY;
}

/* the queue's bytes to the screen's terminal, or left for the console's
 * reads (rv_usb_cons_getc); 1 when the console got new input */
int usb_hid_flush(void)
{
    usb_mouse_flush();
    if (vt_screen()) {
        while (kq_head != kq_tail) vt_key(kq[kq_head++ % USBKQ]);
        kq_console = kq_tail;
        return 0;
    }
    int fresh = kq_console != kq_tail;
    kq_console = kq_tail;
    return fresh;
}

int rv_usb_cons_getc(void)
{
    if (vt_screen() || kq_head == kq_tail) return 0;
    return kq[kq_head++ % USBKQ];
}

#endif
