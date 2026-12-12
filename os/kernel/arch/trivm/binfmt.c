/* binfmt.c - trivm's executables (docs/ARCH.md step B7; the format is
 * docs/TOOLCHAIN.md's TRX). exec.c handles #! scripts, the arguments,
 * the stack and the switch to the new image; this file puts a program's
 * text and data into the new address space.
 *
 * TRX header (8 words): magic (3^14), entry, text base, text words,
 * data base, data words, bss words, raw flag. Text pages are mapped
 * read-only. */
#include "../../kernel.h"

#ifdef __trivm__

#define TRX_HDR (8 * WORD)                /* a TRX file's header: 8 words */
#define TRX_MAGIC 4782969L                /* 3^14 */

static long pageup(long a) { return (a + PAGE - 1) / PAGE * PAGE; }

/* load n trytes of file data at file offset off into user memory va */
static int load_seg(struct proc *p, struct inode *ip, long va, long off, long n)
{
    while (n > 0) {
        long pa = va2pa(p, va, 0);
        if (pa < 0) return -1;
        long k = PAGE - va % PAGE;
        if (k > n) k = n;
        if (readi(ip, 0, (long)P2V(pa), off, k) != k) return -1;
        va += k;
        off += k;
        n -= k;
    }
    return 0;
}

/* load the program in ip into p's empty address space (p->tg->pt; its
 * stack is exec's): sets p->tg->brk past the data and bss and *entry.
 * 0, -ENOEXEC (not a TRX the kernel can run) or -ENOMEM; what it
 * mapped stays for the caller's uvm_free. */
int binfmt_load(struct proc *p, struct inode *ip, long *entry)
{
    long h[8];
    if (readi(ip, 0, (long)h, 0, TRX_HDR) != TRX_HDR || h[0] != TRX_MAGIC || h[7] != 0 ||
        h[2] != UTEXT || h[3] < 0 || h[5] < 0 || h[6] < 0 || h[4] % PAGE != 0 ||
        h[4] < UTEXT + h[3] * WORD || h[4] + (h[5] + h[6]) * WORD > USTACK_TOP / 2 ||
        TRX_HDR + (h[3] + h[5]) * WORD > ip->size)
        return -ENOEXEC;
    long tend = UTEXT + h[3] * WORD, dend = h[4] + (h[5] + h[6]) * WORD;
    p->tg->brk = pageup(dend);
    if (uvm_map_zero(p, UTEXT, tend) < 0 || uvm_map_zero(p, h[4], dend) < 0 ||
        load_seg(p, ip, UTEXT, TRX_HDR, h[3] * WORD) < 0 ||
        load_seg(p, ip, h[4], TRX_HDR + h[3] * WORD, h[5] * WORD) < 0)
        return -ENOMEM;
    for (long pg = UTEXT / PAGE; pg * PAGE < tend; pg++)      /* text read-only */
        pmap_enter(p->tg->pt, pg, pmap_lookup(p->tg->pt, pg, 0), PROT_R);
    p->tg->text_lo = UTEXT / PAGE * PAGE;
    p->tg->text_hi = pageup(tend);
    *entry = h[1];
    return 0;
}

#endif
