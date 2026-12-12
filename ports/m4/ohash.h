/* ohash.h - the part of OpenBSD's open hashing interface m4 uses,
 * implemented in compat.c for trinix. trinix's own file. */
#ifndef M4_OHASH_H
#define M4_OHASH_H
#include <stddef.h>
#include <stdint.h>

struct ohash_info {
    ptrdiff_t key_offset;
    void *data;
    void *(*calloc)(size_t, size_t, void *);
    void (*free)(void *, void *);
    void *(*alloc)(size_t, void *);
};

struct _ohash_record {
    void *p;
};

struct ohash {
    struct _ohash_record *t;
    struct ohash_info info;
    unsigned int size;
    unsigned int total;
};

void ohash_init(struct ohash *, unsigned int, struct ohash_info *);
void *ohash_find(struct ohash *, unsigned int);
void *ohash_insert(struct ohash *, unsigned int, void *);
void *ohash_first(struct ohash *, unsigned int *);
void *ohash_next(struct ohash *, unsigned int *);
void *ohash_create_entry(struct ohash_info *, const char *, const char **);
unsigned int ohash_qlookupi(struct ohash *, const char *, const char **);
unsigned int ohash_qlookup(struct ohash *, const char *);

#endif
