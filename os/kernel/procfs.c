/* procfs.c - /proc: process and system information made up on demand.
 *
 * /proc is an ordinary directory on disk; lookups and reads inside it
 * are answered here. Its entries are virtual inodes (numbers from
 * PROC_INO) that never touch the disk:
 *   /proc/{cpuinfo,meminfo,loadavg,stat,interrupts,uptime,version,
 *          mounts,partitions,filesystems,devices,self,bootinfo}
 *   /proc/<pid>/{status,stat,cmdline,cwd,limits,fd/<n>}
 *   /proc/sys/...: the sysctls (sysctl.c)
 * A virtual inode is PROC_INO + pid * VSTRIDE + kind; kinds from K_FD
 * on are the descriptors (K_FD + fd), up to NR_OPEN_CAP of them.
 */
#include "kernel.h"
#include "version.h"

long proc_root_ino;

#define K_MEMINFO 1
#define K_UPTIME  2
#define K_CPUINFO 3
#define K_MOUNTS  4
#define K_VERSION 5
#define K_SELF    6
#define K_PIDDIR  8
#define K_STATUS  9
#define K_CMDLINE 10
#define K_FDDIR   11
#define K_CWD     12
#define K_LOADAVG 14
#define K_STAT    15
#define K_INTR    16
#define K_PARTS   17
#define K_FSYS    18
#define K_DEVICES 19
#define K_KMSG    20
#define K_SYS     21             /* /proc/sys */
#define K_LIMITS  22             /* /proc/<pid>/limits */
#define K_PSTAT   23             /* /proc/<pid>/stat, Linux's leading layout */
#define K_MODULES 7
#define K_BOOTINFO 29
#define K_BUS     30             /* /proc/bus */
#define K_BUSPCI  31             /* /proc/bus/pci */
#define K_BUSUSB  32             /* /proc/bus/usb */
#define K_VT      33             /* /proc/vt: the text the screen shows (vt.c) */
#define K_SYSD    40             /* /proc/sys/<dir>: + index into sysdirs (sysctl.c) */
#define K_SCTL    100            /* a sysctl: + index into sysctls */
#define K_FD      729            /* /proc/<pid>/fd/<n>: + n */
#define VSTRIDE   177147         /* 3^11 kinds a pid: K_FD + NR_OPEN_CAP fit */

#ifndef arch_cpuinfo_per_hart
#define arch_cpuinfo_per_hart() 0
#define arch_cpuinfo_hart(h) ((void)(h))
#endif
#ifndef arch_instret_available
#define arch_instret_available() 1
#define arch_uinstret_available() 1
#endif
#ifndef arch_bus_pci
#define arch_bus_pci()
#define arch_bus_usb()
#endif

static char *sysfiles[] = { "cpuinfo", "meminfo", "loadavg", "stat", "interrupts", "uptime",
    "version", "mounts", "partitions", "filesystems", "devices", "kmsg", "sys", "self", "modules",
    "bootinfo", "bus", "vt", 0 };
static long syskinds[] = { K_CPUINFO, K_MEMINFO, K_LOADAVG, K_STAT, K_INTR, K_UPTIME,
    K_VERSION, K_MOUNTS, K_PARTS, K_FSYS, K_DEVICES, K_KMSG, K_SYS, K_SELF, K_MODULES, K_BOOTINFO, K_BUS, K_VT };

static int sys_dir(long k) { return k == K_SYS || (k >= K_SYSD && k < K_SCTL); }

/* in a jail, /proc has the jail's processes and none of the machine's
 * own (the kernel log, sysctl, the disk, devices, modules, the boot) */
static int hidden(long kind)
{
    return jailed() && (kind == K_KMSG || kind == K_SYS || kind == K_PARTS || kind == K_DEVICES ||
                        kind == K_MODULES || kind == K_BOOTINFO || kind == K_INTR ||
                        kind == K_BUS || kind == K_BUSPCI || kind == K_BUSUSB || kind == K_VT);
}

static int seen(long pid)
{
    struct proc *p = find_pid((int)pid);
    return p && jail_sees(p);
}

static long vino(long pid, long kind) { return PROC_INO + pid * VSTRIDE + kind; }
static long v_pid(long ino) { return (ino - PROC_INO) / VSTRIDE; }
static long v_kind(long ino) { return (ino - PROC_INO) % VSTRIDE; }
static long sysdir_ino(long d) { return vino(0, d < 0 ? K_SYS : K_SYSD + d); }   /* -1: /proc/sys */

struct inode *proc_root(void) { return proc_root_ino ? iget(proc_root_ino) : 0; }

/* /proc or a file the kernel makes in it: nothing changes them (no
 * mode, owner, time, name, link or size; nothing made in them) */
int is_proc(struct inode *ip)
{
    return ip && ip->dev == 0 && (ip->inum >= PROC_INO || (proc_root_ino && ip->inum == proc_root_ino) ||
                                  (dev_root_ino && ip->inum == dev_root_ino));   /* devfs.c: /dev likewise */
}

int is_proc_dir(struct inode *ip)
{
    if (ip->dev != 0) return 0;         /* a mounted file system's: a disk directory */
    if (ip->inum == proc_root_ino && proc_root_ino) return 1;
    if (devfs_dir(ip)) return 1;
    if (devfs_ino(ip->inum)) return 0;
    if (ip->inum < PROC_INO) return 0;
    long k = v_kind(ip->inum);
    return k == K_PIDDIR || k == K_FDDIR || k == K_BUS || (v_pid(ip->inum) == 0 && sys_dir(k));
}

static struct proc *pid_proc(long pid) { return find_pid((int)pid); }

/* ---- text generation ---- */

#ifdef __riscv
#define PROC_TEXT_MAX 12288        /* FDT ISA strings for all eight harts */
#else
#define PROC_TEXT_MAX 6560
#endif
static char tbuf[PROC_TEXT_MAX + 1];
static long tlen;

static void put(const char *s) { while (*s && tlen < PROC_TEXT_MAX) tbuf[tlen++] = *s++; }

static void putn(long v)
{
    char b[32];
    int i = 0, neg = v < 0;
    if (neg) v = -v;
    do { b[i++] = '0' + v % 10; v /= 10; } while (v);
    if (neg) b[i++] = '-';
    while (i > 0 && tlen < PROC_TEXT_MAX) tbuf[tlen++] = b[--i];
}

static void kv(char *k, long v) { put(k); put(":\t"); putn(v); put("\n"); }

/* v / 10^d with d decimals */
static void putfix(long v, int d)
{
    long p = 1;
    for (int i = 0; i < d; i++) p = p * 10;
    if (v < 0) { put("-"); v = -v; }
    putn(v / p);
    put(".");
    for (long q = p / 10; q > 0; q = q / 10) putn(v / q % 10);
}

static void pad(long n) { while (n-- > 0) put(" "); }


static long ndig(long v) { long n = 1; while (v >= 10 || v <= -10) { v = v / 10; n++; } return n + (v < 0); }

/* "Name:   <right-aligned number> trytes" in the style of Linux meminfo */
static void mi_n(char *k, long v)
{
    put(k);
    put(":");
    pad(16 - kstrlen(k) - 1 + 10 - ndig(v));
    putn(v);
}

static void mi(char *k, long v) { mi_n(k, v); put(" " UNIT_ABBR "\n"); }
static void mc(char *k, long v) { mi_n(k, v); put("\n"); }

static void ci(char *k, char *v) { put(k); pad(16 - kstrlen(k)); put(": "); put(v); put("\n"); }

static void cpu_mips(char *key, long mips)
{
    put(key); pad(16 - kstrlen(key)); put(": ");
    if (!arch_instret_available()) put("not available on this machine\n");
    else if (mips) { putfix(mips, 2); put(" (measured while busy)\n"); }
    else put("not measured yet (needs a busy second)\n");
}

/* for the machine's lines (arch_cpuinfo, arch_meminfo) */
void procfs_put(const char *s) { put(s); }
void procfs_putn(long v) { putn(v); }
void procfs_key(char *k) { put(k); pad(16 - kstrlen(k)); put(": "); }

/* lowercase hex, zero-padded to width when the number is shorter */
void procfs_puthex(long v, int width)
{
    char b[24];
    int i = 0;
    do {
        int d = (int)(v & 15);
        b[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v = (unsigned long)v >> 4;
    } while (v && i < (int)sizeof b);
    while (width-- > i) put("0");
    while (i > 0 && tlen < PROC_TEXT_MAX) { char c[2]; c[0] = b[--i]; c[1] = 0; put(c); }
}

static long count_state(int a, int b)
{
    long n = 0;
    for (int i = 0; i < nprocs; i++)
        if ((PROC_AT(i).state == a || PROC_AT(i).state == b) && (a != P_RUNNABLE || !proc_parked(&PROC_AT(i)))) n++;
    return n;
}

static char *states[] = { "unused", "R (runnable)", "R (running)", "S (sleeping)", "Z (zombie)", "T (stopped)" };

static void fd_target(struct proc *p, long fd)
{
    struct file *f = fd_get(p->tg, fd);
    if (!f) return;
    if (f->type == FD_PIPE) { put("pipe:["); putn((long)f->pipe % 100000); put("]"); return; }
    if (f->type == FD_SOCKET) { put("socket:["); putn((long)f->sock % 100000); put("]"); return; }
    if (f->type == FD_INODE && f->ip->type == T_DEV) {
        put(f->ip->major == DEV_CONSOLE ? "/dev/console" : f->ip->major == DEV_NULL ? "/dev/null" :
            f->ip->major == DEV_ZERO ? "/dev/zero" : f->ip->major == DEV_RANDOM ? "/dev/random" : "/dev/disk");
        return;
    }
    if (f->type == FD_INODE) { put("inode:["); putn(f->ip->inum); put("]"); return; }
    put("socket");
}

/* fill tbuf with the contents of a virtual file or the target of a
 * virtual symlink; returns 0 when the object is gone */
static int generate(long ino)
{
    long pid = v_pid(ino), k = v_kind(ino);
    tlen = 0;
    if (pid == 0 && k >= K_SCTL) {
        tlen = sysctl_value((int)(k - K_SCTL), tbuf, 6560);
        return 1;
    }
    if (pid == 0) {
        switch (k) {
        case K_MEMINFO: {
            long buffers = nbuf;
            mi("MemTotal", nframes * PAGE);
            mi("MemFree", frames_free() * PAGE);
            mi("MemUsed", (nframes - frames_free()) * PAGE);
            mi("Kernel", first_frame * PAGE);
            mi("Buffers", buffers * BWORDS * WORD);
            mi("PageSize", PAGE);
            mc("Frames", nframes);
            mc("FramesFree", frames_free());
            mc("Processes", nprocs - count_state(P_UNUSED, P_UNUSED));
            mc("BufferHits", bio_hits);     /* block reads the cache answered */
            mc("BufferMisses", bio_misses); /* block reads from the disk */
            mc("BufferWrites", bio_writes); /* block writes (write-through) */
            arch_meminfo();
            return 1;
        }
        case K_UPTIME: {
            long ms = clock_ms();
            putfix(ms / 10, 2); put(" ");
            putfix((kst.idle * TICK_MS) / 10, 2); put("\n");
            return 1;
        }
        case K_CPUINFO: {
            int per_hart = arch_cpuinfo_per_hart();
            for (int h = !per_hart; h < ncpu; h++) {
                put("processor"); pad(7); put(": "); putn(h); put("\n");
                if (per_hart) {
                    arch_cpuinfo_hart(h);
                    cpu_mips("hart MIPS", cpus[h].mips_x100);
                }
                else ci("model name", CPU_MODEL);
                put("\n");
            }
            put("harts"); pad(11); put(": "); putn(ncpu); put("\n");
            if (!per_hart) ci("processor", "0");
            arch_cpuinfo(0);                          /* mdev.c: the machine */
            cpu_mips("cpu MIPS", kst.mips_x100);
            put("bogomips"); pad(8); put(": "); putfix(kst.bogo_x100, 2); put("\n");
            procfs_key("instructions");
            if (arch_instret_available()) {
                putn(arch_instret()); put("k");
                if (arch_uinstret_available()) {
                    put(" ("); putn(arch_uinstret()); put("k user)");
                }
                put("\n");
            } else put("not available on this machine\n");
            put("timer"); pad(11); put(": "); putn(TICK_MS); put(" ms ("); putn(1000 / TICK_MS); put(" Hz)\n");
            arch_cpuinfo(1);
            return 1;
        }
        case K_MODULES: {
            char name[16];
            long size, base;
            for (int i = 0; i < 64; i++)
                if (module_info(i, name, &size, &base)) {
                    put(name); put(" "); putn(size); put(" "); putn(base); put("\n");
                }
            return 1;
        }
        case K_LOADAVG:
            putfix(kst.load[0] / 10, 2); put(" ");
            putfix(kst.load[1] / 10, 2); put(" ");
            putfix(kst.load[2] / 10, 2); put(" ");
            putn(count_state(P_RUNNABLE, P_RUNNING)); put("/");
            putn(nprocs - count_state(P_UNUSED, P_UNUSED)); put(" ");
            putn(proc_lastpid()); put("\n");
            return 1;
        case K_STAT: {
            /* in ticks: idle is the time each hart slept in smp_idle
             * (measured, not sampled: the kernel's work on interrupts
             * runs in the idle context, so the tick that lands there
             * says nothing), user the user-mode share timer_tick took
             * from the instruction counters, system the rest of the
             * time since boot */
            long now = clock_ms() / TICK_MS, tu = 0, ts = 0, ti = 0;
            long u[NCPU], sy[NCPU], id[NCPU];
            for (int h = 0; h < ncpu; h++) {
                id[h] = cpus[h].idle_ms / TICK_MS;
                u[h] = cpus[h].user_m / 1000;
                sy[h] = now - id[h] - u[h];
                if (sy[h] < 0) sy[h] = 0;
                tu += u[h]; ts += sy[h]; ti += id[h];
            }
            put("cpu  "); putn(tu); put(" 0 "); putn(ts); put(" "); putn(ti); put(" 0 0 0 0 0 0\n");
            for (int h = 0; h < ncpu; h++) {
                put("cpu"); putn(h); put(" "); putn(u[h]); put(" 0 "); putn(sy[h]); put(" ");
                putn(id[h]); put(" 0 0 0 0 0 0\n");
            }
            put("intr "); putn(kst.irq_timer + kst.irq_con); put(" "); putn(kst.irq_timer); put(" "); putn(kst.irq_con); put("\n");
            put("ctxt "); putn(kst.ctxt); put("\n");
            /* threads made runnable by an event, by how long until they ran:
             * under 1 ms, 1, 2-4, 5-9, 10-19, 20 ms and more */
            put("wakelat");
            for (int i = 0; i < 6; i++) { put(" "); putn(kst.wakelat[i]); }
            put("\n");
            put("btime "); putn(kst.boot_epoch); put("\n");
            put("processes "); putn(kst.forks); put("\n");
            put("procs_running "); putn(count_state(P_RUNNABLE, P_RUNNING)); put("\n");
            put("procs_blocked 0\n");
            put("procs_sleeping "); putn(count_state(P_SLEEPING, P_DISKWAIT)); put("\n");
            put("syscalls "); putn(kst.syscalls); put("\n");
            put("faults "); putn(kst.faults); put("\n");
            return 1;
        }
        case K_INTR: {
            put("    ");
            for (int h = 0; h < ncpu; h++) { put("       CPU"); putn(h); }
            put("\n  1:");                    /* the timer: every hart's ticks */
            for (int h = 0; h < ncpu; h++) {
                long t = ncpu == 1 ? kst.irq_timer : cpus[h].user + cpus[h].sys + cpus[h].idle_ticks;
                pad(11 - ndig(t)); putn(t);
            }
            put("  " MACHINE_NAME "-irq   timer ("); putn(TICK_MS); put(" ms)\n");
            put("  2:"); pad(11 - ndig(kst.irq_con)); putn(kst.irq_con);
            for (int h = 1; h < ncpu; h++) { pad(10); put("-"); }
            put("  " MACHINE_NAME "-irq   console input (all harts)\n");
            /* the devices' interrupts by the hart that took them, with the
             * hart kernel.irq.* sends each to (a board's PLIC) */
            long irq, cnt[NCPU];
            char *name;
            for (int i = 0; arch_irq_row(i, &irq, &name, cnt); i++) {
                if (!irq) continue;
                pad(irq < 10 ? 2 : irq < 100 ? 1 : 0); putn(irq); put(":");
                for (int h = 0; h < ncpu; h++) { pad(11 - ndig(cnt[h])); putn(cnt[h]); }
                put("  PLIC   "); put(name); put(" (kernel.irq hart "); putn(irq_hart[i]); put(")\n");
            }
#if defined(__riscv) && !defined(__trinix_archcheck__)
            char *label, *desc;
            for (int r = 0; rv_irq_diag(r, &label, &desc, cnt); r++) {
                put(label); put(":");
                for (int h = 0; h < ncpu; h++) { pad(11 - ndig(cnt[h])); putn(cnt[h]); }
                put("  "); put(desc); put("\n");
            }
#endif
            put("SYS:"); pad(11 - ndig(kst.syscalls)); putn(kst.syscalls); put("  trap        system calls\n");
            put("FLT:"); pad(11 - ndig(kst.faults)); putn(kst.faults); put("  exception   page faults and traps\n");
            return 1;
        }
        case K_MOUNTS:
            put("/dev/"); put(blkdev_root ? blkdev_root->name : "disk");
            put(root_ro ? " / tfs ro 0 0\n" : " / tfs rw 0 0\n");
            put("proc /proc proc rw 0 0\n");
            put("devfs /dev devfs rw 0 0\n");
            for (int d = 1; d < NMOUNT; d++)
                if (mounts[d].used) {
                    put("/dev/"); put(mounts[d].disk ? mounts[d].disk->name : "gone"); put(" ");
                    put(mounts[d].on); put(mounts[d].ro ? " tfs ro 0 0\n" : " tfs rw 0 0\n");
                }
            return 1;
        case K_PARTS:
            put("major minor  #blocks  name\n\n");
            put("   5        0 "); pad(11 - ndig(arch_disk_blocks())); putn(arch_disk_blocks()); put(" disk\n");
            for (int i = 0; i < NBLKDEV; i++) {         /* raw disks, #blocks in KiB as Linux counts */
                struct blkdev *b = blkdev_at(i);
                if (!b) continue;
                long kib = b->sectors / 2, minor = blkdev_minor(i);
                put("  12"); pad(9 - ndig(minor)); putn(minor);
                put(" "); pad(11 - ndig(kib)); putn(kib); put(" "); put(b->name); put("\n");
            }
            put("(a block is "); putn(BWORDS); put(" words = "); putn(BSIZE); put(" " UNITS ")\n");
            return 1;
        case K_FSYS:
            put("nodev\tproc\nnodev\tdevfs\n\ttfs\n");
            return 1;
        case K_DEVICES:
            put("Character devices:\n  1 console\n  2 null\n  3 zero\n  4 random\n 13 ttyv\n\nBlock devices:\n  5 disk\n 10 mmcblk\n 12 sd\n");
            return 1;
        case K_VERSION:
            put("trinix version " TRINIX_RELEASE " (trc, the trinix C compiler) " TRINIX_BUILD "\n");
            return 1;
        case K_KMSG: case K_VT:
            return 1;                  /* read straight from the ring, the screen */
        case K_BOOTINFO:
            tlen = bootinfo_text(tbuf, 6560);
            return 1;
        case K_BUSPCI:
            arch_bus_pci();
            return 1;
        case K_BUSUSB:
            arch_bus_usb();
            return 1;
        case K_SELF:
            putn(cur->pid);
            return 1;
        }
        return 0;
    }
    struct proc *p = pid_proc(pid);
    if (!p) return 0;
    if (k == K_STATUS) {
        put("Name:\t"); put(p->name); put("\n");
        int state = p->tg && p->tg->stopped && p->state != P_ZOMBIE ? P_STOPPED : p->state;
        put("State:\t"); put(states[state == P_DISKWAIT ? P_SLEEPING : state]); put("\n");
        kv("Pid", p->pid);
        kv("PPid", p->ppid);
        kv("PGid", p->pgid);
        kv("Uid", p->uid);
        kv("Gid", p->gid);
        long pages = uvm_pages(p);
        kv("VmPages", pages);
        kv("VmTrytes", pages * PAGE);
        kv("CpuTicks", p->cputicks);
        return 1;
    }
    if (k == K_PSTAT) {
        int state = p->tg && p->tg->stopped && p->state != P_ZOMBIE ? P_STOPPED : p->state;
        char st = state == P_RUNNABLE || state == P_RUNNING ? 'R' :
                  state == P_SLEEPING || state == P_DISKWAIT ? 'S' :
                  state == P_ZOMBIE ? 'Z' : 'T';
        long tpgid = p->ctty >= 0 ? ttys[p->ctty].fg : 0;
        char ss[2]; ss[0] = st; ss[1] = 0;
        putn(p->pid); put(" ("); put(p->name); put(") "); put(ss); put(" ");
        putn(p->ppid); put(" "); putn(p->pgid); put(" "); putn(p->sid); put(" ");
        putn(p->ctty); put(" "); putn(tpgid); put(" 0 0 0 0 0 ");
        putn(p->cputicks); put(" 0 0 0 20 0 ");
        putn(p->tg ? p->tg->nthreads : 1); put(" 0 "); putn(p->startticks); put("\n");
        return 1;
    }
    if (k == K_CMDLINE) { put(p->cmdline); put("\n"); return 1; }
    if (k == K_CWD) { if (p->tg) put(p->tg->cwdpath); return 1; }
    if (k == K_LIMITS) {                  /* as Linux's, for the limits trinix has */
        long cv[2], hv[2];
        cv[0] = p->nocore ? 0 : RLIM_INF;
        hv[0] = RLIM_INF;
        cv[1] = p->tg ? p->tg->nofile_cur : 0;
        hv[1] = p->tg ? p->tg->nofile_max : 0;
        put("Limit                     Soft Limit           Hard Limit           Units     \n");
        for (int i = 0; i < 2; i++) {
            put(i ? "Max open files            " : "Max core file size        ");
            for (int j = 0; j < 2; j++) {
                long v = j ? hv[i] : cv[i];
                if (v == RLIM_INF) { put("unlimited"); pad(12); }
                else { putn(v); pad(21 - ndig(v)); }
            }
            put(i ? "files     \n" : "bytes     \n");
        }
        return 1;
    }
    if (k >= K_FD) { fd_target(p, k - K_FD); return tlen > 0; }
    return 1;
}

/* virtual inode fields (called from iget) */
void proc_fill(struct inode *ip)
{
    if (devfs_ino(ip->inum)) { devfs_fill(ip); return; }
    long k = v_kind(ip->inum);
    long pid = v_pid(ip->inum);
    ip->type = k == K_PIDDIR || k == K_FDDIR || k == K_BUS || (pid == 0 && sys_dir(k)) ? T_DIR :
               (k == K_SELF || k == K_CWD || (k >= K_FD && pid != 0)) ? T_SYMLINK : T_FILE;
    ip->nlink = 1;
    ip->size = 0;
    ip->mtime = epoch();
    ip->mode = ip->type == T_DIR ? 0555 : ip->type == T_SYMLINK ? 0777 : 0444;
    if (pid == 0 && k >= K_SCTL && k < K_FD && sysctls[k - K_SCTL].rw) ip->mode = 0644;
    ip->uid = 0;
    ip->gid = 0;
    if (ip->type == T_SYMLINK && generate(ip->inum)) ip->size = tlen;
    ip->valid = 1;
}

/* ---- directories ---- */

static int name_num(char *s, long *v)
{
    long n = 0;
    if (!*s) return 0;
    for (; *s; s++) { if (*s < '0' || *s > '9') return 0; n = n * 10 + *s - '0'; }
    *v = n;
    return 1;
}

struct inode *proc_lookup(struct inode *dp, char *name)
{
    if (devfs_dir(dp)) return devfs_lookup(dp, name);
    long v;
    if (!kstrcmp(name, ".")) return idup(dp);
    if (dp->inum == proc_root_ino) {
        if (!kstrcmp(name, "..")) return jail_root() ? idup(jail_root()) : iget(ROOTINO);   /* a jail's /proc is in its / */
        for (int i = 0; sysfiles[i]; i++)
            if (!kstrcmp(name, sysfiles[i]) && !hidden(syskinds[i])) return iget(vino(0, syskinds[i]));
        if (name_num(name, &v) && v > 0 && seen(v)) return iget(vino(v, K_PIDDIR));
        return 0;
    }
    long pid = v_pid(dp->inum), k = v_kind(dp->inum);
    if (pid == 0 && k == K_BUS) {
        if (jailed()) return 0;
        if (!kstrcmp(name, "..")) return iget(proc_root_ino);
        if (!kstrcmp(name, "pci")) return iget(vino(0, K_BUSPCI));
        if (!kstrcmp(name, "usb")) return iget(vino(0, K_BUSUSB));
        return 0;
    }
    if (pid == 0 && sys_dir(k) && jailed()) return 0;
    if (pid == 0 && sys_dir(k)) {                 /* /proc/sys and the dirs below it */
        long d = k == K_SYS ? -1 : k - K_SYSD;
        if (!kstrcmp(name, "..")) return iget(d < 0 ? proc_root_ino : sysdir_ino(sysdirs[d].parent));
        for (int i = 0; sysdirs[i].name; i++)
            if (sysdirs[i].parent == d && !kstrcmp(name, sysdirs[i].name)) return iget(vino(0, K_SYSD + i));
        for (int i = 0; d >= 0 && sysctls[i].name; i++)
            if (sysctls[i].dir == d && !kstrcmp(name, sysctls[i].name)) return iget(vino(0, K_SCTL + i));
        return 0;
    }
    if (!pid_proc(pid) || !seen(pid)) return 0;
    if (k == K_PIDDIR) {
        if (!kstrcmp(name, "..")) return iget(proc_root_ino);
        if (!kstrcmp(name, "status")) return iget(vino(pid, K_STATUS));
        if (!kstrcmp(name, "stat")) return iget(vino(pid, K_PSTAT));
        if (!kstrcmp(name, "cmdline")) return iget(vino(pid, K_CMDLINE));
        if (!kstrcmp(name, "cwd")) return iget(vino(pid, K_CWD));
        if (!kstrcmp(name, "limits")) return iget(vino(pid, K_LIMITS));
        if (!kstrcmp(name, "fd")) return iget(vino(pid, K_FDDIR));
        return 0;
    }
    if (k == K_FDDIR) {
        if (!kstrcmp(name, "..")) return iget(vino(pid, K_PIDDIR));
        if (name_num(name, &v) && v < NR_OPEN_CAP && fd_get(pid_proc(pid)->tg, v))
            return iget(vino(pid, K_FD + v));
    }
    return 0;
}

/* list_dir makes a directory's entries from the dskip'th on (a read at
 * an offset), as many as tbuf holds */
static long dskip;

static void dirent_put(char *name, long ino)
{
    if (dskip > 0) { dskip--; return; }
    if (tlen + DIRENT > 6560) return;
    kmemset(tbuf + tlen, 0, DIRENT);
    putword(tbuf + tlen, ino);
    safestrcpy(tbuf + tlen + WORD, name, DIRSIZ);
    tlen += DIRENT;
}

static void list_dir(struct inode *dp)
{
    char num[16];
    tlen = 0;
    if (devfs_dir(dp)) { devfs_list(dp, dirent_put); return; }
    dirent_put(".", dp->inum);
    if (dp->inum == proc_root_ino) {
        dirent_put("..", jail_root() ? jail_root()->inum : ROOTINO);
        for (int i = 0; sysfiles[i]; i++) if (!hidden(syskinds[i])) dirent_put(sysfiles[i], vino(0, syskinds[i]));
        for (int i = 0; i < nprocs; i++) {
            if (PROC_AT(i).state == P_UNUSED || PROC_AT(i).tid != PROC_AT(i).pid || !jail_sees(&PROC_AT(i))) continue;   /* threads: once */
            long t = 0, v = PROC_AT(i).pid, n = 0;
            char rev[16];
            do { rev[n++] = '0' + v % 10; v /= 10; } while (v);
            while (n > 0) num[t++] = rev[--n];
            num[t] = 0;
            dirent_put(num, vino(PROC_AT(i).pid, K_PIDDIR));
        }
        return;
    }
    long pid = v_pid(dp->inum), k = v_kind(dp->inum);
    struct proc *p = pid_proc(pid);
    if (pid == 0 && k == K_BUS) {
        dirent_put("..", proc_root_ino);
        dirent_put("pci", vino(0, K_BUSPCI));
        dirent_put("usb", vino(0, K_BUSUSB));
        return;
    }
    if (pid == 0 && sys_dir(k)) {
        long d = k == K_SYS ? -1 : k - K_SYSD;
        dirent_put("..", d < 0 ? proc_root_ino : sysdir_ino(sysdirs[d].parent));
        for (int i = 0; sysdirs[i].name; i++)
            if (sysdirs[i].parent == d) dirent_put(sysdirs[i].name, vino(0, K_SYSD + i));
        for (int i = 0; d >= 0 && sysctls[i].name; i++)
            if (sysctls[i].dir == d) dirent_put(sysctls[i].name, vino(0, K_SCTL + i));
        return;
    }
    if (k == K_PIDDIR) {
        dirent_put("..", proc_root_ino);
        dirent_put("status", vino(pid, K_STATUS));
        dirent_put("stat", vino(pid, K_PSTAT));
        dirent_put("cmdline", vino(pid, K_CMDLINE));
        dirent_put("cwd", vino(pid, K_CWD));
        dirent_put("limits", vino(pid, K_LIMITS));
        dirent_put("fd", vino(pid, K_FDDIR));
    } else if (k == K_FDDIR && p && p->tg) {
        dirent_put("..", vino(pid, K_PIDDIR));
        for (long fd = 0; fd < p->tg->nofile && tlen + DIRENT <= 6560; fd++) {
            if (!p->tg->ofile[fd]) continue;
            long t = 0, v = fd, n = 0;
            char rev[16];
            do { rev[n++] = '0' + v % 10; v /= 10; } while (v);
            while (n > 0) num[t++] = rev[--n];
            num[t] = 0;
            dirent_put(num, vino(pid, K_FD + fd));
        }
    }
}

/* a jailed process reads only what its /proc shows, also through a
 * descriptor it opened before it entered the jail */
static int jail_may_read(struct inode *ip)
{
    if (!jailed() || ip->inum < PROC_INO || devfs_ino(ip->inum)) return 1;
    long pid = v_pid(ip->inum), k = v_kind(ip->inum);
    if (pid) return seen(pid);
    return !hidden(k) && !(k >= K_SYSD) && k != K_SYS;
}

long proc_read(struct inode *ip, int user, long dst, long off, long n)
{
    if (devfs_ino(ip->inum) && ip->type != T_DIR) return devfs_read(ip, user, dst, off, n);
    if (!jail_may_read(ip)) return -EACCES;
    if (ip->inum >= PROC_INO && v_pid(ip->inum) == 0 && v_kind(ip->inum) == K_KMSG) {
        long len = klog_len(), k = 0;
        char tmp[243];
        if (off >= len) return 0;
        if (off + n > len) n = len - off;
        while (k < n) {                     /* in chunks through a buffer */
            long c = n - k < 243 ? n - k : 243;
            for (long i = 0; i < c; i++) tmp[i] = (char)klog_at(off + k + i);
            if (user) { if (copyout(cur, dst + k, tmp, c) < 0) return -EFAULT; }
            else kmemcpy((char *)dst + k, tmp, c);
            k += c;
        }
        return n;
    }
    if (ip->inum >= PROC_INO && v_pid(ip->inum) == 0 && v_kind(ip->inum) == K_VT) {
        static char *text;
        if (cur->uid != 0) return -EACCES;  /* what someone else's screen shows */                  /* made at offset 0, read in pieces after */
        static long tlen_vt;
        if (!text && vt_text_size()) text = frames_alloc((int)((vt_text_size() + PAGE - 1) / PAGE));
        if (!text) return 0;
        if (off == 0) tlen_vt = vt_text(text, vt_text_size());
        if (off >= tlen_vt) return 0;
        if (off + n > tlen_vt) n = tlen_vt - off;
        if (user) { if (copyout(cur, dst, text + off, n) < 0) return -EFAULT; }
        else kmemcpy((char *)dst, text + off, n);
        return n;
    }
    if (ip->type == T_DIR) {                    /* fixed-size entries: start at the one asked for */
        long first = off / DIRENT;
        dskip = first;
        list_dir(ip);
        dskip = 0;
        off -= first * DIRENT;
    } else if (!generate(ip->inum)) return 0;
    if (off >= tlen) return 0;
    if (off + n > tlen) n = tlen - off;
    if (user) { if (copyout(cur, dst, tbuf + off, n) < 0) return -EFAULT; }
    else kmemcpy((char *)dst, tbuf + off, n);
    return n;
}

/* write a sysctl (root only): the value is the text up to a newline */
long proc_write(struct inode *ip, int user, long src, long off, long n)
{
    if (devfs_ino(ip->inum)) return -EACCES;
    long pid = v_pid(ip->inum), k = v_kind(ip->inum);
    char v[MAXPATH];
    if (pid != 0 || k < K_SCTL || k >= K_FD || !sysctls[k - K_SCTL].rw) return -EACCES;
    if (cur->uid != 0 || jailed()) return -EPERM;     /* the machine's settings: not a jail's */
    if (off != 0 || n >= MAXPATH) return -EINVAL;
    if (user) { if (copyin(cur, v, src, n) < 0) return -EFAULT; }
    else kmemcpy(v, (char *)src, n);
    long len = n;
    while (len > 0 && (v[len - 1] == '\n' || v[len - 1] == ' ')) len--;
    v[len] = 0;
    long r = sysctl_write((int)(k - K_SCTL), v, len);
    return r < 0 ? r : n;
}

void procfs_init(void)
{
    bootinfo_args(kbootargs, sizeof kbootargs);  /* the BIOS's line, else the emulator's */
    for (int i = 0; kbootargs[i]; i++) {         /* "vmcheck" anywhere: mem.c's debug mode */
        int k = 0;
        while (k < 7 && kbootargs[i + k] == "vmcheck"[k]) k++;
        if (k == 7) { vm_check_on(); break; }
    }
    struct inode *ip = namei("/proc");
    if (ip) { proc_root_ino = ip->inum; iput(ip); }
    devfs_init();
    ip = namei("/etc/hostname");             /* the initial host name */
    if (ip) {
        char h[65];
        long n = readi(ip, 0, (long)h, 0, 64);
        iput(ip);
        if (n > 0) {
            h[n] = 0;
            for (long i = 0; i < n; i++) if (h[i] == '\n') h[i] = 0;
            if (h[0]) safestrcpy(khostname, h, 65);
        }
    }
}
