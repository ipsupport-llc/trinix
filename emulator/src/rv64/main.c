/* main.c - `trivm -m rv64`: the RV64 machine. Load a static ELF64 by
 * its program headers, put the boot information at the top of RAM and
 * start every hart (-c N) in M mode at e_entry with a0 = its hart id,
 * a1 = the boot information, as harts come out of reset on a board: a
 * firmware parks all but hart 0. One host thread per hart.
 * docs/ISA-RV64.md is the contract. */
#include "rv64.h"
#include "../disk.h"
#include "../slirp/nic.h"
#include <stdlib.h>
#include <time.h>
/* struct bootinfo as an LP64 kernel sees it: its longs are 64 bits,
 * also where the host's are not (Windows) */
#define long int64_t
#include "boot.h"                      /* os/include/sys/boot.h, on the -iquote path */
#undef long

extern const char *boot_args;            /* ../dev.c, -B */

static uint64_t le(const uint8_t *p, int n)
{
    uint64_t v = 0;
    for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

/* 0 ok; the lowest and highest byte loaded go to lo, hi */
static int load_elf(RV *rv, const char *path, uint64_t *entry, uint64_t *lo, uint64_t *hi)   /* rv: hart 0, for RAM */
{
    FILE *f = fopen(path, "rb");
    uint8_t h[64], ph[56];
    if (!f) return -1;
    if (fread(h, 64, 1, f) != 1 || memcmp(h, "\177ELF", 4) || h[4] != 2 || h[5] != 1 ||
        le(h + 18, 2) != 243 || le(h + 16, 2) != 2) { fclose(f); return -2; }
    uint64_t phoff = le(h + 32, 8), phentsize = le(h + 54, 2), phnum = le(h + 56, 2);
    *entry = le(h + 24, 8);
    *lo = ~0ULL;
    *hi = 0;
    for (uint64_t i = 0; i < phnum; i++) {
        if (fseeko(f, (off_t)(phoff + i * phentsize), SEEK_SET) || fread(ph, 56, 1, f) != 1) { fclose(f); return -2; }
        if (le(ph, 4) != 1) continue;                      /* PT_LOAD */
        uint64_t off = le(ph + 8, 8), pa = le(ph + 24, 8), fsz = le(ph + 32, 8), msz = le(ph + 40, 8);
        if (fsz > msz) { fclose(f); return -2; }
        if (!msz) continue;
        uint8_t *p = msz <= rv->ramsz ? rv_ram(rv, pa, msz) : NULL;
        if (!p) { fclose(f); return -3; }
        memset(p, 0, msz);
        if (fsz && (fseeko(f, (off_t)off, SEEK_SET) || fread(p, fsz, 1, f) != 1)) { fclose(f); return -2; }
        if (pa < *lo) *lo = pa;
        if (pa + msz > *hi) *hi = pa + msz;
    }
    fclose(f);
    return 0;
}

/* struct bootinfo as the kernel of an LP64 machine sees it: 8-byte
 * longs (int64_t here, see the include), 1-byte chars, natural
 * alignment, as the host lays out the same fields */
static void bootinfo(RV *rv, uint64_t at)
{
    Machine *m = rv->m;
    struct bootinfo bi;
    memset(&bi, 0, sizeof bi);
    bi.magic = BI_MAGIC;
    bi.version = BI_VERSION;
    bi.size = sizeof bi;
    bi.memsz = (int64_t)rv->ramsz;
    bi.nharts = m->nharts;
    bi.con_tty = host_in_tty();
    bi.disk_blocks = (int64_t)m->disk_sects;
    bi.rtc = (int64_t)time(NULL);
    bi.timer = 1;
    bi.entropy = 1;
    bi.nic = m->net != NULL;
    bi.mac_lo = (int64_t)nic_read(m->net, NIC_MACLO);
    bi.mac_hi = (int64_t)nic_read(m->net, NIC_MACHI);
    bi.slot = -1;
    snprintf(bi.args, sizeof bi.args, "%s", boot_args);
    memcpy(rv_ram(rv, at, sizeof bi), &bi, sizeof bi);
}

/* kill -USR1: where every hart is (a hung guest), on stderr */
static Machine *cur_m;

static void dump_harts(void)
{
    nic_dump_request();                 /* the gateway writes its state too (nic.c) */
    Machine *m = cur_m;
    if (!m) return;
    for (int h = 0; h < m->nharts; h++) {
        RV *r = m->hart[h];
        fprintf(stderr, "\n[trivm: hart %d priv=%d pc=0x%llx steps=%llu wait_ms=%.0f mip=0x%llx mie=0x%llx ra=0x%llx sp=0x%llx"
                " scause=0x%llx sepc=0x%llx stval=0x%llx mstatus=0x%llx]\n",
                h, r->priv, (unsigned long long)r->pc, (unsigned long long)r->steps, r->wait_ms,
                (unsigned long long)rv_mip(r), (unsigned long long)r->mie,
                (unsigned long long)r->x[1], (unsigned long long)r->x[2],
                (unsigned long long)r->scause, (unsigned long long)r->sepc,
                (unsigned long long)r->stval, (unsigned long long)r->mstatus);
    }
    /* the device IRQs (hart 0's): set until the kernel writes IACK */
    fprintf(stderr, "[trivm: irq_con=%d irq_net=%d]\n", (int)m->irq_con, (int)m->irq_net);
}

static void *hart_thread(void *arg)
{
    rv_run(arg);
    return NULL;
}

static void usage(void)
{
    fprintf(stderr,
        "usage: trivm -m rv64 [options] program.elf\n"
        "  --ram N          RAM in MiB at 0x80000000 (default 128)\n"
        "  --host-calls     ECALL from M mode is a host call (the default)\n"
        "  --no-host-calls  ECALL from M mode traps, as on a real machine\n"
        "  -c N             N harts (1..8, default 1), each a host thread\n"
        "  -d F             attach disk image F (4096-byte sectors)\n"
        "  -n               attach the user-mode Ethernet card\n"
        "  -N H:G           enable networking and forward host port H (0: a free one, written to $TRIVM_FORWARDS) to guest port G\n"
        "  --tap IF         card 0 on the Linux TAP device IF instead of the user-mode gateway\n"
        "  --link DIR       one more Ethernet card, on the hub DIR shared with other emulators (up to 3)\n"
        "  -B a             boot arguments (struct bootinfo, BOOTARGS)\n"
        "  -t               trace every instruction to stderr\n"
        "  -v               print the exit code and instruction count on exit\n");
}

int rv64_main(int argc, char **argv)
{
    uint64_t ram = 128;
    const char *prog = NULL, *disk = NULL;
    int hostcalls = 1, trace = 0, verbose = 0, net = 0, nharts = 1;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-m") && i + 1 < argc) { if (strcmp(argv[++i], "rv64")) { usage(); return 64; } }
        else if (!strcmp(argv[i], "--ram") && i + 1 < argc) ram = strtoull(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--host-calls")) hostcalls = 1;
        else if (!strcmp(argv[i], "--no-host-calls")) hostcalls = 0;
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) disk = argv[++i];
        else if (!strcmp(argv[i], "-B") && i + 1 < argc) boot_args = argv[++i];
        else if (!strcmp(argv[i], "-n")) { nic_gateway_arg(); net = 1; }
        else if (!strcmp(argv[i], "--link") && i + 1 < argc) {
            if (!nic_link_arg(argv[++i])) {
                fprintf(stderr, "trivm: --link: at most %d links, on a POSIX host, with a short path\n", NIC_MAX - 1);
                return 64;
            }
            net = 1;
        }
        else if (!strcmp(argv[i], "--tap") && i + 1 < argc) {
            if (!nic_tap_arg(argv[++i])) {
                fprintf(stderr, "trivm: --tap is for Linux hosts\n");
                return 64;
            }
            net = 1;
        }
        else if (!strcmp(argv[i], "-N") && i + 1 < argc) {
            if (!nic_forward_arg(argv[++i])) {
                fprintf(stderr, "trivm: bad -N %s (hostport:guestport)\n", argv[i]);
                return 64;
            }
            net = 1;
        }
        else if (!strcmp(argv[i], "-t")) trace = 1;
        else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-q")) ;
        else if (!strcmp(argv[i], "-c") && i + 1 < argc) {
            nharts = atoi(argv[++i]);
            if (nharts < 1 || nharts > RV_MAXHARTS) { fprintf(stderr, "trivm: -c takes 1..%d harts\n", RV_MAXHARTS); return 64; }
        }
        else if (argv[i][0] == '-' || prog) { usage(); return 64; }
        else prog = argv[i];
    }
    if (!prog || ram < 1 || ram > 65536) { usage(); return 64; }
    /* a raw console for an OS (a disk, or no host calls): keys go to the
     * guest as typed, not through the host terminal's line editing,
     * which would erase bytes, not characters, and wait for Return */
    if (!hostcalls || disk) host_tty_raw(0, NULL);   /* the kernel's console does its own echo and editing */
    rv_con_init(host_tty_is_raw());
    rv_mtime();                                        /* the clock starts before any hart */
    for (;;) {                                         /* POWER 254 = reboot */
        Machine *m = calloc(1, sizeof *m);
        m->ramsz = ram << 20;
        m->ram = calloc(1, m->ramsz);
        if (!m->ram) { fprintf(stderr, "trivm: no memory for %llu MiB\n", (unsigned long long)ram); return 70; }
        m->nharts = nharts;
        pthread_mutex_init(&m->dev, NULL);
        for (int h = 0; h < nharts; h++) {
            RV *rv = calloc(1, sizeof *rv);
            rv->m = m;
            rv->hartid = h;
            rv->ram = m->ram;
            rv->ramsz = m->ramsz;
            rv->hostcalls = hostcalls;
            rv->trace = trace;
            rv->wake[0] = rv->wake[1] = -1;
            if (nharts > 1) host_pair(rv->wake);
            m->hart[h] = rv;
        }
        RV *rv = m->hart[0];
        if (disk) {
            m->disk = disk_open(disk);
            if (!m->disk) { fprintf(stderr, "trivm: cannot open disk %s\n", disk); return 66; }
            fseeko(m->disk, 0, SEEK_END);
            m->disk_sects = (uint64_t)ftello(m->disk) / DISK_SECT;
        }
        uint64_t entry, lo, hi, bi = RAM_BASE + m->ramsz - 4096;
        int rc = load_elf(rv, prog, &entry, &lo, &hi);
        if (!rc && hi > bi) rc = -4;
        if (rc) {
            fprintf(stderr, "trivm: bad program %s (%s)\n", prog,
                    rc == -1 ? "cannot open" : rc == -2 ? "not a static RV64 ELF executable" :
                    rc == -3 ? "a segment outside RAM" : "a segment over the boot information page");
            return 66;
        }
        if (net && !rv_net_attach(m)) {
            fprintf(stderr, "trivm: cannot start the network gateway\n");
            return 70;
        }
        bootinfo(rv, bi);
        rv_clock_boot();
        for (int h = 0; h < nharts; h++) {             /* every hart at the entry: a0 = hart, a1 = boot info */
            RV *r = m->hart[h];
            rv_reset(r);
            r->pc = entry;
            r->x[10] = (uint64_t)h;
            r->x[11] = bi;
        }
        m->running = 1;
        cur_m = m;
        host_on_dump(dump_harts);
        pthread_t th[RV_MAXHARTS];
        for (int h = 1; h < nharts; h++)
            if (pthread_create(&th[h], NULL, hart_thread, m->hart[h])) {
                fprintf(stderr, "trivm: cannot start hart %d\n", h);
                return 70;
            }
        rv_run(rv);                                    /* hart 0 on this thread */
        rv_stop(rv, m->exitcode);                      /* ends the others (no-op if stopped already) */
        for (int h = 1; h < nharts; h++) pthread_join(th[h], NULL);
        if (verbose) {
            unsigned long long steps = 0;
            for (int h = 0; h < nharts; h++) steps += m->hart[h]->steps;
            fprintf(stderr, "[halt: code=%d a0=%lld steps=%llu pc=0x%llx]\n", m->exitcode, (long long)rv->x[10],
                    steps, (unsigned long long)rv->pc);
            if (nharts > 1)
                for (int h = 0; h < nharts; h++)
                    fprintf(stderr, "[hart %d: steps=%llu]\n", h, (unsigned long long)m->hart[h]->steps);
        }
        cur_m = NULL;
        rc = m->exitcode;
        int reboot = m->reboot;
        nic_close(m->net);
        disk_close(m->disk);                           /* flushed: the guest halted or reboots */
        for (int h = 0; h < nharts; h++) {
            host_pair_close(m->hart[h]->wake);
            free(m->hart[h]);
        }
        pthread_mutex_destroy(&m->dev);
        free(m->ram);
        free(m);
        if (!reboot) return rc;
        host_rearm_power();
        printf("\n[trivm: reboot]\n");
    }
}
