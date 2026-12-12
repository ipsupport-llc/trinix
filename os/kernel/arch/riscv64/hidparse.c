/* hidparse.c - HID report descriptors (HID 1.11, 6.2.2): which input
 * report carries a mouse's buttons, X, Y and wheel and a keyboard's
 * modifiers and key array, at which bits, how wide and whether signed
 * or relative, for each report ID.
 *
 * A device in the report protocol sends what its descriptor says: a
 * receiver's mouse puts a report ID first and 12-bit motion after 16
 * buttons, nothing like the boot layout. Short items are read with their
 * global state (usage page, logical minimum and maximum, report size,
 * count and ID, push and pop) and local usages (a list, or a minimum and
 * maximum); each Input item advances the bit offset of its report ID.
 * Output and Feature items have offsets of their own and are skipped,
 * as are long items. */
#include "hidparse.h"

#define MAX_USAGES 32
#define MAX_IDS 16
#define STACK 4

struct global {
    unsigned int page, size, count, id;
    long lmin, lmax;
};

static struct hid_mouse_report *mouse_for(struct hid_layout *l, int id)
{
    for (int i = 0; i < l->nmouse; i++) if (l->mouse[i].id == id) return &l->mouse[i];
    if (l->nmouse >= HID_REPORTS) return 0;
    struct hid_mouse_report *m = &l->mouse[l->nmouse++];
    struct hid_mouse_report zero = { 0 };
    *m = zero;
    m->id = id;
    return m;
}

static struct hid_kbd_report *kbd_for(struct hid_layout *l, int id)
{
    for (int i = 0; i < l->nkbd; i++) if (l->kbd[i].id == id) return &l->kbd[i];
    if (l->nkbd >= HID_REPORTS) return 0;
    struct hid_kbd_report *k = &l->kbd[l->nkbd++];
    struct hid_kbd_report zero = { 0 };
    *k = zero;
    k->id = id;
    return k;
}

static void field(struct hid_field *f, int bit, const struct global *g, int relative)
{
    f->bit = bit;
    f->size = (int)g->size;
    f->is_signed = g->lmin < 0;
    f->relative = relative;
    f->max = g->lmax;
}

int hid_parse(const unsigned char *desc, int len, struct hid_layout *out)
{
    struct global g = { 0 }, stack[STACK];
    int depth = 0;
    unsigned int usages[MAX_USAGES], umin = 0, umax = 0;
    int nus = 0, range = 0;
    int ids[MAX_IDS], offs[MAX_IDS], nids = 0;
    const unsigned char *p = desc, *end = desc + len;
    struct hid_layout zero = { 0 };
    *out = zero;
    while (p < end) {
        unsigned int b = *p++;
        if (b == 0xfe) {                         /* a long item: its size, its tag, its data */
            if (p + 2 > end) break;
            p += 2 + p[0];
            continue;
        }
        int sz = b & 3;
        if (sz == 3) sz = 4;
        if (p + sz > end) break;
        unsigned long u = 0;
        for (int k = 0; k < sz; k++) u |= (unsigned long)p[k] << (8 * k);
        long s = sz == 1 ? (long)(signed char)u : sz == 2 ? (long)(short)u : sz == 4 ? (long)(int)u : 0;
        p += sz;
        int type = (int)(b >> 2 & 3), tag = (int)(b >> 4);
        if (type == 1) {                         /* global */
            switch (tag) {
            case 0: g.page = (unsigned int)u; break;
            case 1: g.lmin = s; break;
            case 2: g.lmax = s; break;
            case 7: g.size = (unsigned int)u; break;
            case 8: g.id = (unsigned int)u; out->ids = 1; break;
            case 9: g.count = (unsigned int)u; break;
            case 10: if (depth < STACK) stack[depth++] = g; break;
            case 11: if (depth > 0) g = stack[--depth]; break;
            }
            continue;
        }
        if (type == 2) {                         /* local: a usage carries its page when 4 bytes long */
            unsigned int us = sz == 4 ? (unsigned int)u : g.page << 16 | (unsigned int)u;
            if (tag == 0 && nus < MAX_USAGES) usages[nus++] = us;
            else if (tag == 1) { umin = us; range = 1; }
            else if (tag == 2) { umax = us; range = 1; }
            continue;
        }
        if (type != 0) continue;
        if (tag == 8 && g.size > 0 && g.size <= 32 && g.count > 0 && g.count <= 256) {   /* Input */
            int slot = 0;
            while (slot < nids && ids[slot] != (int)g.id) slot++;
            if (slot == nids) {
                if (nids == MAX_IDS) return -1;
                ids[nids] = (int)g.id;
                offs[nids++] = 0;
            }
            int off = offs[slot], constant = u & 1, variable = u & 2, relative = (u & 4) != 0;
            if (!constant && variable) {
                for (unsigned int i = 0; i < g.count; i++) {
                    unsigned int us = nus ? usages[i < (unsigned int)nus ? i : (unsigned int)nus - 1]
                                    : range ? (umin + i <= umax ? umin + i : umax) : 0;
                    unsigned int page = us >> 16, id = us & 0xffff;
                    int bit = off + (int)(i * g.size);
                    if (page == 1 && (id == 0x30 || id == 0x31 || id == 0x38)) {
                        struct hid_mouse_report *m = mouse_for(out, (int)g.id);
                        if (m) field(id == 0x30 ? &m->x : id == 0x31 ? &m->y : &m->wheel, bit, &g, relative);
                    } else if (page == 9 && id >= 1 && id <= 32 && g.size == 1) {
                        struct hid_mouse_report *m = mouse_for(out, (int)g.id);
                        if (m && id == 1) { m->buttons.bit = bit; m->buttons.size = 1; }
                        else if (m && m->buttons.size && bit == m->buttons.bit + (int)id - 1 &&
                                 (int)id > m->buttons.size) m->buttons.size = (int)id;
                    } else if (page == 7 && id >= 0xe0 && id <= 0xe7 && g.size == 1) {
                        struct hid_kbd_report *k = kbd_for(out, (int)g.id);
                        if (k && id == 0xe0) { k->mods.bit = bit; k->mods.size = 1; }
                        else if (k && k->mods.size && bit == k->mods.bit + (int)(id - 0xe0)) k->mods.size = (int)(id - 0xe0) + 1;
                    }
                }
            } else if (!constant) {              /* an array: a keyboard's keys */
                unsigned int first = nus ? usages[0] : umin;
                if (first >> 16 == 7) {
                    struct hid_kbd_report *k = kbd_for(out, (int)g.id);
                    if (k && !k->keys.size) {
                        k->keys.bit = off;
                        k->keys.size = (int)g.size;
                        k->keys_count = (int)g.count;
                    }
                }
            }
            offs[slot] = off + (int)(g.size * g.count);
        }
        nus = 0;                                 /* a main item ends the locals */
        range = 0;
        umin = umax = 0;
    }
    /* keep the reports that are what they claim: a pointer with X and Y,
     * a keyboard with its key array */
    int n = 0;
    for (int i = 0; i < out->nmouse; i++)
        if (out->mouse[i].x.size && out->mouse[i].y.size) out->mouse[n++] = out->mouse[i];
    out->nmouse = n;
    n = 0;
    for (int i = 0; i < out->nkbd; i++)
        if (out->kbd[i].keys.size == 8) out->kbd[n++] = out->kbd[i];
    out->nkbd = n;
    return out->nmouse || out->nkbd ? 0 : -1;
}

long hid_get(const unsigned char *data, int len, const struct hid_field *f)
{
    if (!f->size || f->size > 32 || f->bit < 0 || (f->bit + f->size + 7) / 8 > len) return 0;
    unsigned long v = 0;
    for (int i = 0; i < f->size; i++) {
        int b = f->bit + i;
        if (data[b / 8] >> (b % 8) & 1) v |= 1UL << i;
    }
    if (f->is_signed && f->size < 64 && (v >> (f->size - 1) & 1)) return (long)(v | ~0UL << f->size);
    return (long)v;
}

const struct hid_mouse_report *hid_mouse_of(const struct hid_layout *l, int id)
{
    for (int i = 0; i < l->nmouse; i++) if (l->mouse[i].id == id) return &l->mouse[i];
    return 0;
}

const struct hid_kbd_report *hid_kbd_of(const struct hid_layout *l, int id)
{
    for (int i = 0; i < l->nkbd; i++) if (l->kbd[i].id == id) return &l->kbd[i];
    return 0;
}
