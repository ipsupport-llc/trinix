/* keymap.c - keyboard layouts: a table per layout from HID usage to the
 * code points of the key alone and with Shift. Keys a layout does not
 * name keep the US layout's characters (usbkbd.c). */
#include "keymap.h"

int keymap_set(struct kbd_layout *l, const struct kbd_key *keys, long n)
{
    for (int i = 0; i < KEYMAP_USAGES; i++) {
        l->plain[i] = l->shifted[i] = 0;
        l->caps[i] = 0;
    }
    l->loaded = 0;
    for (long i = 0; i < n; i++) {
        const struct kbd_key *k = &keys[i];
        if (k->usage >= KEYMAP_USAGES || k->usage < 4 || k->plain > 0x10ffff || k->shifted > 0x10ffff ||
            (k->plain >= 0xd800 && k->plain < 0xe000) || (k->shifted >= 0xd800 && k->shifted < 0xe000)) {
            for (int u = 0; u < KEYMAP_USAGES; u++) l->plain[u] = l->shifted[u] = 0;
            return -1;
        }
        l->plain[k->usage] = k->plain;
        l->shifted[k->usage] = k->shifted;
        l->caps[k->usage] = k->caps != 0;
    }
    l->loaded = n > 0;
    return 0;
}

unsigned int keymap_char(const struct kbd_layout *l, int usage, int shift, int caps_lock)
{
    if (!l->loaded || usage < 0 || usage >= KEYMAP_USAGES || !l->plain[usage]) return 0;
    if (caps_lock && l->caps[usage]) shift = !shift;
    return shift && l->shifted[usage] ? l->shifted[usage] : l->plain[usage];
}

int keymap_utf8(unsigned int cp, char *out)
{
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xc0 | cp >> 6); out[1] = (char)(0x80 | (cp & 0x3f)); return 2; }
    if (cp < 0x10000) {
        out[0] = (char)(0xe0 | cp >> 12);
        out[1] = (char)(0x80 | (cp >> 6 & 0x3f));
        out[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | cp >> 18);
    out[1] = (char)(0x80 | (cp >> 12 & 0x3f));
    out[2] = (char)(0x80 | (cp >> 6 & 0x3f));
    out[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
}
