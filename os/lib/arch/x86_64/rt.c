/* rt.c - trc's runtime on x86-64: none is needed, every C operator is
 * an instruction (docs/TOOLCHAIN-RV64.md §3.10). What is here are the
 * functions libc calls in trivm's rt.c and rt64.c. */

/* pthread.c: on trivm the bit-operator helpers stop growing their
 * tables once there are threads; nothing to do here */
void __rt_threads(void) { }

/* printf's %lld and strtoll's digits: rt64.c does them on trivm with
 * two-word arithmetic; here a long long is a register */
long __fmt64(char *buf, long long *a, long base, long is_signed, long upper)
{
    unsigned long v = (unsigned long)*a;
    char tmp[70], *dg = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0, k = 0;
    if (is_signed && *a < 0) { buf[k++] = '-'; v = 0 - v; }
    do { tmp[n++] = dg[v % (unsigned long)base]; v = v / (unsigned long)base; } while (v);
    while (n > 0) buf[k++] = tmp[--n];
    buf[k] = 0;
    return k;
}

void __parse64(long long *d, char *s, char **end, long base)
{
    unsigned long v = 0;
    int minus = 0;
    while (*s == ' ' || *s == '\t' || *s == '\n') s++;
    if (*s == '-') { minus = 1; s++; } else if (*s == '+') s++;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    else if (base == 0 && s[0] == '0') base = 8;
    else if (base == 0) base = 10;
    for (;; s++) {
        long c = *s, x;
        if (c >= '0' && c <= '9') x = c - '0';
        else if (c >= 'a' && c <= 'z') x = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') x = c - 'A' + 10;
        else break;
        if (x >= base) break;
        v = v * (unsigned long)base + (unsigned long)x;
    }
    if (minus) v = 0 - v;
    if (end) *end = s;
    *d = (long long)v;
}
