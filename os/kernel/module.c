/* module.c - loadable kernel modules (docs/OS.md "Modules").
 *
 * Linking is done in user space, as Linux 2.4 did: insmod asks for
 * memory (modalloc), links the module's object there with
 * `tld -r -b BASE -K /boot/kernel.map` (the kernel's own symbols), and
 * hands the image over (modload). The kernel copies it in and calls the
 * module's mod_init; rmmod calls its mod_exit and frees the memory.
 * A module is code in frames of its own, at the kernel address modalloc
 * gave (physical on trivm; on riscv64 the kernel's mapping of RAM is
 * executable).
 */
#include "kernel.h"

#define NMOD 16

struct kmod {
    char name[16];
    long base, frames, fini;
    int state;                          /* 0 free, 1 memory given out, 2 loaded */
};
static struct kmod mods[NMOD];

struct modreq { long base, image, len, name, init, fini; };   /* lib/arch/trivm/sys.tas, insmod */

/* modalloc(trytes): memory for a module, the kernel address it runs at */
long sys_modalloc(long n)
{
    if (cur->uid != 0 || jailed()) return -EPERM;
    if (n <= 0 || n > 1000 * PAGE) return -EINVAL;
    for (int i = 0; i < NMOD; i++) {
        if (mods[i].state) continue;
        long frames = (n + PAGE - 1) / PAGE, base = (long)frames_alloc((int)frames);
        if (!base) return -ENOMEM;
        mods[i].base = base;
        mods[i].frames = frames;
        mods[i].state = 1;
        return base;
    }
    return -ENOMEM;
}

static void release(struct kmod *m)
{
    for (long k = 0; k < m->frames; k++) frame_unref(V2P((char *)m->base) / PAGE + k);
    m->state = 0;
    m->name[0] = 0;
}

/* modload(&req): copy the linked image in and run mod_init */
long sys_modload(long va)
{
    struct modreq r;
    struct kmod *m = 0;
    if (cur->uid != 0 || jailed()) return -EPERM;
    if (copyin(cur, (char *)&r, va, sizeof r) < 0) return -EFAULT;
    for (int i = 0; i < NMOD; i++)
        if (mods[i].state == 1 && mods[i].base == r.base) m = &mods[i];
    if (!m) return -EINVAL;
    if (r.len < 0 || r.len > m->frames * PAGE || r.init < r.base || r.init >= r.base + r.len ||
        (r.fini && (r.fini < r.base || r.fini >= r.base + r.len))) { release(m); return -EINVAL; }
    if (copyinstr(cur, m->name, r.name, sizeof m->name) < 0 ||
        copyin(cur, (char *)r.base, r.image, r.len) < 0) { release(m); return -EFAULT; }
    for (int i = 0; i < NMOD; i++)
        if (&mods[i] != m && mods[i].state == 2 && !kstrcmp(mods[i].name, m->name)) {
            release(m);
            return -EEXIST;
        }
    arch_sync_icache();
    long (*init)(void) = (long (*)(void))r.init;
    net_config();
    long rc = init();
    net_leave();
    if (rc < 0) { release(m); return rc; }
    m->fini = r.fini;
    m->state = 2;
    kprintf("module %s loaded at %ld\n", m->name, m->base);
    return 0;
}

/* modunload(name): mod_exit, then free its memory */
long sys_modunload(long va)
{
    char name[16];
    if (cur->uid != 0 || jailed()) return -EPERM;
    if (copyinstr(cur, name, va, sizeof name) < 0) return -EFAULT;
    for (int i = 0; i < NMOD; i++) {
        struct kmod *m = &mods[i];
        if (m->state != 2 || kstrcmp(m->name, name)) continue;
        if (m->fini) {                  /* mod_exit may refuse: still in use */
            long (*fini)(void) = (long (*)(void))m->fini;
            net_config();
            long rc = fini();
            net_leave();
            if (rc < 0) return rc;
        }
        kprintf("module %s unloaded\n", m->name);
        release(m);
        return 0;
    }
    return -ENOENT;
}

/* /proc/modules: "name size_trytes base" per loaded module */
int module_info(int i, char *name, long *size, long *base)
{
    if (i < 0 || i >= NMOD || mods[i].state != 2) return 0;
    safestrcpy(name, mods[i].name, 16);
    *size = mods[i].frames * PAGE;
    *base = mods[i].base;
    return 1;
}

/* ---- for modules: hooks into the core ---- */

static void (*irq_handlers[IRQ_MAX])(void);

/* Register under the BKL. Handlers run with IRQs off. */
int irq_register(int n, void (*fn)(void))
{
    if (n <= IRQ_IPI || n >= IRQ_MAX) return -EINVAL;
    if (fn && irq_handlers[n]) return -EBUSY;
    irq_handlers[n] = fn;
    return 0;
}

int net_port[NCPU];                  /* PLIC port + 1, zero for shared IRQs */

int irq_dispatch(int n)
{
    if (n == IRQ_NET) {
        net_read();
        void (*fn)(void) = irq_handlers[n];
        if (!fn) { net_unlock(); return 0; }
        struct unlocked u;
        net_begin_batch(&u);
        fn();
        net_end_batch(&u);
        return 1;
    }
    if (n > 0 && n < IRQ_MAX && irq_handlers[n]) { irq_handlers[n](); return 1; }
    return 0;
}
