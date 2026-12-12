/* binfmt.c - riscv64's executables: static ELF64 files as tld writes
 * them (docs/TOOLCHAIN-RV64.md §3.8: ET_EXEC, EM_RISCV, PT_LOAD
 * segments, text at UTEXT). exec.c handles #! scripts, the arguments,
 * the stack and the switch to the new image; this file puts a program's
 * segments into the new address space. A segment without PF_W is
 * mapped read-only (shared by fork). */
#include "../../kernel.h"

#ifdef __riscv

struct ehdr {
    unsigned char ident[16];
    unsigned short type, machine;
    unsigned int version;
    long entry, phoff, shoff;
    unsigned int flags;
    unsigned short ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};

struct phdr {
    unsigned int type, flags;
    long offset, vaddr, paddr, filesz, memsz, align;
};

#define PT_LOAD 1
#define PF_W    2

static long pageup(long a) { return (a + PAGE - 1) / PAGE * PAGE; }

/* load n bytes of file data at file offset off into user memory va */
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

/* load the program in ip into p's empty address space: sets p->tg->brk
 * past the highest segment and *entry. 0, -ENOEXEC or -ENOMEM; what it
 * mapped stays for the caller's uvm_free. */
int binfmt_load(struct proc *p, struct inode *ip, long *entry)
{
    struct ehdr h;
    struct phdr ph;
    long top = 0;
    if (readi(ip, 0, (long)&h, 0, sizeof h) != (long)sizeof h ||
        h.ident[0] != 127 || h.ident[1] != 'E' || h.ident[2] != 'L' || h.ident[3] != 'F' ||
        h.ident[4] != 2 || h.ident[5] != 1 || h.type != 2 || h.machine != 243 ||
        h.phentsize != sizeof ph || h.phnum < 1 || h.phnum > 16)
        return -ENOEXEC;
    for (int i = 0; i < h.phnum; i++) {
        if (readi(ip, 0, (long)&ph, h.phoff + i * (long)sizeof ph, sizeof ph) != (long)sizeof ph) return -ENOEXEC;
        if (ph.type != PT_LOAD) continue;
        if (ph.vaddr < UTEXT || ph.filesz < 0 || ph.filesz > ph.memsz || ph.memsz > USTACK_TOP / 2 ||
            ph.vaddr + ph.memsz > USTACK_TOP / 2 || ph.offset < 0 || ph.offset + ph.filesz > ip->size)
            return -ENOEXEC;
        if (uvm_map_zero(p, ph.vaddr, ph.vaddr + ph.memsz) < 0 ||
            load_seg(p, ip, ph.vaddr, ph.offset, ph.filesz) < 0)
            return -ENOMEM;
        if (!(ph.flags & PF_W)) {                       /* text: read-only */
            for (long pg = ph.vaddr / PAGE; pg * PAGE < ph.vaddr + ph.memsz; pg++)
                pmap_enter(p->tg->pt, pg, pmap_lookup(p->tg->pt, pg, 0), PROT_R);
            long lo = ph.vaddr / PAGE * PAGE, hi = pageup(ph.vaddr + ph.memsz);
            if (!p->tg->text_hi || lo < p->tg->text_lo) p->tg->text_lo = lo;
            if (hi > p->tg->text_hi) p->tg->text_hi = hi;
        }
        if (ph.vaddr + ph.memsz > top) top = ph.vaddr + ph.memsz;
    }
    if (!top) return -ENOEXEC;
    p->tg->brk = pageup(top);
    *entry = h.entry;
    return 0;
}

#endif
