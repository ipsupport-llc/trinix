/* kzip -o OUT STUB KERNEL - a compressed riscv64 kernel for a disk's
 * kernel slots (docs/OS.md "Boot").
 *
 * KERNEL is the linked kernel (an ELF64 at its link address, with
 * symbols); STUB is os/boot/riscv64/kzstub.tas linked at its own
 * address (Makefile.inc: above the kernel's end, below the firmware).
 * OUT is an ELF64 with one PT_LOAD segment at the stub's address: the
 * stub's code, then at its symbol kz_payload a header and the kernel's
 * loaded bytes (its PT_LOAD segments from the lowest address to the end
 * of the last one's file data, gaps zero) compressed in the LZ4 block
 * format. The entry is the stub's: it decompresses to the kernel's link
 * address, zeroes up to the end of its .bss and jumps to the kernel's
 * entry with the registers the firmware set. The kernel's version line
 * (its build id after "C compiler) #") is copied into the header
 * uncompressed, so tfs, kinstall and the firmware still find the build
 * id in the slot. kzip decompresses what it made and compares before it
 * writes OUT.
 *
 * One file, plain C: built for the host (out/kzip) and by trc for
 * trinix (/bin/kzip, /usr/src/Makefile's kernel), with the same output
 * on both. Header (little-endian, at kz_payload, 8-byte aligned):
 *   0 magic "KZ01"   4 0   8 destination   16 kernel entry
 *   24 bytes out      32 end of the zeroed area   40 bytes in
 *   48 offset of the compressed data from the header
 *   56 the version line, 0-ended, padded to 8 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAGIC 0x31305a4bUL               /* "KZ01" */
#define HASH_BITS 16
#define MIN_MATCH 4
#define MAX_OFFSET 65535

static void die(const char *msg, const char *arg)
{
    fprintf(stderr, "kzip: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : "");
    exit(1);
}

static unsigned char *slurp(const char *path, long *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) die("cannot open", path);
    long cap = 1 << 20, n = 0;
    unsigned char *b = malloc(cap);
    long k;
    while (b && (k = (long)fread(b + n, 1, cap - n, f)) > 0) {
        n += k;
        if (n == cap) { cap *= 2; b = realloc(b, cap); }
    }
    fclose(f);
    if (!b) die("out of memory", 0);
    *size = n;
    return b;
}

static unsigned long get(const unsigned char *p, int n)
{
    unsigned long v = 0;
    for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

static void put(unsigned char *p, unsigned long v, int n)
{
    for (int i = 0; i < n; i++) { p[i] = (unsigned char)(v & 255); v >>= 8; }
}

struct elf {
    unsigned char *b;
    long size;
    unsigned long entry, lo, file_end, mem_end;
};

/* an ELF64 riscv64 executable's span of PT_LOAD segments */
static void elf_read(struct elf *e, const char *path)
{
    e->b = slurp(path, &e->size);
    unsigned char *b = e->b;
    if (e->size < 64 || b[0] != 127 || b[1] != 'E' || b[2] != 'L' || b[3] != 'F' || b[4] != 2 || b[5] != 1 ||
        get(b + 16, 2) != 2 || get(b + 18, 2) != 243) die("not a riscv64 ELF64 executable", path);
    e->entry = get(b + 24, 8);
    unsigned long phoff = get(b + 32, 8), phsz = get(b + 54, 2), phn = get(b + 56, 2);
    int any = 0;
    for (unsigned long i = 0; i < phn; i++) {
        unsigned char *p = b + phoff + i * phsz;
        if (phoff + (i + 1) * phsz > (unsigned long)e->size) die("program headers past the end", path);
        if (get(p, 4) != 1) continue;
        unsigned long off = get(p + 8, 8), pa = get(p + 24, 8), fsz = get(p + 32, 8), msz = get(p + 40, 8);
        if (fsz > msz || off + fsz > (unsigned long)e->size) die("a segment past the end of the file", path);
        if (!msz) continue;
        if (!any || pa < e->lo) e->lo = pa;
        if (!any || pa + fsz > e->file_end) e->file_end = pa + fsz;
        if (!any || pa + msz > e->mem_end) e->mem_end = pa + msz;
        any = 1;
    }
    if (!any) die("no loadable segment", path);
}

/* the loaded bytes of e from lo to file_end, gaps zero */
static unsigned char *elf_image(struct elf *e)
{
    unsigned long n = e->file_end - e->lo;
    unsigned char *img = calloc(n ? n : 1, 1);
    unsigned long phoff = get(e->b + 32, 8), phsz = get(e->b + 54, 2), phn = get(e->b + 56, 2);
    if (!img) die("out of memory", 0);
    for (unsigned long i = 0; i < phn; i++) {
        unsigned char *p = e->b + phoff + i * phsz;
        if (get(p, 4) != 1 || !get(p + 40, 8)) continue;
        unsigned long off = get(p + 8, 8), pa = get(p + 24, 8), fsz = get(p + 32, 8);
        memcpy(img + (pa - e->lo), e->b + off, fsz);
    }
    return img;
}

/* the value of symbol name in e's .symtab, or 0 */
static unsigned long elf_symbol(struct elf *e, const char *name)
{
    unsigned char *b = e->b;
    unsigned long shoff = get(b + 40, 8), shsz = get(b + 58, 2), shn = get(b + 60, 2);
    for (unsigned long i = 0; i < shn; i++) {
        unsigned char *s = b + shoff + i * shsz;
        if (get(s + 4, 4) != 2) continue;                       /* SHT_SYMTAB */
        unsigned long off = get(s + 24, 8), size = get(s + 32, 8), link = get(s + 40, 4);
        unsigned char *str = b + get(b + shoff + link * shsz + 24, 8);
        for (unsigned long k = 0; k + 24 <= size; k += 24) {
            unsigned char *y = b + off + k;
            if (!strcmp((char *)str + get(y, 4), name)) return get(y + 8, 8);
        }
    }
    return 0;
}

/* ---- LZ4 block format ---- */

static unsigned char *out;
static long olen, ocap;

static void emit(int c)
{
    if (olen == ocap) {
        ocap = ocap ? 2 * ocap : 1 << 16;
        out = realloc(out, ocap);
        if (!out) die("out of memory", 0);
    }
    out[olen++] = (unsigned char)c;
}

static void emit_len(long n)                 /* the bytes after a nibble of 15 */
{
    while (n >= 255) { emit(255); n -= 255; }
    emit((int)n);
}

static void sequence(const unsigned char *lit, long nlit, long offset, long mlen)
{
    long m = mlen ? mlen - MIN_MATCH : 0;
    emit((int)((nlit < 15 ? nlit : 15) << 4 | (mlen ? (m < 15 ? m : 15) : 0)));
    if (nlit >= 15) emit_len(nlit - 15);
    for (long i = 0; i < nlit; i++) emit(lit[i]);
    if (!mlen) return;
    emit((int)(offset & 255));
    emit((int)(offset >> 8));
    if (m >= 15) emit_len(m - 15);
}

static unsigned long hash4(const unsigned char *p)
{
    unsigned long v = get(p, 4);
    return (v * 2654435761UL) >> (32 - HASH_BITS) & ((1UL << HASH_BITS) - 1);
}

/* greedy: the last match starts 12 bytes before the end at the latest
 * and ends 5 before it, as the format's decoders expect */
static void compress(const unsigned char *in, long n)
{
    static long table[1 << HASH_BITS];          /* a position + 1, 0: none */
    memset(table, 0, sizeof table);
    long anchor = 0, i = 0;
    while (i + 12 <= n) {
        unsigned long h = hash4(in + i);
        long cand = table[h] - 1;
        table[h] = i + 1;
        if (cand < 0 || i - cand > MAX_OFFSET || memcmp(in + cand, in + i, MIN_MATCH)) { i++; continue; }
        long len = MIN_MATCH;
        while (i + len < n - 5 && in[cand + len] == in[i + len]) len++;
        sequence(in + anchor, i - anchor, i - cand, len);
        for (long k = i + 1; k < i + len && k + 4 <= n; k++) table[hash4(in + k)] = k + 1;
        i += len;
        anchor = i;
    }
    sequence(in + anchor, n - anchor, 0, 0);
}

/* the stub's decoder, in C: the check before OUT is written */
static int decompress(const unsigned char *in, long n, unsigned char *dst, long want)
{
    long i = 0, o = 0;
    while (i < n) {
        int t = in[i++];
        long lit = t >> 4;
        if (lit == 15) { int c; do { if (i >= n) return -1; c = in[i++]; lit += c; } while (c == 255); }
        if (i + lit > n || o + lit > want) return -1;
        memcpy(dst + o, in + i, lit);
        i += lit;
        o += lit;
        if (i >= n) break;
        if (i + 2 > n) return -1;
        long off = in[i] | in[i + 1] << 8, len = (t & 15);
        i += 2;
        if (len == 15) { int c; do { if (i >= n) return -1; c = in[i++]; len += c; } while (c == 255); }
        len += MIN_MATCH;
        if (off == 0 || off > o || o + len > want) return -1;
        for (long k = 0; k < len; k++, o++) dst[o] = dst[o - off];
    }
    return o == want ? 0 : -1;
}

/* the kernel's version line, from "trinix version" to the newline */
static long version_line(const unsigned char *img, long n, char *line, long max)
{
    static const char key[] = "C compiler) #";
    long kl = (long)strlen(key);
    for (long i = 0; i + kl <= n; i++) {
        if (memcmp(img + i, key, kl)) continue;
        long s = i;
        while (s > 0 && i - s < max / 2 && img[s - 1] >= ' ' && img[s - 1] < 127) s--;
        long e = i;
        while (e < n && e - s < max - 1 && img[e] >= ' ' && img[e] < 127) e++;
        memcpy(line, img + s, e - s);
        line[e - s] = 0;
        return e - s;
    }
    line[0] = 0;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 5 || strcmp(argv[1], "-o")) die("usage: kzip -o OUT STUB KERNEL", 0);
    struct elf stub, kern;
    elf_read(&stub, argv[3]);
    elf_read(&kern, argv[4]);
    unsigned long payload = elf_symbol(&stub, "kz_payload");
    if (!payload || payload % 8 || payload < stub.file_end || payload - stub.lo > 65536)
        die("the stub has no kz_payload after its code", argv[3]);
    unsigned char *img = elf_image(&kern);
    long n = (long)(kern.file_end - kern.lo);
    if (kern.entry < kern.lo || kern.entry + 8 > kern.file_end || get(img + (kern.entry - kern.lo) + 4, 4) != 1396853075UL)
        die("the kernel does not start in S mode (no KERNEL_SMODE at its entry)", argv[4]);

    char line[256];
    long ll = version_line(img, n, line, sizeof line);
    long hdr = 56 + (ll + 1 + 7) / 8 * 8;
    compress(img, n);
    unsigned char *check = malloc(n ? n : 1);
    if (!check || decompress(out, olen, check, n) || memcmp(check, img, n))
        die("the compressed kernel does not decompress to the same bytes", 0);

    unsigned long base = stub.lo, code = payload - base, total = code + hdr + olen;
    if (base < kern.mem_end && base + total > kern.lo)
        die("the stub overlaps the decompressed kernel and its .bss (link the stub higher)", 0);
    unsigned long phoff = 64, dataoff = 128;
    long fsize = (long)(dataoff + total);
    unsigned char *f = calloc(fsize, 1);
    if (!f) die("out of memory", 0);
    memcpy(f, kern.b, 16);                                    /* e_ident */
    put(f + 16, 2, 2); put(f + 18, 243, 2); put(f + 20, 1, 4);
    put(f + 24, stub.entry, 8); put(f + 32, phoff, 8); put(f + 40, 0, 8);
    put(f + 48, get(kern.b + 48, 4), 4);                      /* e_flags: the kernel's ABI */
    put(f + 52, 64, 2); put(f + 54, 56, 2); put(f + 56, 1, 2); put(f + 58, 64, 2);
    unsigned char *p = f + phoff;
    put(p, 1, 4); put(p + 4, 7, 4); put(p + 8, dataoff, 8); put(p + 16, base, 8); put(p + 24, base, 8);
    put(p + 32, total, 8); put(p + 40, total, 8); put(p + 48, 8, 8);
    unsigned char *s = elf_image(&stub);
    memcpy(f + dataoff, s, stub.file_end - stub.lo);
    unsigned char *h = f + dataoff + code;
    put(h, MAGIC, 4); put(h + 8, kern.lo, 8); put(h + 16, kern.entry, 8); put(h + 24, (unsigned long)n, 8);
    put(h + 32, kern.mem_end, 8); put(h + 40, (unsigned long)olen, 8); put(h + 48, (unsigned long)hdr, 8);
    memcpy(h + 56, line, ll);
    memcpy(h + hdr, out, olen);

    FILE *o = fopen(argv[2], "wb");
    if (!o || (long)fwrite(f, 1, fsize, o) != fsize || fclose(o)) die("cannot write", argv[2]);
    printf("kzip: %ld bytes of kernel in %ld (%ld%%), %ld bytes with the stub\n", n, olen,
           n ? olen * 100 / n : 0, fsize);
    return 0;
}
