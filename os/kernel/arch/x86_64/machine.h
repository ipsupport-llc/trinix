/* machine.h - what the generic kernel knows about an x86-64 PC
 * (QEMU q35, Proxmox KVM; docs/PORT-X86-64.md). Only kernel.h
 * includes it, chosen by the compiler's machine macro (__x86_64__).
 *
 * The boot path (entry.tas): QEMU loads the kernel's ELF by its
 * Multiboot2 header at physical 1 MiB and enters the 32-bit stub,
 * which turns on long mode over boot page tables and jumps to the
 * kernel at its linked address. The kernel is linked at
 * RAM_BASE + 1 MiB: all of RAM is mapped there (2 MiB pages,
 * supervisor) in every address space, so a kernel pointer minus
 * RAM_BASE is the physical address, as on riscv64. User space is
 * [0, RAM_BASE). CPUs are counted in the ACPI MADT and started by
 * INIT-SIPI-SIPI (mtrap.c); a CPU's timer is its LAPIC timer, the
 * PIT only the clock. The
 * consoles the COM1 UART and the VGA text screen (vgacon.c), the
 * disk a virtio-blk or virtio-scsi PCI device (virtio.c, disk.c).
 * System calls are INT 0x80 in stage 1 (SYSCALL later):
 * the number in rax, arguments in rdi, rsi, rdx, r10, the result in
 * rax. Interrupts are enabled in user mode and off in the kernel;
 * the PIT and UART IRQs reach the kernel the polling way
 * (arch_irq_pending), as on the other machines. */
#ifndef MACHINE_H
#define MACHINE_H

/* ---- the data model ---- */
#define WORD        8               /* sizeof(long) */
typedef short refcnt_t;             /* a frame's reference count */
#define MAXFRAMES (1L << 22)       /* frames of RAM at most: 16 GiB of 4 KiB pages (mem.c) */

/* ---- names ---- */
#define MACHINE_NAME "x86_64"
#define CPU_MODEL   "x86-64 (QEMU, Proxmox KVM)"
#define FIRMWARE    "multiboot"
#define UNITS       "bytes"
#define UNIT_ABBR   "B"
#define OS_KIND     "a Unix-like OS on x86-64"   /* the boot logo */
#define OS_BANNER   "a Unix-like OS (x86_64)"    /* the first line of the log */

/* ---- addresses ----
 * RAM is physical from 0; the kernel's "physical" addresses (frame
 * numbers times PAGE, page table handles, va2pa) count from there.
 * The kernel sees all of RAM at RAM_BASE + pa (pmap.c), so P2V adds
 * the base, as on riscv64. */
#define RAM_BASE    0x80000000L
#define P2V(pa)     ((char *)((pa) + RAM_BASE))
#define V2P(va)     ((long)(va) - RAM_BASE)

/* ---- devices: the COM1 UART, the PIT, the CMOS clock and the
 * virtio disk, behind functions in mdev.c and disk.c ---- */
void x_cons_putc(long c);
long x_cons_getc(void);             /* 0 none, -1 end of input */
long x_disk_io(long op, long blk, char *buf);
long x_disk_blocks(void);
long x_disk_flush(void);
long x_clock_ms(void);
long x_epoch(void);
long x_entropy(void);
long x_memsize(void);
#define arch_cons_putc(c)       x_cons_putc(c)
#define arch_cons_getc()        x_cons_getc()
#define arch_cons_rows()        24L
#define arch_cons_cols()        80L
#define arch_cons_onlcr(on)     ((void)(on))
#define arch_clock_ms()         x_clock_ms()
#define arch_epoch()            x_epoch()
void x_set_epoch(long t);
#define arch_set_epoch(t)       x_set_epoch(t)    /* the RTC follows the wall clock (settimeofday, shutdown) */
#define DISK_READ               1
#define DISK_WRITE              (-1)
/* a block is one 4096-byte sector; buf is a kernel pointer */
#define arch_disk_io(op, blk, buf) x_disk_io((op), (blk), (char *)(buf))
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
#define arch_disk_blocks()      x_disk_blocks()
#define arch_disk_flush()       x_disk_flush()
#define arch_entropy()          x_entropy()
/* no retired-instruction counter without the PMU (the TSC counts
 * cycles, not instructions): cpuinfo says so rather than show cycles
 * as instructions */
#define arch_instret()          0L
#define arch_instret_available() 0
#define arch_uinstret_available() 0
#define arch_uinstret()         0L                      /* not counted apart */
#define arch_idle_ms()          0L                      /* not counted */
#define arch_mon_hint(nproc, nfree) ((void)(nproc), (void)(nfree))
#define arch_hostinfo_rewind()  ((void)0)
#define arch_hostinfo_getc()    0L
/* the Multiboot2 information (parsed in mtrap.c into struct bootinfo
 * and the argument line) */
struct bootinfo *x_bootinfo(void);
void x_bootargs_rewind(void);
long x_bootargs_getc(void);
#define arch_bootargs_rewind()  x_bootargs_rewind()
#define arch_bootargs_getc()    x_bootargs_getc()
#define arch_memsize()          x_memsize()
#define arch_bootinfo()         x_bootinfo()

/* the PIT timer and the UART: mtrap.c behind the polling model */
void arch_timer_start(long ms);
long arch_irq_pending(void);
void arch_irq_ack(long n);

/* traps: mtrap.c maps the vector entry.tas saved */
long arch_trap_cause(void);
long arch_trap_value(void);
#define arch_trap_status()      0L

/* the page table (pmap.c): pt is a PML4's physical address */
void arch_pt_load(long pt);                             /* CR3; flushes the TLB */
#define arch_pt_switch(pt)      arch_pt_load(pt)
long arch_pt_current(void);
#define arch_tlb_flush()        x_tlb_flush()
#define arch_pt_idle()          x_vm_ap()
/* x86-64 fetches what was written: no icache work */
#define arch_sync_icache()      ((void)0)
#define arch_icache_check(h)    ((void)(h))
void x_tlb_flush(void);
void x_vm_ap(void);

/* CPUs are numbered by APIC id (x_hartid); the MADT count must be
 * exactly the ids 0..n-1 or the machine runs on the boot CPU alone */
long x_hartid(void);
void x_ipi(long h);
void x_start_ap(long h, long top);
long x_kernel_pt(void);
/* the local APIC at its usual physical 0xFEE00000, in the MMIO
 * window pmap.c maps at 4 GiB for the top physical gigabyte */
#define LAPIC_BASE  0x13EE00000L
void x_halt(long code);
void x_set_frame(long tf);
#define arch_hartid()           x_hartid()
#define arch_nharts()           1L                      /* without struct bootinfo */
#define arch_ipi(h)             x_ipi(h)
#define arch_start_hart(h, top) x_start_ap((h), (top))
/* kernel stacks per thread (entry.tas arch_switch): a context is rsp
 * (as after the call returns), the resume address, rbx, rbp, r12-r15 -
 * what the System V convention preserves across a call. A new thread's
 * context resumes in entry.tas's trampoline, which calls the entry in
 * rbx (thread_start or kthread_entry) on the thread's stack. The
 * scheduler sets the TSS's rsp0 to the running thread's stack top, so
 * its traps land on its own stack. */
#define KCTX_WORDS 8
void arch_switch(long *from, long *to);
void x_kctx_tramp(void);
#define arch_kctx_init(ctx, top, entry) \
    ((ctx)[0] = (top), (ctx)[1] = (long)x_kctx_tramp, (ctx)[2] = (long)(entry), (ctx)[3] = 0, \
     (ctx)[4] = 0, (ctx)[5] = 0, (ctx)[6] = 0, (ctx)[7] = 0)
void x_kstack_set(long h, long top);
#define arch_kstack_set(h, top) x_kstack_set((h), (top))
#define arch_panic_reboot()             0L   /* seconds: kernel.panic; a VM is restarted by its host */
/* device interrupts come through the PIC to CPU 0: nothing to route
 * between CPUs yet (kernel.irq.* answers ENODEV, /proc/interrupts has
 * no device rows) */
#define arch_irq_route(slot, hart) (-ENODEV)
#define arch_irq_row(i, irq, name, counts) 0
#define arch_irq_spread() ((void)0)
#define arch_cas(p, old, nw)    cas(p, old, nw)         /* LOCK CMPXCHG */
#define arch_wfi()              x_wfi()
#define arch_halt(code)         x_halt(code)
#define arch_set_frame(tf)      x_set_frame(tf)         /* the frame trap_entry saves into */

/* ---- exceptions (the kernel's numbers; mtrap.c maps the vector) ---- */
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
#define USTACK_TOP  RAM_BASE            /* the kernel's RAM window is above */
#define USTACK_MAX  (2048 * PAGE)
#define UTEXT       0x10000L            /* user programs are linked here */
#define INSN_ALIGN  1                   /* an instruction's address: any byte */
#define TEXT_UTF8   1                   /* text is UTF-8 bytes: a character may be several chars */
#define CORE_MACHINE 62L                /* EM_X86_64, in a core file's header */
#define CORE_NREGS  16                  /* rax..r15 by encoding number */

/* ---- the trap frame (entry.tas): rax..r15 by encoding number, rip,
 * rflags, the SSE control word, then xmm0..xmm15 as two words each.
 * The kernel itself computes with xmm0 and xmm1, so all of them are
 * saved on every entry (no owner tracking, unlike riscv64). ---- */
#define TF_WORDS    51
#define TF_NREGS    16
#define TF_RAX      0
#define TF_RSP      4
#define TF_RDI      7
#define TF_PC       16                  /* rip */
#define TF_ST       17                  /* rflags */
#define TF_MXCSR    18
#define MXCSR_INIT  0x1f80L              /* every SIMD exception masked, round to nearest */
#define MXCSR_BITS  0xffffL                /* the rest are reserved: LDMXCSR faults on them */
#define TF_XMM      19                  /* xmm0..xmm15, two words each */
#define USER_RFLAGS 514L                /* interrupts on (IF), the reserved 1 */

/* the system call ABI: INT 0x80 with the number in rax, arguments in
 * rdi, rsi, rdx, r10, the result in rax. Trap entry leaves rip past
 * the INT, so a call that blocks steps back 2 bytes. */
#define arch_sysno(val)         (cur->tf[TF_RAX])
#define arch_sysarg(tf, n)      x_sysarg((tf), (n))     /* n = 1..4 */
#define arch_sysret(tf, r)      ((tf)[TF_RAX] = (r))
#define arch_restart(tf)        ((tf)[TF_PC] = (tf)[TF_PC] - 2)
#define arch_unrestart(tf)      ((tf)[TF_PC] = (tf)[TF_PC] + 2)
#define arch_user_pc(tf)        ((tf)[TF_PC])
long x_sysarg(long *tf, int n);

/* ---- CPUs ---- */
#define NCPU 8                          /* entry.tas's per-CPU tables */
#define KSTACK_PAGES 16                 /* per CPU (entry.tas's kstack for CPU 0) */

/* ---- the binary TFS (docs/OS.md "Disk layout"): 4096-byte blocks of
 * 8-byte words, its own magic ---- */
#define BWORDS      512
#define FS_MAGIC    0x39534654L         /* "TFS9" in its first bytes on disk (TFS8: names of 23) */

/* entry.tas */
long cas(long *p, long old, long nw);
void x_wfi(void);
long x_inb(long port);
void x_outb(long port, long v);
long x_inw(long port);
void x_outw(long port, long v);
long x_inl(long port);
void x_outl(long port, long v);
long x_rdtsc(void);
void x_movsb(void *to, void *from, long n);   /* REP MOVSB, forward */
void x_stosb(void *to, long v, long n);       /* REP STOSB */
void x_triple_fault(void);                     /* a reset when nothing else resets */
long x_cpuid1(void);
void x_cpuid(long leaf, long subleaf, unsigned *out);   /* out[0..3]: eax, ebx, ecx, edx */
long x_rdrand(long *ok);
void x_set_cr3(long v);
long x_get_cr3(void);
long x_get_cr2(void);
extern long x_mbinfo;                   /* the Multiboot2 information's physical address, 0 none */
extern long x_trap_vec, x_trap_err;     /* a kernel fault's vector and error (x_kfault) */
extern long x_trap_vecs[], x_trap_errs[];       /* per CPU: the trap it is serving */
extern long x_irq_wakes[];              /* per CPU: the IRQ vector that woke x_wfi, 0 none */
void x_irq_route(long pic_line);        /* a device's PIC line (0..15) becomes IRQ_NET */
void x_pic_unmask(long pic_line);       /* a PIC line wakes a CPU (the keyboard's IRQ1) */
void balloon_init(void);
void balloon_pressure(long need);
#define arch_frame_pressure(n) balloon_pressure(n)
extern char *reportable;
void frame_discarded(long f);
int frames_claim(long first, long count);
void x_screen_start(void);              /* vgacon.c: the VGA text screen and its PS/2 keyboard */
int x_ps2_poll(void);                   /* ps2kbd.c: typed bytes to the screen's terminal */
extern long x_kroot[];                  /* the kernel's own PML4 (pmap.c) */

#endif
