/* machine.h - what the generic kernel knows about trivm, the
 * balanced-ternary machine (docs/ISA.md; docs/ARCH.md "The kernel's arch
 * interface"). Only kernel.h includes it, chosen by the compiler's
 * machine macro (__trivm__). */
#ifndef MACHINE_H
#define MACHINE_H

/* ---- the data model ---- */
#define WORD        3               /* sizeof(long): trytes in a word */
typedef char refcnt_t;              /* a frame's reference count: a tryte holds 9841 */
#define MAXFRAMES 531441            /* frames of RAM at most: 3^12, 3^19 trytes (trivm -m) */

/* ---- names: what the kernel calls things here (the boot log, /proc;
 * mdev.c has the longer texts) ---- */
#define MACHINE_NAME "trivm"
#define CPU_MODEL   "trivm balanced-ternary RISC, ISA v2"
#define FIRMWARE    "bios"
#define UNITS       "trytes"        /* what sizes count: sizeof(char) */
#define UNIT_ABBR   "T"
#define OS_KIND     "a balanced-ternary Unix-like OS"   /* the boot logo */
#define OS_BANNER   "a ternary Unix-like OS"            /* the first line of the log */

/* ---- addresses: the kernel reaches physical address pa at P2V(pa);
 * trivm's kernel runs on physical addresses, so both are the identity */
#define P2V(pa)     ((char *)(pa))
#define V2P(va)     ((long)(va))

/* ---- devices: registers at negative addresses (docs/ISA.md) ---- */
#define MMIO(a) (*(long *)(a))
#define R_CON_OUT  -1
#define R_CON_IN   -3
#define R_BLK_CMD  -10
#define R_BLK_SECT -11
#define R_BLK_BUF  -12
#define R_BLK_STAT -13
#define R_BLK_SIZE -14
#define R_IPEND    -21
#define R_IACK     -22
#define R_MEMSZ    -30
#define R_ECAUSE   -42
#define R_ESTAT    -44
#define R_EVAL     -43
#define R_PTBR     -50
#define R_PTLEN    -51
#define R_CON_ROWS -4
#define R_CON_COLS -5
#define R_CON_MODE -7
#define R_MON_FREE -70
#define R_MON_NPROC -71
#define R_TMR      -60
#define R_CLOCK    -61
#define R_RTC      -62
#define R_INSTRET  -63
#define R_UINSTRET -64
#define R_IDLEMS   -65
#define R_HOSTINFO -66
#define R_BOOTARGS -67
#define R_ENTROPY  -68
#define R_SCRATCH1 -46
#define R_HARTID   -52
#define R_NHARTS   -53
#define R_IPI      -54
#define R_HART_PC  -55
#define R_HART_START -56

/* The generic kernel reaches the devices, the trap registers, the page
 * table base and the harts only through these (docs/ARCH.md, step B3).
 * On trivm they are register accesses; another machine may make them
 * functions. */
#define arch_cons_putc(c)       (MMIO(R_CON_OUT) = (c))
#define arch_cons_getc()        MMIO(R_CON_IN)          /* < 0: no input */
#define arch_cons_rows()        MMIO(R_CON_ROWS)
#define arch_cons_cols()        MMIO(R_CON_COLS)
#define arch_cons_onlcr(on)     (MMIO(R_CON_MODE) = (on))   /* 1: a newline is CR LF on the host */
#define arch_clock_ms()         MMIO(R_CLOCK)           /* ms since power-on */
#define arch_epoch()            MMIO(R_RTC)             /* seconds since 1970 */
#define arch_set_epoch(t)       ((void)(t))   /* no clock to write back */
#define arch_timer_start(ms)    (MMIO(R_TMR) = (ms))    /* this hart's periodic timer */
#define arch_irq_pending()      MMIO(R_IPEND)           /* an IRQ_* number, 0 none */
#define arch_irq_ack(n)         (MMIO(R_IACK) = (n))
/* one block between the disk and buf, op DISK_READ or DISK_WRITE
 * (the disk's own command codes); the status, 0 when it went well */
#define DISK_READ               1
#define DISK_WRITE              (-1)
#define arch_disk_iov_max()     0L                         /* no runs on this machine's disk */
#define arch_disk_iov(op, blk, n, pages) ((void)(op), (void)(blk), (void)(n), (void)(pages), -1L)
#define arch_disk_start(op, blk, n, pages) ((void)(op), (void)(blk), (void)(n), (void)(pages), -1L)
#define arch_disk_finish(tag)   ((void)(tag), -1L)
#define arch_gpio_present()     0                          /* no pin header (gpio(4)) */
#define arch_gpio_ioctl(req, va) ((void)(req), (void)(va), (long)-ENXIO)
#define arch_i2c_present(minor) ((void)(minor), 0)          /* no I2C buses (i2c(4)) */
#define arch_i2c_ioctl(minor, req, va) ((void)(minor), (void)(req), (void)(va), (long)-ENXIO)
#define arch_pwm_present()      0                          /* no PWM (pwm(4)) or SPI (spi(4)) */
#define arch_pwm_ioctl(req, va) ((void)(req), (void)(va), (long)-ENXIO)
#define arch_spi_present()      0
#define arch_spi_ioctl(req, va) ((void)(req), (void)(va), (long)-ENXIO)
#define arch_crypto_present()   0                          /* no crypto engine (crypto(4)) */
#define arch_crypto_ioctl(owner, req, va) ((void)(owner), (void)(req), (void)(va), (long)-ENXIO)
#define arch_crypto_close(owner) ((void)(owner))
#define arch_disk_io(op, blk, buf) \
    (MMIO(R_BLK_SECT) = (blk), MMIO(R_BLK_BUF) = (long)(buf), MMIO(R_BLK_CMD) = (op), MMIO(R_BLK_STAT))
#define arch_disk_blocks()      MMIO(R_BLK_SIZE)
/* the host writes the disk image to its own disk (command 0, ISA.md);
 * the status, 0 when it went well, -1 also from an emulator without it */
#define arch_disk_flush()       (MMIO(R_BLK_CMD) = 0, MMIO(R_BLK_STAT))
#define arch_entropy()          MMIO(R_ENTROPY)         /* 0: none */
#define arch_instret()          MMIO(R_INSTRET)         /* thousands of instructions */
#define arch_uinstret()         MMIO(R_UINSTRET)        /* of them in user mode */
#define arch_idle_ms()          MMIO(R_IDLEMS)
#define arch_mon_hint(nproc, nfree) (MMIO(R_MON_NPROC) = (nproc), MMIO(R_MON_FREE) = (nfree))
#define arch_hostinfo_rewind()  (MMIO(R_HOSTINFO) = 0)  /* the host's CPU name, a character a read */
#define arch_hostinfo_getc()    MMIO(R_HOSTINFO)
#define arch_bootargs_rewind()  (MMIO(R_BOOTARGS) = 0)  /* the emulator's boot arguments */
#define arch_bootargs_getc()    MMIO(R_BOOTARGS)
#define arch_memsize()          MMIO(R_MEMSZ)           /* RAM in trytes */
/* the firmware's struct bootinfo (<sys/boot.h>): the BIOS leaves it in page 0 */
#define arch_bootinfo()         ((struct bootinfo *)BOOTINFO_PA)
/* traps (step B4 makes these mtrap.c's) */
#define arch_trap_cause()       MMIO(R_ECAUSE)          /* an EXC_* */
#define arch_trap_value()       MMIO(R_EVAL)            /* the address, or the TRAP operand */
#define arch_trap_status()      MMIO(R_ESTAT)
/* the page table (step B5: pmap.c) */
#define arch_pt_load(pt)        (MMIO(R_PTBR) = (pt))   /* also flushes the TLB */
#define arch_pt_switch(pt)      (MMIO(R_PTLEN) = NPAGES, MMIO(R_PTBR) = (pt))
#define arch_pt_current()       MMIO(R_PTBR)
#define arch_tlb_flush()        (MMIO(R_PTBR) = MMIO(R_PTBR))
#define arch_pt_idle()          ((void)0)    /* the kernel runs on physical addresses */
#define arch_sync_icache()      ((void)0)    /* stores invalidate the decode cache */
#define arch_icache_check(h)    ((void)0)
/* harts (step B6: mcpu.c) */
#define arch_hartid()           MMIO(R_HARTID)
#define arch_nharts()           MMIO(R_NHARTS)
#define arch_ipi(h)             (MMIO(R_IPI) = (h))
/* start hart h on a kernel stack whose top is top: entry.tas's ap_entry
 * takes it from kstack_tops and goes on to ap_main */
/* kernel stacks per thread (entry.tas arch_switch): a context is 17
 * words, sp, fp, lr first; trap_entry takes the stack in kstack_tops[h],
 * the running thread's */
#define KCTX_WORDS 17
void arch_switch(long *from, long *to);
#define arch_kctx_init(ctx, top, entry) \
    ((ctx)[0] = (top), (ctx)[1] = 0, (ctx)[2] = (long)(entry))
#define arch_kstack_set(h, top) (kstack_tops[h] = (top))
#define arch_start_hart(h, top) \
    (kstack_tops[h] = (top), MMIO(R_HART_PC) = (long)ap_entry, MMIO(R_HART_START) = (h))
#define arch_cas(p, old, nw)    cas(p, old, nw)         /* the CAS instruction */
#define arch_wfi()              wfi()                   /* wait for an interrupt */
#define arch_halt(code)         halt_machine(code)      /* the emulator exits with code */
#define arch_set_frame(tf)      (MMIO(R_SCRATCH1) = (tf))   /* the frame trap_entry saves into */

/* ---- exceptions (ECAUSE) and interrupts (logical numbers) ---- */
#define EXC_SYSCALL 1
#define EXC_IRQ     2
#define EXC_PFLT_R  3
#define EXC_PFLT_W  4
#define EXC_ILLEGAL 5
#define EXC_DIV0    6
#define EXC_PRIV    7
#define EXC_ALIGN   8
#define IRQ_TIMER   1
#define IRQ_CON     2
#define IRQ_IPI     3
#define IRQ_NET     4
#define IRQ_POWER   5
#define IRQ_MAX     8

/* ---- memory ---- */
#define PAGE        2187
#define NPAGES      19683           /* user pages: PTLEN (3^9) */
#define PTFRAMES    27              /* page table frames per process */
#define USTACK_TOP  43046721L       /* 3^16: what a MOVI immediate reaches */
#define USTACK_MAX  (256 * PAGE)    /* stack may grow this far */
#define UTEXT       2187
#define INSN_ALIGN  WORD                /* an instruction is a word */
#define TEXT_UTF8   0                   /* a char holds a whole code point */
#define ESTAT_USER  12              /* mode U + IRQs on */
#define CORE_MACHINE 19683L         /* 3^9: trivm, in a core file's header (core.c) */
#define CORE_NREGS  27              /* registers in a core file's header: r0..r26 */

/* ---- the trap frame: struct proc's tf[], written and read by
 * entry.tas (docs/OS.md "Exceptions and the trap frame") ---- */
#define TF_WORDS    29              /* r0..r26, EPC, ESTAT */
#define TF_NREGS    27              /* r0..r26 */
#define TF_A1       1               /* r1: the first argument and the result */
#define TF_A2       2
#define TF_A3       3
#define TF_A4       4
#define TF_SP       24
#define TF_FP       25
#define TF_LR       26
#define TF_PC       27              /* EPC */
#define TF_ST       28              /* ESTAT */
#define TRAP_LEN    3               /* the TRAP instruction: a restart steps back by it */

/* the system call ABI (docs/OS.md): TRAP n gives n in EVAL, the
 * arguments are r1..r4 and the result goes to r1; a call that blocks
 * runs again from its TRAP (step B4; the frames are mtrap.c's) */
#define arch_sysno(val)         (val)
#define arch_sysarg(tf, n)      ((tf)[TF_A1 - 1 + (n)])     /* n = 1..4 */
#define arch_sysret(tf, r)      ((tf)[TF_A1] = (r))
#define arch_restart(tf)        ((tf)[TF_PC] = (tf)[TF_PC] - TRAP_LEN)
#define arch_unrestart(tf)      ((tf)[TF_PC] = (tf)[TF_PC] + TRAP_LEN)
#define arch_user_pc(tf)        ((tf)[TF_PC])

/* ---- harts ---- */
#define NCPU 8                      /* harts the kernel uses */
#define KSTACK_PAGES 16             /* kernel stack per hart */

/* entry.tas: the few things C cannot do (step B6: on trivm the harts
 * need no C of their own, so there is no mcpu.c) */
long cas(long *p, long old, long nw);
void wfi(void);
void halt_machine(long code);
void ap_entry(void);                /* where a started hart begins */
extern long kstack_tops[NCPU];      /* entry.tas reads it by HARTID */

/* no SD boot partition on this machine (/dev/mmcblk1p1, dev.c) */
#define arch_panic_reboot()             0L

/* one interrupt line, hart 0's: nothing to steer */
#define arch_irq_route(slot, hart) (-ENODEV)
#define arch_irq_row(i, irq, name, counts) 0
#define arch_irq_spread() ((void)0)
#endif
