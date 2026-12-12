/* keymap.h - keyboard layouts (keymap.c): what a key of the US layout's
 * typing block gives in another layout. No kernel headers: kbdmap(8)
 * and the host test use it too. */
#ifndef KEYMAP_H
#define KEYMAP_H

#define KEYMAP_USAGES 0x65              /* HID usages 0..0x64: letters, digits, punctuation, the ISO key */

/* one key of a layout file, as kbdmap(8) hands it to the kernel */
struct kbd_key {
    unsigned int usage, plain, shifted, caps;   /* caps: Caps Lock acts as Shift on it */
};

/* KBD_SETMAP's argument: slot 0 or 1, count keys at the user address
 * keys; count 0 empties the slot (the built-in US layout) */
struct kbd_map {
    long slot, count, keys;
};

#define KBD_SETMAP 0x5680
#define KBD_SETSWITCH 0x5681            /* arg: KBD_SWITCH_*, by value */
#define KBD_GETSTATE 0x5682             /* arg: long *: the layout in use, 0 or 1 */
#define KBD_SELECT 0x5683               /* arg: 0 or 1, by value */
#define KBD_SWITCH_NONE 0
#define KBD_SWITCH_ALT_SHIFT 1
#define KBD_SWITCH_CTRL_SHIFT 2
#define KBD_SWITCH_CAPSLOCK 3

struct kbd_layout {
    int loaded;
    unsigned int plain[KEYMAP_USAGES], shifted[KEYMAP_USAGES];
    unsigned char caps[KEYMAP_USAGES];
};

/* 0, or -1 for a usage or code point out of range (the layout is then empty) */
int keymap_set(struct kbd_layout *l, const struct kbd_key *keys, long n);

/* the code point a key gives with Shift and Caps Lock as they are; 0
 * when the layout does not change that key (the US layout's applies) */
unsigned int keymap_char(const struct kbd_layout *l, int usage, int shift, int caps_lock);

/* a code point as UTF-8 into out (4 bytes room): the length */
int keymap_utf8(unsigned int cp, char *out);

#endif
