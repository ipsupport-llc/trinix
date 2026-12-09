/* tas.h - the assembler's core (tas.c) and its targets (tas_trivm.c,
 * tas_rv64.c).
 *
 * The core reads lines, keeps symbols, sections and relocations, runs
 * the two passes and writes the object; a target encodes instructions
 * and its own data directives, and knows its object format's numbers.
 */
#ifndef TAS_H
#define TAS_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define NSEC 3
#define HASH 2048

enum { TGT_TRIVM = 1, TGT_RV64 = 2, TGT_X86_64 = 3 };

struct sym {
    char *name;
    int sec;            /* -1 undefined / extern */
    long off;
    int global, ext, isequ;
    long val;           /* .equ value */
    struct sym *next;
};

struct rel {
    int sec;
    long off;
    int kind;
    struct sym *s;
    long add;
    long anchor;        /* riscv64 LO12 kinds: the offset of their auipc */
};


extern struct sym *tab[HASH];
extern long *secbuf[NSEC];
extern long seccap[NSEC];
extern long secsz[NSEC];
extern int cursec;
extern struct rel *rels;
extern int nrel;
extern long secalign[NSEC];
extern int pass, lineno;
extern int iter;            /* pass 1 runs again while a target relaxes */
extern int stmtno;          /* the instruction statement's number in this pass */

/* tas.c */
void die(char *msg, char *arg);
struct sym *lookup(char *name, int create);
void put_unit(long v);
int add_rel(int kind, struct sym *s, long add);
char *skipws(char *p);
void rtrim(char *p);
int isid(int c);
int split(char *p, char **out, int max);
long number(char *s, int *ok);
long expr(char *s, struct sym **sp);
void need(int n, int want, char *op);

/* tas_trivm.c */
void tv_instr(char *mn, char *rest);
int tv_directive(char *d, char *rest);
void tv_align(void);
void tv_put_magic(FILE *f);
void tv_put_num(FILE *f, long v);
void tv_put_str(FILE *f, char *s);
void tv_put_units(FILE *f, long *u, long n);

/* tas_rv64.c, tas_rv64d.c */
void rv_instr(char *mn, char *rest);
int rv_directive(char *d, char *rest);
void rv_align(void);
int rv_relax_again(void);
void rv_put_magic(FILE *f);
void rv_put_num(FILE *f, long v);
void rv_put_str(FILE *f, char *s);
void rv_put_units(FILE *f, long *u, long n);

/* tas/x86_64.c, tas/x86_64d.c */
void x_instr(char *mn, char *rest);
int x_directive(char *d, char *rest);
void x_align(void);
void x_put_magic(FILE *f);
void x_put_num(FILE *f, long v);
void x_put_str(FILE *f, char *s);
void x_put_units(FILE *f, long *u, long n);
#endif
