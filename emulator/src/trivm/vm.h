/* vm.h - trivm machine state (ISA v2). */
#ifndef VM_H
#define VM_H

#include "../host.h"               /* first: on Windows, winsock2.h before windows.h */
#include "tri.h"
#include "isa.h"
#include <stdio.h>
#include <stdint.h>

#include <pthread.h>

#define MAXHARTS 27

/* predecoded instruction. The cache keeps it packed in one 64-bit word
 * (dc[], see cpu.c pack/unpack), so a hart never sees half of an entry
 * another hart is writing: shared text runs on several harts at once. */
typedef struct {
    int8_t  ok;              /* 1 = valid cache entry */
    int8_t  op, rd, rs1, rs2;
    int8_t  take[3], link;   /* branch condition */
    int64_t imm;             /* I: 12-trit, U/B: 17-trit */
} Dec;

typedef struct VM VM;

/* the machine: memory and devices, shared by the harts */
typedef struct Mach {
    int16_t  *mem;           /* tryte values, balanced */
    int64_t   memsz;         /* trytes */
    uint64_t *dc;            /* decode cache, memsz/3 packed entries */

    FILE   *blk;
    int64_t blk_size, blk_sect, blk_buf, blk_stat;
    uint64_t disk_rd, disk_wr;       /* sectors transferred */
    int64_t  hint_free, hint_nproc;  /* monitor hints from the OS */
    int      con_lf;                 /* CON_MODE 0: a newline is a bare line feed */
    struct Net *net;                 /* the NIC (net.c), NULL without -n */

    int      nharts;
    VM      *hart[MAXHARTS];
    pthread_t thread[MAXHARTS];
    int      threaded[MAXHARTS];     /* a host thread was started */
    int64_t  start_pc;               /* HART_PC, for the next HART_START */
    pthread_mutex_t dev;             /* the device registers */
    pthread_mutex_t amo;             /* CAS */
    int      exitcode;
} Mach;

/* one hart: registers, control registers, TLB, pending IRQs */
struct VM {
    int64_t r[27];
    int64_t pc;
    int     nz;              /* -1, 0, +1 */
    int     umode;           /* 1 = user mode */
    int     ie;              /* 1 = IRQs enabled */

    int16_t  *mem;           /* = m->mem, m->memsz, m->dc (kept here for speed) */
    int64_t   memsz;
    uint64_t *dc;
    Mach     *m;
    int       hartid;
    int       wake[2];       /* a wake pair (host_pair): an IPI or the machine stopping ends WFI */
    int       ipi;           /* set by other harts (atomic) */

    /* control registers */
    int64_t tvec, epc, ecause, eval, estat, scratch0, scratch1;
    int64_t ptbr, ptlen;
    int64_t tlb_tag[256], tlb_pte[256];   /* tag = page + 1, 0 = empty */
    /* the last page translated for fetch, read and write: user VA of
     * the page start -> physical (-1 = none); reset with the TLB */
    int64_t fva, fpa, rva, rpa, wva, wpa;

    int     pend[IRQ_N];     /* pending IRQ flags, index = irq number */
    int     anypend;

    int64_t tmr_ms;          /* timer period, 0 = off */
    double  next_tick;       /* ms */

    int      running;        /* cleared (atomic) when the machine stops */
    int      exitcode;
    uint64_t steps, usteps;          /* all / user-mode instructions */
    double   wait_ms;                /* time spent idle in WFI */
    int      trace;          /* print each instruction to stderr */
    int64_t  watch;          /* -W: log U-mode stores to this address (0 = off) */
    int64_t  wval;           /* -V: log U-mode word stores of this value (0 = off) */
    FILE    *kprof;          /* -K: sample (hart, pc) of supervisor mode every 997 steps */
    FILE    *prof;           /* -P: sample (ptbr, pc) of user mode every 997 steps */
    int      dbg;            /* any of trace, prof, watch, wval: the slow checks */
};

Mach *mach_new(int64_t mem_trytes, int nharts);
void  mach_free(Mach *m);
int   mach_run(Mach *m);                   /* hart 0 here, the rest on start; exit code */
void  mach_stop(Mach *m, int code);        /* every hart stops (HALT, a kernel fault) */
void  hart_start(Mach *m, int h, int64_t pc);
void  hart_wake(VM *vm);
int  vm_run(VM *vm);                       /* one hart until the machine stops */
int  vm_load_image(VM *vm, const char *path);

/* memory helpers (physical) */
static inline int64_t wrap27(int64_t v) { return tri_wrap(v); }
static inline int64_t wrap9(int64_t v)
{
    if (v >= -9841 && v <= 9841) return v;
    v %= P9;
    if (v > 9841) v -= P9;
    if (v < -9841) v += P9;
    return v;
}
static inline int64_t mem_rw(VM *vm, int64_t a)   /* word, a in range */
{
    return (int64_t)vm->mem[a] + (int64_t)vm->mem[a + 1] * P9 +
           (int64_t)vm->mem[a + 2] * P9 * P9;
}
void mem_ww(VM *vm, int64_t a, int64_t v);         /* word, a in range */
int64_t bct_to_val(bct w);
bct     val_to_bct(int64_t v);

/* devices (dev.c) */
int64_t dev_read(VM *vm, int64_t a);
void    dev_write(VM *vm, int64_t a, int64_t v);
void    dev_poll(VM *vm);
void    dev_wait(VM *vm);                  /* WFI: block until an irq */
double  clock_ms(void);
void    clock_boot(void);
int     blk_attach(Mach *m, const char *path);
void    con_init(void);
void    tlb_flush(VM *vm);

/* the NIC (net.c, docs/ISA.md "Network interface"). The gateway behind
 * it runs on a host thread of its own (slirp.c, tcp.c, docs/NET.md). */
int     net_attach(Mach *m);               /* -n: 0 = failed */
void    net_detach(Mach *m);
int64_t net_read(VM *vm, int64_t a);
void    net_write(VM *vm, int64_t a, int64_t v);
int     net_poll(VM *vm);                  /* hart 0: 1 = a frame was delivered */

/* crash.c */
void crash_load_symbols(const char *path);
void crash_report(VM *vm, int cause, int64_t val, int64_t pc, int panic);

/* monitor (mon.c) */
void mon_init(int enable);
void mon_exit(void);
void mon_tick(VM *vm, int force);
void mon_draw(VM *vm, int force);
void mon_lock(void);
void mon_unlock(void);
void mon_guest_char(int64_t c);
void mon_after_output(void);
int  mon_rows(void);
int  mon_cols(void);

#endif
