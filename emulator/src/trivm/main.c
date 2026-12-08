/* main.c - trivm host: load a boot image, attach a disk, run.
 * The exit status is the guest's HALT code (r1), 70 on a kernel fault. */
#include "vm.h"
#include "../slirp/nic.h"
#include <stdlib.h>
#include <string.h>

static VM *cur_vm;
static void dump_harts(void)
{
    nic_dump_request();                 /* the gateway writes its state too (nic.c) */
    if (!cur_vm) return;
    Mach *m = cur_vm->m;
    for (int h = 0; h < m->nharts; h++) {
        VM *v = m->hart[h];
        if (h && !m->threaded[h]) continue;
        fprintf(stderr, "\n[trivm: hart %d pc=%lld %s steps=%llu sp=%lld lr=%lld ie=%d pend=%d]\n",
                h, (long long)v->pc, v->umode ? "user" : "kernel",
                (unsigned long long)v->steps, (long long)v->r[24], (long long)v->r[26],
                v->ie, v->anypend);
    }
}

/* TRX image (docs/TOOLCHAIN.md): 8 header words, then text and data
 * words; each word is a little-endian u64 of BCT trits. */
static int rdw(FILE *f, int64_t *v)
{
    uint64_t w;
    if (fread(&w, 8, 1, f) != 1) return 0;
    *v = bct_to_val(w);
    return 1;
}

int vm_load_image(VM *vm, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    int64_t h[8];
    for (int i = 0; i < 8; i++)
        if (!rdw(f, &h[i])) { fclose(f); return -2; }
    if (h[0] != 4782969) { fclose(f); return -2; }
    int64_t segs[2][2] = { { h[2], h[3] }, { h[4], h[5] } };
    for (int s = 0; s < 2; s++)
        for (int64_t i = 0; i < segs[s][1]; i++) {
            int64_t a = segs[s][0] + i * 3, v;
            if (!rdw(f, &v) || a < 0 || a + 2 >= vm->memsz) { fclose(f); return -3; }
            mem_ww(vm, a, v);
        }
    fclose(f);
    vm->pc = h[1];
    return 0;
}

static void usage(const char *p)
{
    fprintf(stderr,
        "usage: %s [-m trytes] [-d disk.img] [-n] [-N h:g] [--tap IF] [--link DIR]... [-t] [-v] boot.tri\n"
        "       %s -m rv64 [options] program.elf  (the RV64 machine, docs/ISA-RV64.md)\n"
        "  -m N  RAM size in trytes (default 3^17 = 129140163)\n"
        "  -c N  harts (CPUs), default 1 or $TRIVM_CPUS; the kernel starts the others\n"
        "  -d F  attach disk image F\n"
        "  -t    trace every instruction to stderr\n"
        "  -W a  log every user-mode store to address a (pc, lr, caller)\n"
        "  -V v  log every user-mode word store of the value v\n"
        "  -B a  boot arguments for the kernel (\"single\": single-user mode)\n"
        "  -P f  profile: write a sampled \"ptbr pc\" line every 997 user steps to f\n"
        "  -K f  kernel profile: a sampled \"hart pc lr\" line every 997 supervisor steps\n"
        "  -v    print step count on exit\n"
        "  -q    no status line\n"
        "  -s M  kernel symbols (tld -M map) for crash reports\n"
        "  -n    a network card, with the host's network behind it (docs/NET.md):\n"
        "        the guest is 10.0.2.15, 10.0.2.2 is the host, 10.0.2.3 is DNS\n"
        "        ($TRIVM_DNS=ip:port overrides the host's resolver)\n"
        "  -N h:g forward the host's 127.0.0.1:h (0: a free port, written to $TRIVM_FORWARDS) to the guest's TCP port g\n"
        "        (repeatable; implies -n)\n", p, p);
}

/* the ternary machine; ../main.c sends -m rv64 elsewhere */
int trivm_main(int argc, char **argv)
{
    int64_t mem = 129140163;                 /* 3^17 */
    int ncpu = getenv("TRIVM_CPUS") ? atoi(getenv("TRIVM_CPUS")) : 1;
    const char *img = NULL, *disk = NULL;
    int trace = 0, verbose = 0, quiet = 0, net = 0;
    long long watch = 0, wval = 0;
    FILE *prof = 0, *kprof = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-m") && i + 1 < argc) mem = atoll(argv[++i]);
        else if (!strcmp(argv[i], "-c") && i + 1 < argc) ncpu = atoi(argv[++i]);
        else if ((!strcmp(argv[i], "-d") || !strcmp(argv[i], "-b")) && i + 1 < argc) disk = argv[++i];
        else if (!strcmp(argv[i], "-t")) trace = 1;
        else if (!strcmp(argv[i], "-W") && i + 1 < argc) watch = atoll(argv[++i]);
        else if (!strcmp(argv[i], "-V") && i + 1 < argc) wval = atoll(argv[++i]);
        else if (!strcmp(argv[i], "-P") && i + 1 < argc) prof = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "-K") && i + 1 < argc) kprof = fopen(argv[++i], "w");
        else if (!strcmp(argv[i], "-B") && i + 1 < argc) { extern const char *boot_args; boot_args = argv[++i]; }
        else if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-q")) quiet = 1;
        else if (!strcmp(argv[i], "-s") && i + 1 < argc) crash_load_symbols(argv[++i]);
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
        else if (argv[i][0] == '-') { usage(argv[0]); return 64; }
        else img = argv[i];
    }
    if (!img) { usage(argv[0]); return 64; }

    /* raw: the guest does its own echo and line editing, and gets ^C
     * itself; Ctrl-] (dev.c) quits the emulator */
    host_tty_raw(1, mon_exit);
    con_init();
    clock_ms();
    if (!host_tty_is_raw()) atexit(mon_exit);
    mon_init(!quiet && !trace);
    for (;;) {                         /* exit code 254 = reboot */
        Mach *m = mach_new(mem, ncpu);
        for (int h = 0; h < m->nharts; h++) {
            VM *vm = m->hart[h];
            vm->trace = trace;
            vm->watch = watch;
            vm->wval = wval;
            vm->prof = prof;
            vm->kprof = kprof;
            vm->dbg = trace || prof || kprof || watch || wval;
        }
        VM *vm = m->hart[0];
        cur_vm = vm;
        host_on_dump(dump_harts);
        if (disk && !blk_attach(m, disk)) {
            fprintf(stderr, "trivm: cannot open disk %s\n", disk);
            return 66;
        }
        if (net && !net_attach(m)) {
            fprintf(stderr, "trivm: cannot start the network\n");
            return 69;
        }
        int rc = vm_load_image(vm, img);
        if (rc) { fprintf(stderr, "trivm: bad image %s (%d)\n", img, rc); return 66; }
        clock_boot();
        rc = mach_run(m);
        if (verbose) {
            unsigned long long steps = 0;
            for (int h = 0; h < m->nharts; h++) steps += m->hart[h]->steps;
            fprintf(stderr, "[halt: code=%d steps=%llu pc=%lld]\n", rc, steps, (long long)vm->pc);
            if (m->nharts > 1)
                for (int h = 0; h < m->nharts; h++)
                    fprintf(stderr, "[hart %d: steps=%llu]\n", h, (unsigned long long)m->hart[h]->steps);
        }
        cur_vm = 0;
        net_detach(m);
        mach_free(m);
        if (rc != 254) return rc;
        host_rearm_power();
        printf("\n[trivm: reboot]\n");
    }
}
