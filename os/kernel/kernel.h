/* kernel.h - trinix kernel: shared types, constants and prototypes.
 * Contracts: docs/ISA.md (hardware), docs/OS.md (system interface). */
#ifndef KERNEL_H
#define KERNEL_H

#include <stdarg.h>

/* ---- the machine: devices, exceptions, memory, harts ----
 * Chosen by the compiler's machine macro (docs/ARCH.md, "Arch headers
 * are chosen by the compiler's predefine"); quoted includes resolve
 * from this file, so no -I is needed. */
#if defined(__trivm__)
#include "arch/trivm/machine.h"
#elif defined(__trinix_archcheck__)
#include "arch/null/machine.h"      /* tests/arch/clang.sh: no machine */
#elif defined(__riscv)
#include "arch/riscv64/machine.h"   /* trivm's RV64 core (clang defines __riscv too: archcheck first) */
#elif defined(__x86_64__)
#include "arch/x86_64/machine.h"    /* a PC for QEMU and Proxmox (KVM): docs/PORT-X86-64.md */
#else
#error "trinix: unknown machine"
#endif

#define TICK_MS     10

/* ---- limits ---- */
/* threads: slots in chunks of PCHUNK, made as they are needed (proc.c),
 * up to NPROC_MAX; a slot is some 6 KB of tables, its kernel stack is
 * made when it is first used */
#define PCHUNK  64
#ifdef __trivm__
#define NPROC_MAX 4096
#else
#define NPROC_MAX 32768
#endif
#define NOFILE0 32                  /* descriptors inside struct tgroup; more in frames (fd.c) */
#define NOFILE_SOFT 256             /* RLIMIT_NOFILE defaults */
#ifdef __trivm__
#define NOFILE_HARD 4096
#else
#define NOFILE_HARD 65536           /* room for a socket and a file per client, allocated on demand */
#endif
#define NR_OPEN_CAP 65536           /* fs.nr_open at most */
#define MAXFILES_CAP 65536          /* kernel.maxfiles at most */
#define RLIM_INF 3812798742493L     /* RLIM_INFINITY: the largest word */
#define PIPESZ  2187                /* a pipe's buffer: one frame */
#define MAXPATH 1024                /* a path (PATH_MAX); a link's buffer, twice it, is a frame */

/* ---- errno ---- */
#define EPERM 1
#define EACCES 13
#define ENOENT 2
#define ESRCH 3
#define EIO 5
#define E2BIG 7
#define ENOEXEC 8
#define EBADF 9
#define ECHILD 10
#define ENOMEM 12
#define EFAULT 14
#define EEXIST 17
#define EXDEV 18
#define ENODEV 19
#define ENOTDIR 20
#define ENOTTY 25
#define ENXIO 6
#define EISDIR 21
#define EINVAL 22
#define EDOM 33                        /* a value out of its domain (a negative socket timeout) */
#define ECANCELED 125                  /* a cancellation point of a cancelled thread */
#define ENFILE 23
#define EMFILE 24
#define ENOSPC 28
#define EFBIG 27
#define ESPIPE 29
#define EPIPE 32
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39
#define ELOOP 40
#define EROFS 30
#define EBUSY 16
#define EAGAIN 11
#define EINTR 4
#define EDEADLK 35
#define ENOLCK 37
#define ENOTSUP 95
#define EUCLEAN 117

/* ---- disk / file system (docs/OS.md "Disk layout") ----
 * TFS in the machine's units: a block is BWORDS words, an inode
 * DINODE_WORDS words, a directory entry an inode number and DIRSIZ
 * characters (a name of up to NAMEMAX 255, its NUL, padded to a whole
 * word). On trivm (WORD 3) that is 2187, 81 and 261 trytes, the
 * layout tools/tfscore.h (the host tfs and fsck) reads. Programs read a
 * directory's entries as they are on the disk (<dirent.h>'s readdir). */
#ifndef BWORDS                      /* the binary TFS: machine.h's */
#define BWORDS     729              /* words per block */
#endif
#define BSIZE      (BWORDS * WORD)  /* units (trytes) per block */
#define BOOT_MAGIC 4782969L         /* block 0's word 0 (<sys/boot.h>: BB_MAGIC) */
#define BOOT_SUPER 6                /* its word with the superblock's block (BB_SUPER) */
#ifndef FS_MAGIC
#define FS_MAGIC   1594325L         /* the third layout: names of 255 (1594324: 23) */
#endif
#define SB_STATE   8                /* superblock word: 1 = clean */
#define NDIRECT    16
#define NINDIRECT  BWORDS           /* block numbers in an indirect block */
#define NLEVELS    3                /* single, double and triple indirect blocks */
#define DINODE_WORDS 27             /* struct dinode */
#define IPB        (BWORDS / DINODE_WORDS)  /* inodes per block */
#define NAMEMAX    255              /* NAME_MAX: the longest name */
#define DIRSIZ     ((NAMEMAX + WORD) / WORD * WORD)   /* its field: the NUL, whole words */
#define DIRENT     (WORD + DIRSIZ)  /* a directory entry: inode number, name */
#define ROOTINO    1
#define PROC_INO   1594323L         /* virtual /proc inodes start here */

#define T_DIR  1
#define T_FILE 2
#define T_DEV  3
#define T_FIFO 4                    /* a named pipe (fifo.c): no data on disk */
#define T_SYMLINK 5
#define T_SOCK 6                    /* a unix-domain socket's name (usock.c): no data */
#define DEV_CONSOLE 1
#define DEV_NULL    2
#define DEV_ZERO    3
#define DEV_RANDOM  4
#define DEV_DISK    5
#define DEV_PTM     6               /* pty masters /dev/ptyN (pty.c) */
#define DEV_PTS     7               /* pty slaves /dev/pts/N */
#define DEV_TTY     8               /* /dev/tty: the process's controlling terminal */
#define DEV_BPF     9               /* /dev/bpf: cloning packet capture (bpf.c) */
#define DEV_SDBOOT  10              /* /dev/mmcblk1p1: a board's SD boot partition, raw (dev.c) */
#define DEV_BLOCK   12              /* /dev/sda, sdb, ...: raw disks by minor (blkdev.c) */
#define DEV_VT      13              /* /dev/ttyv0..: the screen's terminals (vt.c) */
#define DEV_MOUSE   14              /* /dev/mouse: the mice, for moused (mouse.c) */
#define DEV_GPIO    15              /* /dev/gpio: a board's pin header (gpio(4)) */
#define DEV_I2C     16              /* /dev/i2cN: I2C bus N, by minor (i2c(4)) */
#define DEV_PWM     17              /* /dev/pwm: a board's PWM outputs (pwm(4)) */
#define DEV_SPI     18              /* /dev/spi0: an SPI master (spi(4)) */
#define DEV_VPORT   20              /* /dev/vport/NAME */
#define DEV_CRYPTO  19              /* /dev/crypto: a crypto engine, for every user (crypto(4)) */
#define NPTY        8
#define NVT         4               /* the screen's terminals /dev/ttyvN (vt.c) */
#define POLL_CHAN   (-4)
#define NPCHAN      16          /* channels a poll() sleeps on before it takes any wakeup */
#define POLLIN   1
#define POLLOUT  4
#define POLLERR  8
#define POLLHUP  16
#define POLLNVAL 32

struct superblock {
    long magic, nblocks, ninodes, inodestart, ninodeblocks, bmapstart, nbmap, datastart;
};

struct buf {
    long blockno;
    int dev;                     /* the file system's (mounts[]): 0 the root */
    int valid, ref;
    int io;                      /* bio.c: a read of it in flight (its run's slot + 1) */
    struct buf *hnext;           /* bio.c: the next buffer in its hash chain */
    struct buf *prev, *next;     /* bio.c: the free list, least recently used first */
    long *data;                  /* BWORDS words: a frame of its own (a block is a page) */
};

/* on-disk inode = DINODE_WORDS words: the attributes, then the block
 * pointers: NDIRECT direct ones, then a single, a double and a triple
 * indirect block (NINDIRECT pointers each) */
struct dinode {
    long type, nlink, size;
    long mode, uid, gid, mtime;
    long rdev;                          /* a device: major * 81 + minor */
    long addrs[NDIRECT + NLEVELS];
};

struct inode {
    long inum;
    int dev;                     /* the file system it is on (mounts[]): 0 the root, /proc and /dev */
    int ref, valid;
    long type, nlink, size;
    long mode, uid, gid, mtime;
    long major, minor;
    long addrs[NDIRECT + NLEVELS];
    struct pipe *fifo;           /* T_FIFO: its pipe while some file has it open */
    long ra, ra_end;             /* fs.c: the file block after the last read's; where its readahead got to */
};

#define FD_NONE  0
#define FD_INODE 1
#define FD_PIPE  2
#define FD_SOCKET 3
#define FD_KQUEUE 4                     /* kqueue(2): kqueue.c */

struct pipe {
    char *data;                  /* a frame of its own */
    long nread, nwrite;
    int readopen, writeopen, used;   /* files open for reading, for writing */
    struct inode *ip;            /* a FIFO's inode (fifo.c), else 0 */
    long ropens, wopens;         /* a FIFO: openers for reading, for writing, ever (waiting ones too) */
};

/* blkdev.c: raw disks other than the root (the SD's boot partition,
 * USB sticks), 512-byte sectors, read and written through dev.c */
#define NBLKDEV 40                  /* disks and their partitions */
#define BLK_GENS 6                  /* a slot's generations in its minor: NBLKDEV * BLK_GENS < 256 */
struct blkdev {
    char name[12];
    long sectors;
    int max;                     /* sectors one io call moves at most (>= 1) */
    long (*io)(struct blkdev *b, long op, long sector, long count, void *buf);   /* 0 or -1 */
    void *priv;                  /* the driver's */
    int partitions;              /* a whole disk: blkdev_register reads its MBR or GPT */
    long (*flush)(struct blkdev *b);   /* what was written onto the medium; 0 when it always is */
    int mounted;                 /* a file system on it is in use (the root): no raw writes */
    int unflushed;               /* written raw since its last flush (dev.c) */
    /* npages whole pages (PAGE / 512 sectors each, each its own frame)
     * from sector on, in one request: a driver that can point its DMA at
     * scattered pages (NVMe's PRPs); 0 when it cannot (bio.c loops) */
    long (*iov)(struct blkdev *b, long op, long sector, long npages, void **pages);
    /* the same request started, not waited for: a tag (>= 0) finish
     * takes, or -1 (do it with iov); finish waits for it: 0 or -1. 0
     * when the driver has one request at a time */
    long (*start)(struct blkdev *b, long op, long sector, long npages, void **pages);
    long (*finish)(struct blkdev *b, long tag);
};
int blkdev_register(struct blkdev *b);
void blkdev_unregister(struct blkdev *b);
struct blkdev *blkdev_find(char *name);
struct blkdev *blkdev_at(int i);
struct blkdev *blkdev_of(long major, long minor);
long blkdev_minor(int i);            /* slot i's minor, -1 when empty */
long blkdev_flush(struct blkdev *b);  /* 0, or -1 when the drive failed */
long blkdev_flush_all(void);          /* sync(): every disk written raw */
int blkdev_reread(struct blkdev *b);  /* BLKRRPART: the partition table again */
#define BLKRRPART 0x125f                 /* Linux's number */
int blkdev_busy(struct blkdev *b);    /* it, its disk or a partition of it is mounted */
extern struct blkdev *blkdev_root;   /* the root file system's, when it is in the registry */
int blkdev_sd_name(char *name);
long dev_disk_bytes(struct inode *ip);   /* dev.c: a raw disk device's size, else -1 */

struct file {
    unsigned long serial;        /* distinguishes reuse of a file slot between kevents */
    int type, ref, readable, writable, append;
    int nonblock;                /* O_NONBLOCK: -EAGAIN instead of sleeping */
    int tty, ptm, devopen;       /* a terminal: ttys[] index; a pty master; dev_open done */
    struct inode *ip;
    struct pipe *pipe;
    struct socket *sock;         /* FD_SOCKET: net.c */
    void *bpf;                   /* /dev/bpf's descriptor state (bpf.c) */
    struct kqueue *kq;           /* FD_KQUEUE: its notes (kqueue.c) */
    long off;
    long gen;                    /* a FIFO's read end: the writers' opens when it opened with none, else -1 (poll's POLLHUP) */
};

/* ---- signals ---- */
#define NSIG     32
#define SIG_DFL_K 0
#define SIG_IGN_K 1
#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGILL 4
#define SIGABRT 6
#define SIGFPE 8
#define SIGKILL 9
#define SIGUSR1 10
#define SIGSEGV 11
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGTERM 15
#define SIGCHLD 17
#define SIGCONT 18
#define SIGSTOP 19
#define SIGTSTP 20
#define SIGTTIN 21
#define SIGTTOU 22
#define SIGWINCH 28
/* sigaction's flags and siginfo's codes: the values of <signal.h> */
#define SA_NOCLDSTOP 1
#define SA_SIGINFO   4
#define SA_NODEFER   0x40000000
#define SA_RESETHAND 0x20000000
#define SA_RESTART   0x10000000
#define SAB_NOCLDSTOP 0                 /* their bits, for sig_bit (sigctl.c) */
#define SAB_SIGINFO   2
#define SAB_RESTART   28
#define SAB_RESETHAND 29
#define SAB_NODEFER   30
#define SI_USER      0
#define SI_KERNEL    0x80
#define SI_TKILL     (-6)                 /* tkill: pthread_kill */
#define SEGV_MAPERR  1
#define SEGV_ACCERR  2
#define ILL_ILLOPC   1
#define ILL_PRVOPC   5
#define FPE_INTDIV   1
#define BUS_ADRALN   1
#define CLD_EXITED   1
#define CLD_KILLED   2
#define CLD_DUMPED   3
#define CLD_STOPPED  5
#define CLD_CONTINUED 6
/* ---- jails (jail.c; docs/OS.md "Jails") ---- */
#define NJAIL 32
#define JAIL_NAME 32
#define JAIL_PATH MAXPATH               /* <sys/jail.h>: a jail's path in jail_get (PATH_MAX) */
#define JAIL_HOST 64
struct prison {
    int used, jid;
    int persist;                 /* stays with no process in it */
    int dying;                   /* jail_remove: its processes are being killed */
    int ip4;                     /* 0 inherit the system's network, 1 none */
    int ntg;                     /* processes in it */
    char name[JAIL_NAME], host[JAIL_HOST], path[MAXPATH];
    struct inode *root;          /* the jail's /: `..` never leaves it */
};
/* jail_get's record, word for word as <sys/jail.h> has it */
struct kjailinfo { long jid, ip4, persist, nproc; char name[JAIL_NAME], host[JAIL_HOST], path[JAIL_PATH]; };   /* <sys/jail.h>'s jailinfo */

/* a signal's siginfo_t, field for field as <signal.h> has it (the
 * handler of SA_SIGINFO gets a copy on its stack) */
struct ksiginfo { int signo, err, code; long pid, uid, addr; int status; long band, value; };

/* ---- processes ---- */
#define P_UNUSED   0
#define P_RUNNABLE 1
#define P_RUNNING  2
#define P_SLEEPING 3
#define P_ZOMBIE   4
#define P_STOPPED  5                /* only reported (procinfo, /proc): its process is stopped */
#define P_DISKWAIT 6                /* SD continuation or a trap waiting for it */

/* What the threads of a process share (docs/OS.md "Threads"): the
 * address space, the open files and the working directory, the signal
 * handlers. A process has one; its threads point to it. */
struct tgroup {
    int used, nthreads;          /* threads that have not left yet */
    int exiting, exitcode;       /* exit() or a fatal signal ended it: the status */
    long pt;                     /* physical address of the page table */
    long heap_lo, brk;           /* heap: [heap_lo, brk) */
    long stack_lo;               /* lowest mapped stack address */
    long text_lo, text_hi;
    long pinned;                 /* user frames pinned for a copy without the big lock (netio.c): fork copies, not shares */       /* the program's read-only pages: never copy-on-write (mem.c) */
    struct file **ofile;         /* nofile slots: ofile0, or frames when it grew (fd.c) */
    char *cloexec;               /* FD_CLOEXEC, beside ofile */
    long nofile, nofile_frames;
    long nofile_cur, nofile_max; /* RLIMIT_NOFILE: soft, hard */
    struct file *ofile0[NOFILE0];
    char cloexec0[NOFILE0];
    struct inode *cwd;
    char cwdpath[MAXPATH];       /* the cwd's path from root */
    struct inode *root;          /* chroot (sysproc.c); 0: the file system's root */
    int nice;                    /* -20..19 (sysproc.c), honoured by schedule() */
    struct prison *jail;         /* the jail it runs in, 0 the host */
    long sighand[NSIG];          /* 0 default, 1 ignore, else handler */
    long sigamask[NSIG];         /* sigaction: blocked while the handler runs */
    long sigaflags[NSIG];        /* sigaction: SA_* */
    long sigtramp;
    struct vma *vma;             /* memory mappings (mmap.c): a frame of them, 0 none yet */
    int nvma;
    long mmap_lo;                /* the lowest mapping's start, 0 when there is none */
    int stopped, stopsig, waitev; /* job control: stopped (by stopsig); a stop or continue for waitpid */
};

/* A slot is a thread. pid is the process id, the same for all threads
 * of a process; tid is the thread's own id (= pid for the leader, the
 * thread that started the process). */
struct proc {
    int state, pid, ppid, pgid, killed, exitcode;
    int tid;
    int jid;                     /* its jail's jid, 0 the host (kept by a zombie too) */
    struct tgroup *tg;           /* 0 for a zombie whose process has ended */
    int tkill;                   /* this thread must leave (exit or exec of a sibling) */
    int cancel;                  /* pthread_cancel: 1 asked, 2 disabled, 4 asynchronous (thread.c) */
    int fwoken;                  /* woken by FUTEX_WAKE */
    long ctid;                   /* user word cleared and woken when the thread ends */
    int uid, gid, ruid, rgid, umask;
    int suid, sgid;              /* saved set-user and set-group ids */
    int sid, ctty;               /* session; controlling terminal: ttys[] index, -1 none */
    int nocore;                  /* setrlimit(RLIMIT_CORE, 0): no core dumps */
    long tf[TF_WORDS];           /* the trap frame (machine.h TF_*) */
    long chan, wake;             /* sleep channel, wake time (ms) */
    long woke_ms;                /* when wakeup() made it runnable, 0 when it ran since (/proc/stat wakelat) */
    long pchan[NPCHAN];          /* poll(): the channels its files are woken on */
    int npchan;                  /* how many; -1: any wakeup (a file whose channels are not known) */
    int restart, timedout;       /* TRAP re-executed / woken by deadline */
    int lkwait;                  /* F_SETLKW: the pid whose lock it waits for (flock.c) */
    long cputicks;               /* timer ticks spent running */
    long startticks;             /* clock_ms() when the process was made */
    long runafter;               /* schedule(): not picked before this tick while others run (nice) */
    struct inode *atbase;        /* set by atbase(fd): base of the next relative lookup */
    struct inode *fifo_ip;       /* an open of this FIFO waits, counted (fifo.c); 0: none */
    int fifo_rd;                 /* it waits as a reader (1) or as a writer (0) */
    long fifo_gen;               /* the other side's opens when the wait began */
    char sigpend[NSIG];
    char sigthr[NSIG];               /* a pending one was for this thread (tkill, its own SIGPIPE): it ends with the thread */
    char sigmaybe;               /* 1 from the moment a signal becomes pending; sig_pending clears it when none is */
    struct ksiginfo siginfo[NSIG];   /* who sent each pending signal, and why */
    char sigmask[NSIG];          /* blocked signals (sigctl.c) */
    long sysnum;                 /* the system call running (trap.c) */
    long sigcut;                 /* a signal woke its msleep early: the ms left (signal.c) */
    long sus_old;                /* sigsuspend: the mask to put back once a signal is taken */
    int sus;
    long alarm_at;
    long alarm_itv;              /* ITIMER_REAL's interval, ms (0: one shot) */
    char cmdline[128];
    char exe[MAXPATH];           /* the program file (for core dumps) */
    char name[16];
    /* the kernel's per-call state while the thread is switched away
     * inside the kernel (proc.c schedule); its stack and saved context
     * are proc.c's, by slot */
    int k_blocked, k_restarted, k_irq_from_user, k_namei_err, k_unlock_ok;
    void (*kfn)(void);           /* a kernel thread's work (kthread_start); 0 for user threads */
    /* the slot's own (proc.c), kept when the slot is reused */
    int slot1;                   /* its slot + 1 in the table; 0: not in it (the idle threads) */
    char *kstack;                /* its kernel stack, made when the slot is first used */
    long kctx[KCTX_WORDS];       /* its saved kernel context */
};

/* ---- globals ---- */
extern struct proc *proc_chunk[NPROC_MAX / PCHUNK];   /* the slots, PCHUNK a chunk (proc.c) */
extern int nprocs;                   /* slots made so far: chunks * PCHUNK */
#define PROC_AT(i) (proc_chunk[(i) / PCHUNK][(i) % PCHUNK])
#define IN_TABLE(p) ((p)->slot1 > 0)
extern struct proc *cur;
extern long curtf;
extern long ticks;

/* system statistics for /proc (proc.c, trap.c, main.c) */
struct kstats {
    long user, sys, idle;              /* timer ticks by where they landed */
    long irq_timer, irq_con, syscalls, faults, ctxt, forks;
    long wakelat[6];                    /* wakeup to running: <1, 1, 2-4, 5-9, 10-19, 20+ ms (/proc/stat) */
    long load[3];                      /* 1, 5, 15 min load average x 1000 */
    long boot_epoch, bogo_x100, lpj, mips_x100;
};
extern struct kstats kst;
extern int irq_from_user;
long proc_lastpid(void);
char *core_dump(long sig, long cause, long val);
int sig_core(long sig);
struct inode *kcreate_file(char *path, long mode, int *err);
struct inode *kcreate_node(char *path, long type, long mode, int *err);
struct inode *kcreate_dev(char *path, long major, long minor, long mode, int *err);
int getpath(long va, char *buf);
int path_join(char *base, char *arg, char *out);
extern int nice_any;
extern int core_dumps, printk_console;
extern char core_pattern[MAXPATH], khostname[65];
void klog_putc(int c);
void klog_clear(void);
long klog_len(void);
int klog_at(long i);
void klog_user(char *s, long n);
/* fs.c: the mounted TFS file systems; mounts[0] is the root, on the
 * machine's disk (arch_disk_io); the others are on block devices
 * (blkdev.c), each hiding a directory of another (docs/OS.md "Mounts") */
#define NMOUNT 8
#define MNT_RDONLY 1                /* syscall 60's flags (<sys/mount.h>) */
#define MNT_ATTACH 2
#define MNT_DETACH 4
#define MNT_FORCE  8
#define ENOTBLK 15
struct mount {
    int used, ro, was_clean;
    int failed;                  /* its disk failed or went away: read-only, reads give zeros */
    int dirty;                   /* written since its disk's last flush */
    struct superblock sb;
    long sbno, brotor;
    struct blkdev *disk;         /* 0 for the root */
    int cover_dev;               /* the directory it hides: (cover_dev, cover_inum) */
    long cover_inum;
    char on[64];                 /* where, as mounted (/proc/mounts) */
};
extern struct mount mounts[NMOUNT];
#define root_ro (mounts[0].ro)
#define fs_was_clean (mounts[0].was_clean)
long fs_free_blocks(int dev);
long fs_free_inodes(int dev);
void fs_setstate(int clean);
void fs_setstate_dev(int dev, int clean);
long fs_mount(struct blkdev *b, struct inode *dir, char *on, int ro);
long fs_unmount(int dev, int force);
long fs_remount(int dev, int ro);
int fs_covered(struct inode *ip);       /* a directory a file system is mounted on */
void fs_disk_gone(struct blkdev *b);   /* blkdev.c: a mounted disk went away */
void fs_unmount_all(void);              /* shutdown: every file system clean */
void fs_order(void);
int fs_ro_inode(struct inode *ip);
extern char kbootargs[128];
/* bootinfo.c: what the firmware handed over (<sys/boot.h>) */
void bootinfo_init(void);
void bootinfo_match_external_slot(long *bb);
void bootinfo_log(void);
void bootinfo_args(char *dst, long n);
long bootinfo_memsz(void);
long bootinfo_nharts(void);
void bootinfo_resv(long *base, long *size);
char *bootinfo_slot(void);
long bootinfo_slotnum(void);            /* 0 A, 1 B, -1 none (loaded directly) */
long fs_tree(void);                     /* the base tree under /usr: 0 A, 1 B, -1 none */
long bootinfo_ok(void);
void bootinfo_confirm(void);
long bootinfo_text(char *buf, long max);
extern long poweroff_code, heartbeat_enabled, watchdog_enabled, ctrlaltdel;
extern long hw_thermal, hw_temperature, hw_temp_passive, hw_temp_critical, hw_cpu_mhz, hw_throttle;   /* hw.* (riscv64 thermal.c) */
void poweroff_request(void);           /* proc.c: an orderly power-off through init */
void ctrlaltdel_request(void);         /* proc.c: an orderly reboot through init */
int files_writing(int dev);
long sys_mount(long path, long flags, long device);
long proc_write(struct inode *ip, int user, long src, long off, long n);
extern int need_resched, blocked, restarted;

/* ---- module.c ---- */
long sys_modalloc(long n);
long sys_modload(long va);
long sys_modunload(long va);
int module_info(int i, char *name, long *size, long *base);
int irq_register(int n, void (*fn)(void));
int irq_dispatch(int n);

/* ---- smp.c ---- */
struct cpu {
    struct proc *cur;                   /* its process (or its idle context) */
    long doing;                         /* for the lock's wait report: system call + 1, -IRQ, 0 else */
    long nirq;                          /* interrupts it has taken (a storm shows as a fast count) */
    struct proc *picked;                /* the thread its scheduler switches to now (the wait report) */
    long curtf;
    int need_resched, idle, online;
    int unlock_ok;                      /* this hart may let the lock go to zero/copy pages */
    long user, sys, idle_ticks;         /* timer ticks by where they landed */
    long busy, user_m;                  /* busy ticks; their user part in thousandths (/proc/stat) */
    long last_tk, last_uk;              /* this hart's instruction counts at its last tick */
    long idle_ms, mips_sample_ms, mips_sample_idle, mips_sample_k, mips_x100;
    long tick_ms;                       /* its last timer tick (the board's stall check) */
};
/* smp.c: zeroing and copying pages without the big lock (see there) */
struct unlocked { int on, h, blocked, restarted, irq_from_user, namei_err; };
void unlocked_begin(struct unlocked *u);
void unlocked_end(struct unlocked *u);
void kzero_unlocked(char *dst, long n);
void kcopy_unlocked(char *dst, char *src, long n);
extern long bkl_owner, bkl_since;       /* hart + 1 holding the lock, and since when */
extern int bkl_pid;                     /* the holder's process when it took the lock */
void bkl_not_held(char *where);
#define BKL_HELD(where) do { if (ncpu > 1 && bkl_owner != arch_hartid() + 1) bkl_not_held(where); } while (0)
/* a call site with no kernel scratch buffers in use may let page work
 * run unlocked; not while other threads share the address space (they
 * may change the page table meanwhile) */
#define UNLOCK_OK(x) do { int u_ = cur->tg->nthreads < 2; if (u_) cpus[this_cpu].unlock_ok++; x; \
                          if (u_) cpus[this_cpu].unlock_ok--; } while (0)
#define UNLOCKING() (cpus[this_cpu].unlock_ok > 0)
extern struct cpu cpus[NCPU];
extern int this_cpu, ncpu;
void tlb_check(void);
void bkl_lock(void);
void bkl_unlock(void);
void smp_enter(void);
long smp_exit(void);
void smp_idle(void);
void smp_wake_idle(void);
void smp_init(void);
void smp_start(void);
void ap_main(void);
void tlb_shootdown(struct tgroup *g);
void ipi_thread(struct proc *p);
struct proc *idle_proc(void);
extern long nframes, first_frame;

/* address spaces: arch/<machine>/pmap.c. pt is the machine's handle
 * (struct tgroup's pt; on trivm the table's address); pages are user
 * page numbers below USTACK_TOP / PAGE. Generic code walks the mapped
 * pages with uvm_next (mem.c), which asks pmap_next */
#define PROT_NONE 0
#define PROT_R    1                     /* read-only */
#define PROT_RW   2
long pmap_create(void);
void pmap_destroy(long pt);
long pmap_lookup(long pt, long pg, int *prot);
void pmap_enter(long pt, long pg, long f, int prot);
void pmap_remove(long pt, long pg);
long pmap_next(long pt, long pg, long end);     /* the first mapped page in [pg, end), else end */

/* executables: arch/<machine>/binfmt.c */
int binfmt_load(struct proc *p, struct inode *ip, long *entry);

/* the trap frame and the system call ABI: arch/<machine>/mtrap.c */
int arch_irq_from_user(void);
void arch_fork_frame(struct proc *child, struct proc *parent);
void arch_exec_frame(struct proc *p, long pc, long sp);
void arch_thread_frame(struct proc *p, long pc, long sp);
int arch_sig_push(struct proc *p, int sig, long h, long mask, long rs, struct ksiginfo *si);
int arch_sig_pop(struct proc *p, long *mask, long *rs);
void arch_core_regs(struct proc *p, long *pc, long *st, long *regs);

/* the machine's texts in /proc: arch/<machine>/mdev.c; it writes them
 * with procfs.c's procfs_put, procfs_putn and procfs_key ("key   : ") */
void arch_cpuinfo(int part);            /* hart 0: 0 before the generic lines, 1 after */
void arch_meminfo(void);                /* the last line: the unit */
void procfs_put(const char *s);
void procfs_putn(long v);
void procfs_key(char *k);
void procfs_puthex(long v, int width);

/* entry.tas */
void trap_return(void);

/* main.c; kprintf takes %d %x (int), %ld %lx (long), %s, %c, a width
 * and a 0 flag. clang checks the arguments (tests/arch/clang.sh) */
#ifdef __TRC__
void kprintf(char *fmt, ...);
#else
void kprintf(char *fmt, ...) __attribute__((format(printf, 1, 2)));
#endif
void panic(char *msg);
void kputc(int c);
long kstrlen(char *s);
int kstrcmp(char *a, char *b);
void kmemcpy(void *dst, void *src, long n);
void kmemset(void *dst, int v, long n);
void safestrcpy(char *dst, char *src, long n);
long clock_ms(void);
long epoch(void);
long sys_realtime(long set, long addr, long usec);
void realtime_usec(long *sec, long *usec);
long mouse_open(struct file *f);
void mouse_close(struct file *f);
long mouse_read(struct file *f, long va, long n);
long mouse_poll(struct file *f);
int mouse_chans(struct file *f, long *c);
long mouse_ioctl(struct file *f, long req, long va);
void mouse_input(int buttons, long dx, long dy, long wheel, int absolute, long x, long y, long xmax, long ymax);
int bpf_open(struct file *f);
void bpf_close(struct file *f);
long bpf_read(struct file *f, long va, long n);
long bpf_write(struct file *f, long va, long n);
long bpf_ioctl(struct file *f, long req, long va);
long bpf_poll(struct file *f);
int bpf_chans(struct file *f, long *c);
extern long wallclock;
extern long rtc_offset;                 /* main.c: kernel.rtc_offset */
void rtc_sync(void);                    /* main.c: the machine's clock to the wall clock */
void rtc_set_offset(long off);
extern long panic_reboot;             /* kernel.panic (main.c) */
void panic_halt(long code);           /* main.c: after a panic or a kernel trap */

/* mem.c */
void mem_init(long kernel_end);
void mem_reserve(long base, long size);
void vm_check_on(void);
long frame_alloc(void);
void frame_ref(long f);
void frame_unref(long f);
long frames_free(void);
char *frames_alloc(int n);
void frames_release(void *addr, long n);
long frame_alloc_raw(void);
extern int vm_check;
int uvm_map_zero(struct proc *p, long va_lo, long va_hi);
void uvm_unmap(struct proc *p, long va_lo, long va_hi);
void uvm_free(struct proc *p);
long uvm_next(struct proc *p, long pg);
long uvm_pages(struct proc *p);
int uvm_copy(struct proc *dst, struct proc *src);
long va2pa(struct proc *p, long va, int write);            /* physical: P2V gives the kernel's pointer */
int cow_fault(struct proc *p, long va);                     /* a write to a page fork shared: 0 handled */
int copyout(struct proc *p, long va, char *src, long n);
int copyin(struct proc *p, char *dst, long va, long n);
int zeroout(struct proc *p, long va, long n);
int copyinstr(struct proc *p, char *dst, long va, long max);
int fetchword(struct proc *p, long va, long *v);
int stack_fault(struct proc *p, long va);

/* mmap.c: memory mappings in the hole between the heap and the stack */
long sys_mmap(long num, long a1, long a2, long a3);
int mm_fault(struct proc *p, long va, int write);
int mm_in(struct tgroup *g, long va);
int mm_fork(struct proc *child, struct proc *parent);
void mm_free(struct tgroup *g);

/* sigctl.c: signal masks, sigsuspend, interval timers, sched_yield */
long sys_sigctl(long num, long a1, long a2, long a3);
long sig_maskword(struct proc *p);
int sig_bit(long m, int s);
long alarm_due(long now, long ms);    /* now + ms, ms at most about 31 years */
long sig_suspend(long mask);          /* sigsuspend, pause: wait for a handler */
void sig_setmask(struct proc *p, long m);

/* proc.c */
void proc_init(void);
struct proc *proc_alloc(void);
struct tgroup *tg_alloc(void);
struct proc *find_pid(int pid);
void thread_leave(void);
void schedule(void);               /* give the hart up; back here when picked again */
void scheduler(void);              /* a hart's loop (kmain, ap_main): never returns */
void ksleep(long chan);            /* sleep until wakeup(chan) and go on here (no restart) */
extern int fs_serial;              /* a disk's requests sleep: file system calls take turns */
void fs_enter(void);               /* the file system lock (proc.c): wait for the turn */
void fs_leave(void);
long fs_lock_chan(void);
long fs_lock_wait(long now);       /* ms the file system lock is held while others queue */
int ksleep_until(long chan, long deadline);   /* ... or until clock_ms() >= deadline: 1 then */
int can_sleep(void);               /* a thread with the scheduler running: else poll */
extern int scheduler_running;
void thread_start(void);           /* a new thread's first kernel code (proc.c) */
void trap_tail(void);              /* trap.c: the way back to user mode */
struct proc *kthread_start(void (*fn)(void), char *name);   /* a thread that lives in the kernel */
void sleep_on(long chan);
void wakeup(long chan);
void do_exit(int code);
int do_fork(void);
int do_wait(long status_va, int nohang);
int do_waitpid(int pid, long status_va, int options);
/* job control (proc.c, docs/OS.md "Job control") */
int proc_parked(struct proc *p);
void group_stop(struct proc *p, int sig);
void group_cont(struct proc *p);
int pgrp_orphaned(int pgid);
int pgrp_live(int pgid, int sid);
void call_again(void);
int do_kill(int pid, int sig);
int do_tkill(int tid, int sig);
void send_sig_self(int sig);

/* device interrupts by slot, each steered to a hart (sysctl kernel.irq.*;
 * the board's PLIC; elsewhere hart 0 takes them all) */
enum { IRQS_CONSOLE, IRQS_NET0, IRQS_NET1, IRQS_DISK, IRQS_USB, IRQ_SLOTS };
extern long irq_hart[IRQ_SLOTS];      /* arch_irq_route, arch_irq_row: machine.h */
void kill_pgrp(int pgid, int sig);
void timer_tick(void);
void handle_irqs(void);
void user_init(void);

/* thread.c: threads and futexes */
long sys_thread(long num, long a1, long a2, long a3);
void thread_kill(struct proc *p);
void group_kill(void);
int threads_alone(void);
void group_sync(struct proc *p);
void futex_wake_va(long va, long n);

/* jail.c */
long sys_jail(long num, long a1, long a2, long a3);
int jailed(void);                     /* the caller runs in a jail */
int jail_sees(struct proc *p);         /* the caller may see and signal p */
void jail_fork(struct tgroup *g, struct tgroup *cg);
void jail_leave(struct tgroup *g);    /* the process ended: one fewer in its jail */
struct inode *jail_root(void);        /* the caller's jail's /, 0 on the host */
struct inode *proc_root(void);        /* /proc's directory (procfs.c), 0 none */
int is_proc(struct inode *ip);        /* /proc or a file in it (procfs.c) */
int jail_ip4(void);                   /* AF_INET for the caller: 0, or -errno */

/* signal.c */
void send_sig(struct proc *p, int sig);
void send_sig_info(struct proc *p, int sig, int code, long pid, long uid, long addr, int status);
void send_sigchld(struct proc *child, int code, int status);
int sig_fault(int sig, int code, long addr);
int deliver_signals(void);
int sig_pending(struct proc *p);
long sys_sigaction(long sig, long handler, long tramp);
long sys_sigaction2(long sig, long act, long old);
long sys_sigreturn(void);
void sig_exec_reset(struct proc *p);

/* trap.c */
void trap(void);
void syscall(long num);

/* exec.c */
int do_exec(char *path, long argv_va, long envp_va);

/* bio.c */
struct buf *bread(long blockno);           /* the root's */
struct buf *bread_dev(int dev, long blockno);
struct buf *bnew_dev(int dev, long blockno);   /* bio.c: a block the caller fills whole, not read */
void bwrite_run(struct buf **bs, long n);       /* bio.c: consecutive blocks, few disk requests */
void bprefetch(int dev, long *blocks, long n);   /* bio.c: blocks into the cache, runs a request */
void binval(int dev);                       /* an unmounted file system's buffers forgotten */
void bwrite(struct buf *b);
void binit(void);                   /* the buffer cache, sized to RAM (bio.c) */
extern long nbuf, bio_hits, bio_misses, bio_writes;
void bflush_init(void);
long bflush(void);
void brelse(struct buf *b);
long getword(char *p);
void putword(char *p, long v);

/* fs.c */
void fs_init(void);
void fs_grow_root(long sbno, long blocks);
struct inode *iget(long inum);            /* the root's (and /proc's, /dev's) */
struct inode *iget_dev(int dev, long inum);
struct inode *idup(struct inode *ip);
void iput(struct inode *ip);
void iupdate(struct inode *ip);
struct inode *ialloc(int dev, long type);
long readi(struct inode *ip, int user, long dst, long off, long n);
long writei(struct inode *ip, int user, long src, long off, long n);
struct inode *namei(char *path);
struct inode *namei_nofollow(char *path);
struct inode *nameiparent(char *path, char *name);
struct inode *dirlookup(struct inode *dp, char *name, long *poff);
int dirlink(struct inode *dp, char *name, long inum);
long sys_unlink(long pva);
long sys_rename(long ova, long nva);
void itrunc(struct inode *ip);
int itrunc_to(struct inode *ip, long len);
int permitted(struct inode *ip, int want);
long __and(long a, long b);
extern int namei_err;

/* procfs.c */
extern long proc_root_ino;
extern long dev_root_ino;               /* devfs.c: /dev on disk */
#define DEV_INO (PROC_INO + 1000)        /* devfs.c's virtual inodes: procfs's pid 0 has no kinds there */
int devfs_ino(long ino);
int devfs_dir(struct inode *ip);
void devfs_fill(struct inode *ip);
struct inode *devfs_lookup(struct inode *dp, char *name);
void devfs_list(struct inode *dp, void (*put)(char *, long));
void devfs_init(void);
long devfs_read(struct inode *ip, int user, long dst, long off, long n);
int devfs_node(struct inode *ip);       /* a device in /dev: chmod and chown work, in memory */
void devfs_save(struct inode *ip);
long readi_disk(struct inode *ip, long dst, long off, long n);
int is_proc_dir(struct inode *ip);
void proc_fill(struct inode *ip);
struct inode *proc_lookup(struct inode *dp, char *name);
long proc_read(struct inode *ip, int user, long dst, long off, long n);
void procfs_init(void);

/* file.c */
struct file *file_alloc(void);
long poll_ready(long fd, long events);   /* dev.c: poll's readiness of fd */
void poll_chans(long fd);                /* dev.c: fd's wakeup channels into cur->pchan */
#define WSEQ_N 256
#define WSEQ_SLOT(c) ((unsigned long)(c) % WSEQ_N)
extern unsigned long wseq[WSEQ_N];       /* proc.c: wakeups by channel hash */
long sys_kqueue(void);                   /* kqueue.c */
long sys_kevent(long kqfd, long va);
void kqueue_close(struct file *f);
void kq_wake(long chan);                 /* kqueue.c: wakeup's hook for the notes watching chan */
extern long kq_watches;
struct file *file_dup(struct file *f);
void file_close(struct file *f);
long flock_fcntl(struct file *f, long cmd, long arg);   /* flock.c: record locks */
void flock_close(struct file *f, int pid);
void flock_exit(int pid);
extern long maxlocks, nlocks;
long file_read(struct file *f, long va, long n);
long file_write(struct file *f, long va, long n);
int pipe_alloc(struct file **rf, struct file **wf);
struct pipe *pipe_new(int *err);
void pipe_drop(struct pipe *p, int r, int w);
long pipe_poll(struct file *f);
int pipe_chans(struct file *f, long *c);
long flock_file(struct file *f, long op);               /* flock.c: flock() */
void flock_release(struct file *f);
/* fifo.c: named pipes */
long fifo_attach(struct file *f, struct inode *ip);
void fifo_cancel(struct proc *p);
long sys_mknod(long path, long mode, long dev);
/* net.c: the network core (net.h has the rest, for modules) */
long sys_socketcall(long call, long va);
long sock_read(struct file *f, long va, long n);
long sock_write(struct file *f, long va, long n);
void sock_close(struct file *f);
long sock_ioctl(struct file *f, long req, long va);
void net_begin_batch(struct unlocked *u);
void net_end_batch(struct unlocked *u);
void net_config(void);
void net_read(void);
void net_drain(void);
void net_take(long *lock, int rank);
void net_drop(long *lock);
void net_assert(long *lock);
long net_add(long *p, long delta);
#define NET_LEAF 100
extern int net_port[NCPU];
void net_unlock(void);                   /* probe, no wakeups */
void net_leave(void);                    /* producer, drain under BKL */
int net_held(void);
void net_tick(void);
void net_init(void);

/* tty.c: the line discipline, the console (ttys[0]) and sessions;
 * pty.c: ttys[1..NPTY], the pseudo-terminals; vt.c: ttys[NPTY + 1..],
 * the screen's terminals */
#define TTY_LINE 2186
#define TTY_Q    2187
#define TTY_OUT  2187
struct ktermios { long iflag, oflag, cflag, lflag; long cc[20]; };
struct tty {
    struct ktermios tio;
    int isig, icanon, echo, icrnl, opost, onlcr;
    char line[TTY_LINE];
    long llen;
    char q[TTY_Q];                       /* input for readers */
    long qhead, qtail;
    int eofs;                            /* pending ^D */
    int hup;                             /* no more input: console end of input, pty master gone */
    int fg, sid;                         /* foreground process group, session (0: none) */
    long ws[4];                          /* rows, cols, xpixel, ypixel (pty) */
    int used, slaves, slave_seen;        /* pty: master open, slave files open, one was */
    int jid;                             /* pty: the jail that opened its master (0 the host) */
    char out[TTY_OUT];                   /* pty: output for the master */
    long ohead, otail;
    int inb[4], ninb;                    /* master writes: a UTF-8 sequence cut short */
    int chars;                           /* pty master: characters as they are, not UTF-8 (TIOCSCHARS) */
    int outb[4], noutb;                  /* master reads: bytes of a character left */
};
extern struct tty ttys[NPTY + 1 + NVT];
#include "vt.h"
void tty_init(void);
void tty_intr(void);
void tty_setup(struct tty *t);
void tty_input(struct tty *t, int c);
long tty_room(struct tty *t);
long tty_read(struct tty *t, struct file *f, long va, long n);
long tty_write(struct tty *t, struct file *f, long va, long n);
long tty_poll(struct tty *t);
int tty_chans(struct tty *t, long *c);
long tty_ioctl(struct tty *t, struct file *f, long req, long va);
void tty_signal(int pgid, int sig);
void tty_cons_resize(void);
void tty_hangup(struct tty *t);
void tty_exit(struct proc *p);
long sys_tcsetpgrp(long pgid, long fd);
long tty_open_ctty(struct tty *t, long flags);
long pty_open(struct file *f, long flags);
void pty_close(struct file *f);
long pty_read(struct file *f, long va, long n);
long pty_write(struct file *f, long va, long n);
long pty_poll(struct file *f);
int pty_chans(struct file *f, long *c);
long pty_ioctl(struct file *f, long req, long va);
/* sysproc.c */
long sys_proc2(long num, long a1, long a2, long a3);

/* random.c */
void random_init(void);
long random_read(long va, long n);
long krandom(void);

/* dev.c */
long dev_open(struct file *f, long flags);
void dev_close(struct file *f);
struct tty *file_tty(struct file *f);
long dev_read(struct file *f, long va, long n);
long dev_write(struct file *f, long va, long n);
long sys_poll(long va, long n, long timeout);
long sock_poll(struct file *f, long events);
int sock_chans(struct file *f, long *c);

/* sysfile.c */
long sys_file(long num, long a1, long a2, long a3);

#include "klimits.h"
#endif
