/* exec.c - run a program in a fresh address space: #! scripts, the
 * arguments and environment (copied out of the old image before it is
 * freed), the stack, the switch to the new image. The executable format
 * is the machine's (arch/trivm/binfmt.c: TRX).
 */
#include "kernel.h"

/* argument and environment strings (ARG_MAX, <limits.h>: the same
 * numbers) and how many of each: a shell's `rm *` in a big directory */
#ifdef __trivm__
#define ARGBUF 177147               /* trytes: 3^11 */
#else
#define ARGBUF 262144               /* bytes: 256 KiB */
#endif
#define MAXARGS (ARGBUF / 16)       /* arguments: 11071 on trivm, 16384 */
#define MAXENV 1024

/* argument and environment strings, collected from the old image: in
 * frames of their own for each exec, since the new image is loaded
 * with the kernel lock let go (another hart may exec meanwhile) */
struct xargs {
    char args[ARGBUF];
    long argoff[MAXARGS + 8], envoff[MAXENV];
    long av[MAXARGS + 9], ev[MAXENV + 1];         /* the new image's argv and envp, built here */
    int argc, envc;
    long used;
};
#define XPAGES ((sizeof(struct xargs) + PAGE - 1) / PAGE)

static int collect(struct xargs *x, long vec, long *offs, int *count, int max)
{
    if (!vec) return 0;
    for (;;) {
        long ptr;
        if (fetchword(cur, vec + *count * WORD, &ptr) < 0) return -EFAULT;
        if (!ptr) return 0;
        if (*count >= max) return -E2BIG;
        int r = copyinstr(cur, x->args + x->used, ptr, ARGBUF - x->used);
        if (r == -1) return -EFAULT;
        if (r == -2) return -E2BIG;
        offs[(*count)++] = x->used;
        x->used += kstrlen(x->args + x->used) + 1;
    }
}

static int add_arg(struct xargs *x, char *s, int at)
{
    long n = kstrlen(s) + 1;
    if (x->used + n > ARGBUF || x->argc >= MAXARGS + 8) return -E2BIG;
    kmemcpy(x->args + x->used, s, n);
    for (int i = x->argc; i > at; i--) x->argoff[i] = x->argoff[i - 1];
    x->argoff[at] = x->used;
    x->argc++;
    x->used += n;
    return 0;
}

static int load(struct xargs *x, char *path, int depth);
static int load_image(struct xargs *x, char *path, struct inode *ip, long setuid, long setgid);

int do_exec(char *path, long argv_va, long envp_va)
{
    int r;
    struct xargs *x = (struct xargs *)frames_alloc((int)XPAGES);
    if (!x) return -ENOMEM;
    if ((r = collect(x, argv_va, x->argoff, &x->argc, MAXARGS)) >= 0 &&
        (r = collect(x, envp_va, x->envoff, &x->envc, MAXENV)) >= 0 &&
        (x->argc > 0 || (r = add_arg(x, path, 0)) >= 0))
        UNLOCK_OK(r = load(x, path, 0));
    for (long k = 0; k < (long)XPAGES; k++) frame_unref(V2P(x) / PAGE + k);
    return r;
}

static int load(struct xargs *x, char *path, int depth)
{
    struct inode *ip = namei(path);
    if (!ip) return -namei_err;
    if (ip->type != T_FILE || !permitted(ip, 1)) { iput(ip); return -EACCES; }
    long setuid = ip->mode / 2048 % 2 ? ip->uid : -1;    /* 04000 */
    long setgid = ip->mode / 1024 % 2 ? ip->gid : -1;    /* 02000 */

    /* #!interpreter [arg]: run it with the script path as an argument */
    char head[130];
    long hn = readi(ip, 0, (long)head, 0, 129);
    if (hn >= 2 && head[0] == '#' && head[1] == '!') {
        iput(ip);
        if (depth > 2) return -ELOOP;
        head[hn] = 0;
        char *p = head + 2, *interp, *opt = 0;
        while (*p == ' ') p++;
        interp = p;
        while (*p && *p != ' ' && *p != '\n') p++;
        if (*p == ' ') {
            *p++ = 0;
            while (*p == ' ') p++;
            if (*p && *p != '\n') { opt = p; while (*p && *p != '\n') p++; }
        }
        *p = 0;
        char ipath[MAXPATH], spath[MAXPATH];
        safestrcpy(ipath, interp, MAXPATH);
        safestrcpy(spath, path, MAXPATH);
        int r = 0;
        for (int i = 0; i + 1 < x->argc; i++) x->argoff[i] = x->argoff[i + 1];
        x->argc--;
        if ((r = add_arg(x, spath, 0)) < 0) return r;
        if (opt && (r = add_arg(x, opt, 0)) < 0) return r;
        if ((r = add_arg(x, ipath, 0)) < 0) return r;
        return load(x, ipath, depth + 1);
    }
    return load_image(x, path, ip, setuid, setgid);
}

/* the image of ip, and the switch to it. A function of its own: its big
 * locals (a scratch proc and tgroup, argv and envp) take the kernel
 * stack once, not once per #! level of load()'s recursion */
static int load_image(struct xargs *x, char *path, struct inode *ip, long setuid, long setgid)
{
    /* 3. build the new image in a scratch process slot's page table */
    struct proc tmp;
    struct tgroup tmg;
    kmemset((char *)&tmp, 0, sizeof tmp);
    kmemset((char *)&tmg, 0, sizeof tmg);
    tmp.tg = &tmg;
    tmg.pt = pmap_create();
    if (!tmg.pt) { iput(ip); return -ENOMEM; }
    /* the stack's first pages: the strings, the two arrays, argc and
     * the three words above it, and two pages for the program to start in */
    long need = x->used + (x->argc + x->envc + 6) * WORD + 2 * PAGE;
    tmg.stack_lo = USTACK_TOP - (need + PAGE - 1) / PAGE * PAGE;
    long entry;
    int r = binfmt_load(&tmp, ip, &entry);        /* arch/<machine>/binfmt.c */
    iput(ip);
    if (r == 0 && uvm_map_zero(&tmp, tmg.stack_lo, USTACK_TOP) < 0) r = -ENOMEM;
    if (r < 0) {
        uvm_free(&tmp);
        return r;
    }

    /* 4. stack: strings, argv[], envp[], then argc, argv, envp */
    long sp = USTACK_TOP - (x->used + (WORD - 1)) / WORD * WORD - WORD;
    long strbase = sp;
    long *av = x->av, *ev = x->ev;
    if (copyout(&tmp, strbase, x->args, x->used) < 0) { uvm_free(&tmp); return -ENOMEM; }
    for (int i = 0; i < x->argc; i++) av[i] = strbase + x->argoff[i];
    av[x->argc] = 0;
    for (int i = 0; i < x->envc; i++) ev[i] = strbase + x->envoff[i];
    ev[x->envc] = 0;
    sp = sp - (x->envc + 1) * WORD;
    long evbase = sp;
    copyout(&tmp, evbase, (char *)ev, (x->envc + 1) * WORD);
    sp = sp - (x->argc + 1) * WORD;
    long avbase = sp;
    copyout(&tmp, avbase, (char *)av, (x->argc + 1) * WORD);
    long top[3];
    top[0] = x->argc;
    top[1] = avbase;
    top[2] = evbase;
    sp = sp - 3 * WORD;
    copyout(&tmp, sp, (char *)top, 3 * WORD);

    /* 5. commit */
    uvm_free(cur);
    mm_free(cur->tg);                             /* the old image's mappings */
    cur->tg->pt = tmg.pt;
    cur->tg->heap_lo = tmg.brk;
    cur->tg->brk = tmg.brk;
    cur->tg->stack_lo = tmg.stack_lo;
    cur->tg->text_lo = tmg.text_lo;               /* the text: never copy-on-write (mem.c cow_page) */
    cur->tg->text_hi = tmg.text_hi;
    arch_exec_frame(cur, entry, sp);
    char *last = path;
    for (char *s = path; *s; s++) if (*s == '/' && s[1]) last = s + 1;
    safestrcpy(cur->name, last, 16);
    if (path[0] == '/') safestrcpy(cur->exe, path, MAXPATH);
    else {                                        /* relative: make it absolute */
        long n = kstrlen(cur->tg->cwdpath);
        safestrcpy(cur->exe, cur->tg->cwdpath, MAXPATH);
        if (n > 0 && cur->exe[n - 1] != '/' && n < MAXPATH - 1) cur->exe[n++] = '/';
        safestrcpy(cur->exe + n, path, MAXPATH - n);
    }
    sig_exec_reset(cur);
    cur->ctid = 0;                                /* a thread's join word is in the old image */
    cur->cancel = 0;                              /* a new program: enabled, nothing asked (POSIX) */
    if (setuid >= 0) cur->uid = (int)setuid;
    if (setgid >= 0) cur->gid = (int)setgid;
    cur->suid = cur->uid;                         /* the saved ids, as POSIX */
    cur->sgid = cur->gid;
    fd_exec(cur->tg);
    long cl = 0;                                  /* /proc/<pid>/cmdline */
    for (int i = 0; i < x->argc && cl < 126; i++) {
        char *a = x->args + x->argoff[i];
        if (i) cur->cmdline[cl++] = ' ';
        while (*a && cl < 126) cur->cmdline[cl++] = *a++;
    }
    cur->cmdline[cl] = 0;
    arch_pt_load(cur->tg->pt);
    return 0;
}
