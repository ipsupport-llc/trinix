/* machine.h - the RV64 kernel interface (docs/ARCH-PORT.md and
 * docs/BOARDS.md). Only kernel.h
 * includes it, chosen by the compiler's machine macro (__riscv).
 *
 * The boot path (entry.tas): the firmware (os/boot/riscv64) starts the
 * kernel's ELF in S mode at 0x80000000 and stays resident to answer SBI
 * calls, as OpenSBI does on a board; the kernel starts the other harts
 * through it (mtrap.c). Booted by the emulator itself (no firmware) it
 * starts in M mode, delegates the traps and the supervisor interrupts,
 * turns on Sstc and drops into S mode, with one hart. The standard SBI
 * Image enters S mode at image.tas and reads the FDT. Both use Sv39. */
#ifndef MACHINE_H
#define MACHINE_H

/* ---- the data model ---- */
#define WORD        8               /* sizeof(long) */
typedef short refcnt_t;             /* a frame's reference count */
#define MAXFRAMES (1L << 22)       /* frames of RAM at most: 16 GiB of 4 KiB pages (mem.c) */

/* ---- names ---- */
#define MACHINE_NAME "riscv64"
#define CPU_MODEL   "RV64IMAFD (trivm's RV64 core)"
#define FIRMWARE    "trivm-rv64"
#define arch_firmware()         (rv_board ? "SBI" : FIRMWARE)
int arch_irq_route(int slot, int hart);   /* board.c: a device slot's interrupt to a hart */
int arch_irq_row(int i, long *irq, char **name, long *counts);
void arch_irq_spread(void);              /* a hart came online: route again */
#define UNITS       "bytes"
#define UNIT_ABBR   "B"
#define OS_KIND     "a Unix-like OS on RISC-V"   /* the boot logo */
#define OS_BANNER   "a Unix-like OS (riscv64)"   /* the first line of the log */

/* ---- addresses ----
 * RAM starts at RAM_BASE. The kernel's "physical" addresses (frame
 * numbers times PAGE, page table handles, va2pa) count from there, so
 * frame 0 is the first page of RAM, as on trivm. RAM is identity-mapped
 * in Sv39 (pmap.c), so P2V adds the physical base to a frame offset. */
extern long rv_ram_base;
extern int rv_board;
#define RAM_BASE    rv_ram_base
#define P2V(pa)     ((char *)((pa) + RAM_BASE))
#define V2P(va)     ((long)(va) - RAM_BASE)

/* ---- devices: trivm's register -k at IO_BASE + 8k (docs/ISA-RV64.md).
 * The kernel maps them at their own address in every page table (a
 * 2 MiB page below the user's stack top), so the same pointers work
 * before and after paging is on. */
#define IO_BASE     0x10000000L
#define MMIO(k)     (*(volatile long *)(IO_BASE + 8 * (k)))
#define R_CON_OUT   1
#define R_CON_STAT  2
#define R_CON_IN    3
#define R_CON_ROWS  4
#define R_CON_COLS  5
#define R_CON_MODE  7
#define R_BLK_CMD   10
#define R_BLK_SECT  11
#define R_BLK_BUF   12
#define R_BLK_STAT  13
#define R_BLK_SIZE  14
#define R_IPEND     21
#define R_IACK      22
#define R_MEMSZ     30
#define R_CLOCK     61
#define R_RTC       62
#define R_INSTRET   63
#define R_IDLEMS    65
#define R_HOSTINFO  66
#define R_BOOTARGS  67
#define R_ENTROPY   68
#define R_POWER     90

void arch_cons_putc(int c);
long arch_cons_getc(void);                     /* 0 none, -1 end of input */
void arch_cons_onlcr(int on);
#define arch_cons_rows()        (rv_board ? 0L : MMIO(R_CON_ROWS))
#define arch_cons_cols()        (rv_board ? 0L : MMIO(R_CON_COLS))
long arch_clock_ms(void);
#define arch_epoch()            (rv_board ? 0L : MMIO(R_RTC))
#define arch_set_epoch(t)       ((void)(t))   /* no clock to write back */
#define DISK_READ               1
#define DISK_WRITE              (-1)
long arch_disk_io(long op, long blk, void *buf);
long arch_disk_iov_max(void);                              /* board.c: pages one root request takes (0: none) */
long arch_disk_iov(long op, long blk, long n, void **pages);
long arch_disk_start(long op, long blk, long n, void **pages); /* the root's request started: a tag, or -1 */
long arch_disk_finish(long tag);                            /* waited for: 0 or -1 */
int arch_gpio_present(void);                                /* board.c: the pin header's GPIO (gpio(4)) */
long arch_gpio_ioctl(long req, long va);
int arch_i2c_present(long minor);                           /* board.c: /dev/i2c0, /dev/i2c5 (i2c(4)) */
long arch_i2c_ioctl(long minor, long req, long va);
int arch_pwm_present(void);                                 /* board.c: /dev/pwm (pwm(4)) */
long arch_pwm_ioctl(long req, long va);
int arch_spi_present(void);                                 /* board.c: /dev/spi0 (spi(4)) */
long arch_spi_ioctl(long req, long va);
int arch_crypto_present(void);                              /* jhcrypto.c: /dev/crypto (crypto(4)) */
long arch_crypto_ioctl(long owner, long req, long va);  /* owner: the open file, for the hash */
void arch_crypto_close(long owner);
long arch_disk_blocks(void);
long rv_sd_blocks(void);
int rv_root_on_disk(void);
#define arch_external_slot()    (rv_root_on_disk())   /* U-Boot loaded the Image from the root disk's FAT partition, SD or NVMe */
long arch_disk_flush(void);
#define arch_panic_reboot()             (rv_board ? 10L : 0L)   /* seconds: kernel.panic */
#define arch_entropy()          (rv_board ? 0L : MMIO(R_ENTROPY))
const char *rv_random_seed(unsigned int *key);
void rv_random_report(void);
int rv_random_mix(unsigned int *key);
#define arch_random_seed(key)   rv_random_seed(key)
#define arch_random_mix(key)    rv_random_mix(key)
long arch_instret(void);
int rv_instret_available(void);
void rv_cpuinfo_hart(int h);
#define arch_cpuinfo_per_hart() rv_board
#define arch_kbd_ioctl(req, va) rv_kbd_ioctl(req, va)   /* usbkbd.c: keyboard layouts */
long rv_kbd_ioctl(long req, long va);
#define arch_cpuinfo_hart(h)    rv_cpuinfo_hart(h)
#define arch_instret_available() (!rv_board || rv_instret_available())
#define arch_uinstret_available() (!rv_board)
#define arch_uinstret()         0L                      /* not counted apart */
#define arch_idle_ms()          (rv_board ? 0L : MMIO(R_IDLEMS))
#define arch_mon_hint(nproc, nfree) ((void)(nproc), (void)(nfree))
#define arch_hostinfo_rewind()  (MMIO(R_HOSTINFO) = 0)
#define arch_hostinfo_getc()    MMIO(R_HOSTINFO)
#define arch_bootargs_rewind()  (MMIO(R_BOOTARGS) = 0)
#define arch_bootargs_getc()    MMIO(R_BOOTARGS)
#define arch_memsize()          MMIO(R_MEMSZ)
/* the emulator leaves struct bootinfo at the start of RAM's last page;
 * entry.tas keeps the address it got in a1 */
extern long rv_bootinfo;
#define arch_bootinfo()         ((struct bootinfo *)rv_bootinfo)
#define arch_mem_reserve()      rv_mem_reserve()
void rv_mem_reserve(void);

/* the timer (Sstc or SBI TIME) and device IRQs: mtrap.c */
void arch_timer_start(long ms);
long arch_irq_pending(void);
void arch_irq_ack(long n);

/* traps: mtrap.c reads scause and stval (saved by entry.tas) */
long arch_trap_cause(void);
long arch_trap_value(void);
#define arch_trap_status()      0L

/* the page table (pmap.c): pt is a root table's physical address */
void arch_pt_load(long pt);                             /* satp; flushes the TLB */
#define arch_pt_switch(pt)      arch_pt_load(pt)
long arch_pt_current(void);
#define arch_tlb_flush()        rv_sfence()
#define arch_tlb_remote(mask)   rv_tlb_remote(mask)
int rv_tlb_remote(long mask);
/* an idle hart runs on the kernel's own table: the kernel works through
 * paging here, and the last process's table may be freed meanwhile */
#define arch_pt_idle()          rv_vm_ap()
/* a module's code was just copied in: the next fetch sees it (FENCE.I;
 * the other harts do not run it before mod_init returns) */
/* code written (a module): this hart fences now, the others when they
 * next take the big lock (arch_icache_check); an address space loaded
 * (exec, a switch, a migration) fences too, in arch_pt_load */
#define arch_sync_icache()      rv_sync_icache()
#define arch_icache_check(h)    rv_icache_check(h)
void rv_fence_i(void);
void rv_copy64(void *to, const void *from, long blocks);
unsigned long rv_csum64(const void *p, long words);  /* entry.tas: one's complement sum, end-around carry */    /* entry.tas: blocks of 64 bytes, aligned */
void rv_copy_shift(void *to, const void *from, long words, int sh, unsigned long lo);
void rv_sync_icache(void);
void rv_icache_check(long h);
void rv_vm_ap(void);

/* harts: tp holds the id in the kernel; starting and waking them go
 * through SBI (mtrap.c), which only the firmware answers */
#define arch_hartid()           rv_tp()
#define arch_nharts()           1L                      /* without struct bootinfo */
#define ARCH_HARTS_NEED_SBI     1                       /* bootinfo.c: no firmware, one hart */
#define arch_ipi(h)             rv_ipi(h)
#define arch_start_hart(h, top) rv_start_hart(h, top)
/* kernel stacks per thread (entry.tas arch_switch): a context is sp,
 * s0, ra, s1..s11; trap_entry takes the stack in rv_harts[2h], which the
 * scheduler sets to the running thread's */
#define KCTX_WORDS 14
void arch_switch(long *from, long *to);
#define arch_kctx_init(ctx, top, entry) \
    ((ctx)[0] = (top), (ctx)[1] = 0, (ctx)[2] = (long)(entry))
extern long rv_harts[];
#define arch_kstack_set(h, top) (rv_harts[2 * (h)] = (top))
#define arch_cas(p, old, nw)    cas(p, old, nw)         /* LR/SC */
#define arch_wfi()              wfi()
void arch_halt(long code);
void arch_heartbeat_tick(long now, long load);
void arch_heartbeat_set(void);
void rv_park_check(long hart);
void rv_sd_start(void);
int rv_usb_start(const char *args);
void rv_cpu_clock_start(const char *bootargs);   /* pmic.c: the CPU rail and PLL0 (cpumhz=1500) */
void rv_fb_start(const char *args);              /* fbcon.c: the HDMI text console (also in board.h) */
int rv_nvme_attach(int domain, long bar, long size);   /* nvme.c: pci.c's driver table */
void rv_devices_start(const char *args);
void rv_root_start(void);                        /* board.c: root=NAME's disk, before fs_init */         /* board.c: the board's devices, in order */
void rv_thermal_start(void);           /* thermal.c: the temperature sensor, the CPU clock */
void rv_sd_check(void);
int rv_stalled(long now);               /* sdroot.c: why the watchdog goes unfed */
#define arch_set_frame(tf)      rv_set_frame(tf)        /* the frame trap_entry saves into, and the hart */
void rv_ipi(long h);
void rv_start_hart(long h, long top);
void rv_set_frame(long tf);

/* ---- exceptions (the kernel's numbers; mtrap.c maps scause) ---- */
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
#define USTACK_TOP  0x10000000L         /* below the device window */
#define USTACK_MAX  (2048 * PAGE)
#define UTEXT       0x10000L            /* user programs are linked here */
#define INSN_ALIGN  4                   /* an instruction's address: 4-byte aligned, not 8 */
#define TEXT_UTF8   1                   /* text is UTF-8 bytes: a character may be several chars */
#define CORE_MACHINE 243L               /* EM_RISCV, in a core file's header */
#define CORE_NREGS  65                  /* x0..x31, f0..f31, fcsr */

/* ---- the trap frame: x0..x31, sepc, sstatus, fcsr, f0..f31
 * (entry.tas; the f registers are saved when sstatus.FS is Dirty) ---- */
#define TF_WORDS    67
#define TF_NREGS    32
#define TF_RA       1
#define TF_SP       2
#define TF_A0       10
#define TF_A7       17
#define TF_PC       32                  /* sepc */
#define TF_ST       33                  /* sstatus */
#define TF_FCSR     34
#define TF_F0       35                  /* f0..f31 */
#define SSTATUS_SPIE 32L                /* user mode with interrupts on, after SRET */
#define SSTATUS_FS_INITIAL 8192L        /* FS: the f registers are on, as reset */
#define SSTATUS_FS_CLEAN 16384L         /* FS: on, and the frame holds their values */

/* the system call ABI: ECALL with the number in a7, arguments in
 * a0..a3, the result in a0. entry.tas moves sepc past the ECALL, so a
 * call that blocks steps back 4 bytes to run it again. */
#define arch_sysno(val)         (cur->tf[TF_A7])
#define arch_sysarg(tf, n)      ((tf)[TF_A0 - 1 + (n)])     /* n = 1..4 */
#define arch_sysret(tf, r)      ((tf)[TF_A0] = (r))
#define arch_restart(tf)        ((tf)[TF_PC] = (tf)[TF_PC] - 4)
#define arch_unrestart(tf)      ((tf)[TF_PC] = (tf)[TF_PC] + 4)
#define arch_user_pc(tf)        ((tf)[TF_PC])

/* ---- harts ---- */
#define NCPU 8                          /* entry.tas's rv_harts and rv_fp_owner */
#define KSTACK_PAGES 16                 /* per hart (entry.tas's kstack for hart 0): exec's frames are big */

/* ---- the binary TFS (docs/OS.md "Disk layout"): 4096-byte blocks of
 * 8-byte words, its own magic ---- */
#define BWORDS      512
#define FS_MAGIC    0x39534654L         /* "TFS9" in its first bytes on disk (TFS8: names of 23) */

/* entry.tas */
long cas(long *p, long old, long nw);
void wfi(void);
void rv_sfence(void);
void rv_set_sscratch(long tf);
long rv_csr_satp(void);
void rv_set_satp(long v);
long rv_time(void);
void rv_set_stimecmp(long t);
long rv_scause(void);
long rv_stval(void);
long rv_sepc(void);
long rv_sip(void);
int rv_irq_diag(int row, char **label, char **desc, long *counts);   /* /proc/interrupts' PLIC rows */
long rv_tp(void);

/* /proc/bus on the PCIe/USB path */
void rv_proc_pci(void);
void rv_proc_usb(void);
#define arch_bus_pci() rv_proc_pci()
#define arch_bus_usb() rv_proc_usb()

#endif
