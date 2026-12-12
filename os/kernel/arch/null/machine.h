/* machine.h - no machine: what the generic kernel needs from an arch,
 * with values of an ordinary LP64 machine, for the clang syntax check
 * only (tests/arch/clang.sh defines __trinix_archcheck__; docs/ARCH.md
 * step 0.2). Nothing runs with it. A generic file that uses a name not
 * declared here depends on trivm by accident. */
#ifndef MACHINE_H
#define MACHINE_H

/* ---- the data model ---- */
#define WORD        8               /* sizeof(long) */
typedef short refcnt_t;             /* a frame's reference count: 127 is too few */

/* ---- names ---- */
#define MACHINE_NAME "null"
#define CPU_MODEL   "none"
#define FIRMWARE    "firmware"
#define UNITS       "bytes"
#define UNIT_ABBR   "B"
#define OS_KIND     "a Unix-like OS"
#define OS_BANNER   "a Unix-like OS"

/* ---- addresses ---- */
char *P2V(long pa);
long V2P(void *va);

/* ---- devices, traps, the page table, harts ----
 * As functions here; trivm's machine.h has the meaning of each. No
 * register names: a generic file that still names one fails the check. */
void arch_cons_putc(long c);
long arch_cons_getc(void);
long arch_cons_rows(void);
long arch_cons_cols(void);
void arch_cons_onlcr(long on);
long arch_clock_ms(void);
long arch_epoch(void);
#define arch_set_epoch(t)       ((void)(t))
void arch_timer_start(long ms);
long arch_irq_pending(void);
void arch_irq_ack(long n);
#define DISK_READ 0
#define DISK_WRITE 1
long arch_disk_io(long op, long blk, void *buf);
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
long arch_disk_blocks(void);
long arch_disk_flush(void);
long arch_entropy(void);
long arch_instret(void);
long arch_uinstret(void);
long arch_idle_ms(void);
void arch_mon_hint(long nproc, long nfree);
void arch_bootargs_rewind(void);
long arch_bootargs_getc(void);
long arch_memsize(void);
struct bootinfo *arch_bootinfo(void);
long arch_trap_cause(void);
long arch_trap_value(void);
long arch_trap_status(void);
void arch_pt_load(long pt);
void arch_pt_switch(long pt);
long arch_pt_current(void);
void arch_tlb_flush(void);
void arch_pt_idle(void);
void arch_sync_icache(void);
void arch_icache_check(long h);
long arch_hartid(void);
long arch_nharts(void);
void arch_ipi(long h);
void arch_start_hart(long h, long stack_top);
long arch_cas(long *p, long old, long nw);
void arch_wfi(void);
void arch_halt(long code);
void arch_set_frame(long tf);

/* ---- exceptions and interrupts ---- */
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
#define PAGE        4096
#define USTACK_TOP  0x40000000L
#define USTACK_MAX  (256 * PAGE)
#define UTEXT       0x10000
#define INSN_ALIGN  4                   /* an instruction's alignment */
#define TEXT_UTF8   1

/* ---- the trap frame and the system call ABI ---- */
#define TF_WORDS    34
#define CORE_MACHINE 243L
#define CORE_NREGS  32
long arch_sysno(long val);
long arch_sysarg(long *tf, int n);
void arch_sysret(long *tf, long r);
void arch_restart(long *tf);
void arch_unrestart(long *tf);
long arch_user_pc(long *tf);

/* ---- harts ---- */
#define NCPU 8
#define KSTACK_PAGES 4
#define KCTX_WORDS 14
void arch_switch(long *from, long *to);
#define arch_kctx_init(ctx, top, entry) ((ctx)[0] = (top), (ctx)[1] = 0, (ctx)[2] = (long)(entry))
#define arch_kstack_set(h, top)         ((void)(h), (void)(top))

/* no SD boot partition on this machine (/dev/mmcblk1p1, dev.c) */
#define arch_panic_reboot()             0L

/* one interrupt line, hart 0's: nothing to steer */
#define arch_irq_route(slot, hart) (-ENODEV)
#define arch_irq_row(i, irq, name, counts) 0
#define arch_irq_spread() ((void)0)
#endif
