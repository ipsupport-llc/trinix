/* rv64.h - trivm's RV64 machine: up to RV_MAXHARTS RV64IMAFD harts
 * (one host thread each) with M, S and U modes, Sv39, a CLINT for every
 * hart, the device window and host calls. A Machine holds what the harts
 * share (RAM, the devices); an RV is one hart.
 * The contract is docs/ISA-RV64.md; keep the two in step. */
#ifndef RV64_H
#define RV64_H

#include "../host.h"               /* first: on Windows, winsock2.h before windows.h */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <pthread.h>

#define RAM_BASE   0x80000000ULL
#define CLINT_BASE 0x02000000ULL
#define CLINT_SIZE 0x10000ULL
#define DEV_BASE   0x10000000ULL     /* trivm's device registers, 8 bytes each */
#define DEV_SIZE   0x1000ULL
#define DISK_SECT  4096              /* bytes per disk sector */
#define MTIME_HZ   10000000ULL       /* mtime ticks per second */

enum { PRV_U = 0, PRV_S = 1, PRV_M = 3 };

/* exception causes */
enum {
    EXC_IMISALIGN = 0, EXC_IFAULT = 1, EXC_ILLEGAL = 2, EXC_BREAK = 3,
    EXC_LMISALIGN = 4, EXC_LFAULT = 5, EXC_SMISALIGN = 6, EXC_SFAULT = 7,
    EXC_ECALL_U = 8, EXC_ECALL_S = 9, EXC_ECALL_M = 11,
    EXC_IPAGE = 12, EXC_LPAGE = 13, EXC_SPAGE = 15
};
/* interrupt numbers (bits of mip/mie) */
enum { IRQ_SSI = 1, IRQ_MSI = 3, IRQ_STI = 5, IRQ_MTI = 7, IRQ_SEI = 9, IRQ_MEI = 11 };

/* mstatus bits */
#define MS_SIE   (1ULL << 1)
#define MS_MIE   (1ULL << 3)
#define MS_SPIE  (1ULL << 5)
#define MS_MPIE  (1ULL << 7)
#define MS_SPP   (1ULL << 8)
#define MS_MPP   (3ULL << 11)
#define MS_FS    (3ULL << 13)     /* Off, Initial, Clean, Dirty */
#define MS_MPRV  (1ULL << 17)
#define MS_SUM   (1ULL << 18)
#define MS_MXR   (1ULL << 19)
#define MS_TVM   (1ULL << 20)
#define MS_TW    (1ULL << 21)
#define MS_TSR   (1ULL << 22)
#define MS_UXL   (2ULL << 32)
#define MS_SXL   (2ULL << 34)
#define MS_SD    (1ULL << 63)     /* read only: FS is Dirty */

/* access kinds for the MMU */
enum { ACC_FETCH = 0, ACC_LOAD = 1, ACC_STORE = 2 };

#define TLB_N 256
#define RV_MAXHARTS 8

/* what the harts share; the devices (console, disk, NIC registers, the
 * IRQ lines, the index registers) are used under dev */
typedef struct Machine {
    uint8_t *ram;
    uint64_t ramsz;
    int      nharts;
    struct RV *hart[RV_MAXHARTS];
    pthread_mutex_t dev;
    FILE    *disk;
    uint64_t disk_sects;
    struct Net *net;                 /* NULL without -n */
    int      irq_power;              /* host power button (device IRQ 5, to hart 0) */
    int      irq_net;                /* receive complete (device IRQ 4, to hart 0) */
    int      irq_con;                /* console input pending (device IRQ 2, to hart 0) */
    int      con_lf;                 /* CON_MODE 0: a newline is a bare line feed */
    uint64_t boot_idx, host_idx;
    int      running, exitcode, reboot;   /* running: atomic; 0 stops every hart */
} Machine;

typedef struct RV {
    uint64_t x[32];
    uint64_t f[32];                  /* F and D: a single is NaN-boxed */
    uint32_t fflags, frm;            /* fcsr */
    uint64_t pc;
    int      priv;
    Machine *m;
    int      hartid;
    int      wake[2];                /* a wake pair (host_pair): another hart's msip, or the stop, ends a WFI */
    uint8_t *ram;                    /* m's, here for the fast paths */
    uint64_t ramsz;

    /* CSRs */
    uint64_t mstatus, medeleg, mideleg, mie, mip_sw;
    uint64_t mtvec, mscratch, mepc, mcause, mtval, mcounteren, menvcfg;
    uint64_t stvec, sscratch, sepc, scause, stval, satp, scounteren;
    uint64_t pmpcfg[16], pmpaddr[64];
    uint64_t instret_off;            /* minstret = steps before this one + instret_off */

    /* derived from priv, satp and mstatus (rv_mode_changed) */
    int ixlate, dxlate, dpriv;
    /* the last fetch page: virtual page (1 = none) -> host pointer to it */
    uint64_t fpage;
    uint8_t *fhost;
    struct { uint64_t tag, pa; uint32_t pte; } tlb[TLB_N];   /* tag = vpn + 1 */

    uint64_t resv;                   /* LR reservation: address + 1, 0 = none */
    uint64_t resv_val;               /* the value LR read: SC stores only if memory still holds it */

    /* CLINT and Sstc (msip: atomic, other harts write it) */
    uint64_t mtimecmp, stimecmp, msip;
    uint64_t mip_hw;                 /* MTIP, STIP, MSIP, SEIP from devices (rv_poll) */
    int      countdown;              /* instructions until the next rv_poll */

    /* the disk's registers as this hart wrote them (the disk is m's) */
    uint64_t blk_sect, blk_buf;
    int64_t  blk_stat;
    int      hostcalls;

    uint64_t steps;
    double   wait_ms;
    int      trace;
} RV;

/* exec.c */
void rv_run(RV *rv);

/* fpu.c */
int  rv_fp(RV *rv, uint32_t insn);   /* 0 ok, -1 trapped, 1 illegal */

/* csr.c */
void rv_reset(RV *rv);
void rv_exception(RV *rv, uint64_t cause, uint64_t tval);
int  rv_check_irq(RV *rv);           /* 1 = an interrupt was taken */
void rv_mode_changed(RV *rv);
int  rv_csr(RV *rv, uint32_t insn);  /* Zicsr instruction; 0 ok, -1 trapped */
int  rv_system(RV *rv, uint32_t insn);   /* ECALL, EBREAK, xRET, WFI, SFENCE.VMA */
uint64_t rv_mip(RV *rv);

/* mmu.c */
void rv_tlb_flush(RV *rv);
int  rv_translate(RV *rv, uint64_t va, int acc, uint64_t *pa);   /* 0 ok, else cause */
int  rv_load_slow(RV *rv, uint64_t va, int size, uint64_t *v);
int  rv_store_slow(RV *rv, uint64_t va, int size, uint64_t v);
int  rv_fetch_slow(RV *rv, uint32_t *insn);
int  rv_amo_addr(RV *rv, uint64_t va, int size, uint8_t **p);   /* LR, SC, AMO */

/* dev.c */
uint64_t rv_mtime(void);
void     rv_clock_boot(void);
int  rv_mmio_read(RV *rv, uint64_t pa, int size, uint64_t *v);   /* 0 ok */
int  rv_mmio_write(RV *rv, uint64_t pa, int size, uint64_t v);
void rv_poll(RV *rv);
void rv_wfi(RV *rv);
void rv_hostcall(RV *rv);
void rv_stop(RV *rv, int code);
void rv_con_init(int raw);
int rv_net_attach(Machine *m);
void rv_hart_wake(RV *rv);
static inline int rv_running(RV *rv) { return __atomic_load_n(&rv->m->running, __ATOMIC_ACQUIRE); }

/* fast paths: physical RAM and the untranslated case */
static inline uint8_t *rv_ram(RV *rv, uint64_t pa, uint64_t size)
{
    uint64_t o = pa - RAM_BASE;
    return o < rv->ramsz && rv->ramsz - o >= size ? rv->ram + o : NULL;
}

static inline int rv_load(RV *rv, uint64_t va, int size, uint64_t *v)
{
    if (!rv->dxlate) {
        uint8_t *p = rv_ram(rv, va, size);
        if (p) { *v = 0; memcpy(v, p, (size_t)size); return 0; }
    }
    return rv_load_slow(rv, va, size, v);
}

static inline int rv_store(RV *rv, uint64_t va, int size, uint64_t v)
{
    if (!rv->dxlate) {
        uint8_t *p = rv_ram(rv, va, size);
        if (p) { memcpy(p, &v, (size_t)size); return 0; }
    }
    return rv_store_slow(rv, va, size, v);
}

#endif
