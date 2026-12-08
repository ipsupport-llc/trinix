/* x86_64d.c - tas's x86-64 target, the rest: the data directives
 * (.byte 1, .half 2, .word 4, .dword 8 bytes; .zero .asciz .ascii
 * .align) and TOB8's numbers with target 2 (docs/PORT-X86-64.md §2),
 * as riscv64's tas/rv64d.c does them for target 1.
 *
 * 64-bit values go through cval (tools/trc/cval.c), never a host long
 * beyond a 27-trit word, so a trivm-hosted tas writes the same bytes
 * as a 64-bit host.
 */
#include "tas.h"
#include "x86enc.h"
#include "../trc/cval.h"

/* x86-64 instructions are unaligned; nothing to do at a label */
void x_align(void) {}

/* a number as a cval: decimal, 0x hex, 'c', or an .equ name */
void x_cnum(char *s, struct cval *v)
{
    struct sym *y;
    int neg = 0, base = 10, any = 0;
    s = skipws(s);
    if (isalpha(*s) || *s == '_' || *s == '.' || *s == '\'') {
        long x = expr(s, &y);
        if (y) die("expected a number", s);
        cv_set(v, x);
        return;
    }
    if (*s == '-') { neg = 1; s++; } else if (*s == '+') s++;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    cv_set(v, 0);
    for (; *s; s++) {
        int c = tolower(*s), d = isdigit(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
        if (d >= base) die("bad number", s);
        if (cv_digit(v, base, d)) die("number does not fit 64 bits", s);
        any = 1;
    }
    if (!any) die("bad number", s);
    if (neg) cv_neg(v, v);
}

/* ---- data ---- */

static void put_bytes(struct cval *v, int n)
{
    for (int i = 0; i < n; i++) put_unit(cv_field(v, 8 * i, 8));
}

/* .byte/.half/.word/.dword: n bytes each; a symbol (.word, .dword)
 * gets an ABS32 or ABS64 relocation; a number must fit, signed or
 * unsigned */
static void data(char *rest, int n)
{
    char *a[256];
    int k = split(rest, a, 256);
    struct sym *y;
    struct cval v, lim, neg;
    for (int i = 0; i < k; i++) {
        char *s = skipws(a[i]);
        if (isalpha(*s) || *s == '_' || *s == '.') {
            long add = expr(s, &y);
            if (y) {
                if (n < 4) die("a symbol needs .word or .dword", s);
                if (pass == 2 && y->sec < 0 && !y->ext) die("undefined symbol", y->name);
                add_rel(n == 8 ? X_ABS64 : X_ABS32, y, add);
                cv_set(&v, 0);
                put_bytes(&v, n);
                continue;
            }
        }
        x_cnum(s, &v);
        if (n < 8) {                    /* -2^(8n-1) .. 2^(8n)-1 */
            cv_set(&lim, 1);
            cv_shl(&lim, &lim, 8 * n);
            cv_set(&neg, 1);
            cv_shl(&neg, &neg, 8 * n - 1);
            cv_neg(&neg, &neg);
            if (cv_cmp(&v, &lim, 0) >= 0 || cv_cmp(&v, &neg, 0) < 0) die("value does not fit", s);
        }
        put_bytes(&v, n);
    }
}

/* the bytes of a string: as riscv64's str_bytes (tas/rv64d.c) */
static void str_bytes(char *rest, int zero)
{
    char *p = skipws(rest);
    if (*p != '"') die("expected string", rest);
    p++;
    while (*p && *p != '"') {
        long c = *p;
        if (c == '\\') {
            p++;
            c = *p == 'n' ? 10 : *p == 't' ? 9 : *p == 'r' ? 13 : *p == '0' ? 0 : *p == 'e' ? 27 : *p;
        }
        p++;
#ifdef __trivm__
        if (c >= 128) {
            int more = c >= 65536 ? 3 : c >= 2048 ? 2 : 1;
            long d = 1;
            for (int i = 0; i < more; i++) d = d * 64;
            put_unit((more == 3 ? 240 : more == 2 ? 224 : 192) + c / d);
            while (more-- > 0) {
                d = d / 64;
                put_unit(128 + c / d % 64);
            }
            continue;
        }
#endif
        put_unit(c < 0 ? c + 256 : c);
    }
    if (*p != '"') die("unterminated string", rest);
    if (*skipws(p + 1)) die("junk after the string", p + 1);
    if (zero) put_unit(0);
}

extern int x_bits32;

int x_directive(char *d, char *rest)
{
    struct sym *y;
    long v;
    if (!strcmp(d, ".bits32")) { x_bits32 = 1; return 1; }   /* the boot stub */
    if (!strcmp(d, ".bits64")) { x_bits32 = 0; return 1; }
    if (!strcmp(d, ".byte")) { data(rest, 1); return 1; }
    if (!strcmp(d, ".half")) { data(rest, 2); return 1; }
    if (!strcmp(d, ".word")) { data(rest, 4); return 1; }
    if (!strcmp(d, ".dword")) { data(rest, 8); return 1; }
    if (!strcmp(d, ".zero") || !strcmp(d, ".space")) {
        v = expr(rest, &y);
        if (y || v < 0) die("bad size", rest);
        for (long i = 0; i < v; i++) put_unit(0);
        return 1;
    }
    if (!strcmp(d, ".asciz")) { str_bytes(rest, 1); return 1; }
    if (!strcmp(d, ".ascii")) { str_bytes(rest, 0); return 1; }
    if (!strcmp(d, ".align")) {
        v = expr(rest, &y);
        if (y || v < 1 || v > 4096) die(".align takes a power of two (bytes) up to 4096", rest);
        long p = 1;
        while (p < v) p = p * 2;
        if (p != v) die(".align takes a power of two (bytes) up to 4096", rest);
        while (secsz[cursec] % v) put_unit(cursec == 0 ? 144 : 0);   /* NOP in .text */
        if (v > secalign[cursec]) secalign[cursec] = v;
        return 1;
    }
    return 0;
}

/* ---- TOB8 with target 2: "TOB8", the target (2 = x86-64), then
 * signed LEB128 numbers, names as a length and bytes, sections as
 * bytes (riscv64's format, docs/TOOLCHAIN-RV64.md §3.7) ---- */

void x_put_magic(FILE *f)
{
    fputs("TOB8", f);
    x_put_num(f, 2);
}

void x_put_num(FILE *f, long v)
{
    for (;;) {
        long b = x_mod(v, 128);
        v = x_fdiv(v, 128);
        if ((v == 0 && b < 64) || (v == -1 && b >= 64)) { putc((int)b, f); return; }
        putc((int)(b + 128), f);
    }
}

void x_put_str(FILE *f, char *s)
{
    long n = (long)strlen(s);
    x_put_num(f, n);
    for (long i = 0; i < n; i++) putc(s[i], f);
}

void x_put_units(FILE *f, long *u, long n)
{
    for (long i = 0; i < n; i++) putc((int)u[i], f);
}
