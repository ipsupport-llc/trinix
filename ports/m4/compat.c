/* compat.c - OpenBSD's ohash(3), which m4 uses and trinix's libc
 * does not have: a small open-addressed hash table for the macro
 * table. trinix's own file. */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "ohash.h"

#define HASH_START 2166136261U
#define HASH_STEP 16777619U

static const char *keyof(struct ohash *h, void *p)
{
    return (const char *)p + h->info.key_offset;
}

static size_t keylen(const char *start, const char *end)
{
    const char *p = start;
    while ((!end || p < end) && *p) p++;
    return p - start;
}

static uint32_t ohash_interval(const char *start, const char **pend)
{
    const char *end = pend ? *pend : 0;
    const char *p = start;
    uint32_t h = HASH_START;

    while ((!end || p < end) && *p) {
        h = (h ^ (unsigned char)*p++) * HASH_STEP;
    }
    if (pend) *pend = p;
    return h;
}

void *ohash_create_entry(struct ohash_info *info, const char *start, const char **pend)
{
    const char *end = pend ? *pend : 0;
    size_t n = keylen(start, end);
    char *p = info->alloc(info->key_offset + n + 1, info->data);

    if (!p) return 0;
    memcpy(p + info->key_offset, start, n);
    p[info->key_offset + n] = 0;
    if (pend) *pend = start + n;
    return p;
}

void ohash_init(struct ohash *h, unsigned int logsize, struct ohash_info *info)
{
    h->info = *info;
    h->size = 1;
    while (logsize-- > 0 && h->size < 1U << 24) h->size *= 2;
    h->total = 0;
    h->t = info->calloc(h->size, sizeof(struct _ohash_record), info->data);
}

static int keyeq(const char *key, const char *start, size_t n)
{
    return !strncmp(key, start, n) && key[n] == 0;
}

static unsigned int lookup(struct ohash *h, const char *start, size_t n, uint32_t hv)
{
    unsigned int i;

    if (!h->t) return 0;
    i = hv & (h->size - 1);
    while (h->t[i].p) {
        if (keyeq(keyof(h, h->t[i].p), start, n)) return i;
        i = (i + 1) & (h->size - 1);
    }
    return i;
}

static unsigned int ohash_lookup_interval(struct ohash *h, const char *start, const char *end, uint32_t hv)
{
    return lookup(h, start, keylen(start, end), hv);
}

static int grow(struct ohash *h)
{
    struct _ohash_record *old = h->t;
    unsigned int n, i, oldsize = h->size;

    h->size *= 2;
    h->t = h->info.calloc(h->size, sizeof(struct _ohash_record), h->info.data);
    if (!h->t) {
        h->t = old;
        h->size = oldsize;
        return 0;
    }
    for (n = 0; n < oldsize; n++) {
        void *p = old[n].p;
        const char *q;
        uint32_t hv;
        if (!p) continue;
        q = keyof(h, p);
        hv = ohash_interval(q, 0);
        i = hv & (h->size - 1);
        while (h->t[i].p) i = (i + 1) & (h->size - 1);
        h->t[i].p = p;
    }
    h->info.free(old, h->info.data);
    return 1;
}

void *ohash_find(struct ohash *h, unsigned int i)
{
    return h->t ? h->t[i].p : 0;
}

void *ohash_insert(struct ohash *h, unsigned int i, void *p)
{
    void *old;

    if (!h->t) return 0;
    old = h->t[i].p;
    if (!old) {
        if ((h->total + 1) * 4 >= h->size * 3) {
            const char *q = keyof(h, p);
            if (grow(h))
                i = lookup(h, q, strlen(q), ohash_interval(q, 0));
        }
        h->total++;
    }
    h->t[i].p = p;
    return old;
}

void *ohash_first(struct ohash *h, unsigned int *i)
{
    *i = 0;
    return ohash_next(h, i);
}

void *ohash_next(struct ohash *h, unsigned int *i)
{
    while (h->t && *i < h->size) {
        void *p = h->t[*i].p;
        (*i)++;
        if (p) return p;
    }
    return 0;
}

unsigned int ohash_qlookupi(struct ohash *h, const char *start, const char **pend)
{
    const char *end = pend ? *pend : 0;
    uint32_t hv = ohash_interval(start, pend);

    if (pend) end = *pend;
    return ohash_lookup_interval(h, start, end, hv);
}

unsigned int ohash_qlookup(struct ohash *h, const char *start)
{
    const char *end = 0;
    uint32_t hv = ohash_interval(start, &end);

    return ohash_lookup_interval(h, start, end, hv);
}
