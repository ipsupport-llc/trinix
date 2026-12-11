/* tld.h - the linker's core (tld.c, tldar.h) and its targets
 * (tld_trivm.c, tld_rv64.c). The core reads objects and libraries, resolves
 * symbols, lays out the sections and writes maps; a target knows its
 * object format's numbers, its page, its relocation kinds and its
 * executable format.
 */
#ifndef TLD_H
#define TLD_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HASH 4096

enum { TGT_TRIVM = 1, TGT_RV64 = 2, TGT_X86_64 = 3 };

struct rel {
    int sec;
    long off;
    int kind;
    int tsec;           /* >= 0: local section of this object */
    char *tname;        /* else: global symbol */
    long add;
    long anchor;        /* riscv64 LO12 kinds: the offset of their auipc */
};

struct lsym { char *name; int sec; long off; int global; };

struct obj {
    char *file, *mod;
    long size[3];
    long align[3];             /* riscv64: each section's alignment (TOB8) */
    long *buf[2];
    struct lsym *syms;
    int nsym;
    char **exts;
    int next_;
    struct rel *rels;
    int nrel;
    long addr[3];
    int used, lib;
    long secpos;               /* library member: where its sections start (words) */
    int stub;                  /* indexed archive member not read yet */
    long memberpos;            /* ... and where it starts (tldar.h) */
    int scanned;
    struct obj *next;
};

struct gsym {
    char *name;
    struct obj *o;      /* 0 = linker-defined */
    int sec;
    long off, val;
    struct gsym *next;
};


extern struct obj *objs;
extern int errors;

/* tld.c */
void die(char *msg, char *arg);

/* tld_trivm.c */
int tv_rnum(FILE *f, long *v);
int tv_rstr(FILE *f, char *buf);
int tv_runits(FILE *f, long *u, long n);
long tv_pos(FILE *f);
void tv_seek(FILE *f, long pos);
long tv_span(long units);
long tv_obj_magic(void);
long tv_lib_magic(void);
void tv_wnum(FILE *f, long v);
void tv_wstr(FILE *f, char *s);
long tv_page(void);
void tv_patch(struct obj *o, struct rel *r, long s);
void tv_write(char *out, long eaddr, long base, long etext, long dbase, long edata, long end,
              int raw, int strip, long pbase);

/* tld_rv64.c */
int rv_rmagic(FILE *f, long *m);
int rv_rnum(FILE *f, long *v);
int rv_rstr(FILE *f, char *buf);
int rv_runits(FILE *f, long *u, long n);
void rv_wlibmagic(FILE *f);
void rv_wnum(FILE *f, long v);
void rv_wstr(FILE *f, char *s);
void rv_patch(struct obj *o, struct rel *r, long s);
void rv_write(char *out, long eaddr, long base, long etext, long dbase, long edata, long end,
              int raw, int strip, long pbase);

/* tld/x86_64.c */
int x_rmagic(FILE *f, long *m);
int x_rnum(FILE *f, long *v);
int x_rstr(FILE *f, char *buf);
int x_runits(FILE *f, long *u, long n);
void x_wlibmagic(FILE *f);
void x_wnum(FILE *f, long v);
void x_wstr(FILE *f, char *s);
void x_patch(struct obj *o, struct rel *r, long s);
void x_write(char *out, long eaddr, long base, long etext, long dbase, long edata, long end,
              int raw, int strip, long pbase);
#endif
