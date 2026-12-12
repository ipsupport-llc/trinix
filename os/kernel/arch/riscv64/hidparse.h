/* hidparse.h - a HID report descriptor's input reports, as far as a
 * keyboard and a mouse need them (hidparse.c). No kernel headers: the
 * host builds it too, for tests/rv64/usb/hidtest.c. */
#ifndef HIDPARSE_H
#define HIDPARSE_H

#define HID_REPORTS 4                   /* mouse or keyboard reports kept, by report ID */

/* a field of an input report: its first bit after the report ID byte and
 * its width; size 0 when the report has no such field */
struct hid_field {
    int bit, size, is_signed, relative;
    long max;                           /* its logical maximum (an absolute axis: the far edge) */
};

struct hid_mouse_report {
    int id;                             /* the report ID, 0 when the reports carry none */
    struct hid_field buttons;           /* buttons 1.. as consecutive bits; size = how many */
    struct hid_field x, y, wheel;
};

struct hid_kbd_report {
    int id;
    struct hid_field mods;              /* Left Control .. Right GUI, one bit each */
    struct hid_field keys;              /* the key array: size = bits a slot, keys_count slots */
    int keys_count;
};

struct hid_layout {
    int ids;                            /* the reports start with a report ID byte */
    int nmouse, nkbd;
    struct hid_mouse_report mouse[HID_REPORTS];
    struct hid_kbd_report kbd[HID_REPORTS];
};

/* 0 when the descriptor parsed and has a mouse or keyboard report; -1 otherwise */
int hid_parse(const unsigned char *desc, int len, struct hid_layout *out);

/* field f of a report's data (after the ID byte), len bytes of it: the
 * value, sign-extended when f is signed; 0 when the field is missing or
 * does not fit */
long hid_get(const unsigned char *data, int len, const struct hid_field *f);

/* the layout's report with this ID, or 0 */
const struct hid_mouse_report *hid_mouse_of(const struct hid_layout *l, int id);
const struct hid_kbd_report *hid_kbd_of(const struct hid_layout *l, int id);

#endif
