/* bootinfo.c - what the firmware told the kernel (struct bootinfo in
 * <sys/boot.h>), shown in the boot log, /proc/bootinfo and the sysctls
 * kernel.bootslot and kernel.bootok, and the boot block's side of a
 * good start: init writes kernel.bootok once the system is up, and a
 * kernel slot on trial becomes good. */
#include "kernel.h"
#include <sys/boot.h>
#ifdef arch_external_slot
#include "version.h"
#endif

#ifndef arch_firmware
#define arch_firmware() FIRMWARE
#endif

static struct bootinfo bi;
static int have_bi;            /* the firmware left a valid structure */
static int boot_ok;            /* kernel.bootok was written this boot */

/* copy the firmware's structure (on trivm out of page 0); first thing
 * at boot, while nothing else has touched memory. Without one (an older
 * BIOS) the machine itself is asked for the size of memory, the harts
 * and the boot arguments; nothing else in the kernel asks. */
void bootinfo_init(void)
{
    struct bootinfo *b = arch_bootinfo();
    if (b->magic == BI_MAGIC && b->version == BI_VERSION && b->size == sizeof(struct bootinfo)) {
        kmemcpy((char *)&bi, (char *)b, sizeof bi);
        have_bi = 1;
    } else {
        bi.memsz = arch_memsize();
        bi.nharts = arch_nharts();
        arch_bootargs_rewind();
        for (int i = 0; i < 127; i++) {
            long c = arch_bootargs_getc();
            if (c <= 0) break;
            bi.args[i] = (char)c;
        }
    }
    bi.args[127] = 0;
    bi.build[17] = 0;
#ifdef ARCH_HARTS_NEED_SBI
    if (!bi.sbi) bi.nharts = 1;      /* the other harts start only through the firmware */
#endif
}

long bootinfo_memsz(void) { return bi.memsz; }
long bootinfo_nharts(void) { return bi.nharts; }

/* RAM the firmware keeps (real addresses), size 0: none */
void bootinfo_resv(long *base, long *size) { *base = bi.resv_base; *size = bi.resv_size; }

static char *why[] = { "", "its checksum failed", "it never reached a good start" };

void bootinfo_log(void)
{
    if (!have_bi) { kprintf("  firmware: no boot information (an older BIOS)\n"); return; }
    kprintf("  firmware: %s %ld.%02ld, %ld " UNITS ", %ld hart(s), disk %ld blocks%s%s\n",
            arch_firmware(), bi.firmware / 100, bi.firmware % 100, bi.memsz, bi.nharts, bi.disk_blocks,
            bi.nic ? ", nic" : "", bi.entropy ? ", entropy" : "");
    if (bi.slot < 0) {
        if (bi.bootfmt != BB_VERSION)
            kprintf("  boot: the only kernel (an old boot block; tfs upgrade makes slots A and B)\n");
    }
    else {
        kprintf("  boot: slot %c, generation %ld", (int)('A' + bi.slot), bi.gen);
        if (bi.build[0]) kprintf(", %s", bi.build);
        if (bi.chosen) kprintf(", picked in the boot menu");
        if (bi.tries) kprintf(", new kernel: try %ld of %ld", bi.tries, bi.maxtries);
        kprintf("\n");
    }
    if (bi.fallback > 0 && bi.fallback < 3)
        kprintf("  boot: slot %c failed (%s); running slot %c\n", (int)('A' + bi.failed), why[bi.fallback], (int)('A' + bi.slot));
}

/* the boot arguments (into dst, n trytes) */
void bootinfo_args(char *dst, long n)
{
    safestrcpy(dst, bi.args, n);
}

char *bootinfo_slot(void) { return !have_bi || bi.slot < 0 ? "-" : bi.slot ? "B" : "A"; }
long bootinfo_slotnum(void) { return !have_bi || bi.slot < 0 ? -1 : bi.slot; }
long bootinfo_ok(void) { return boot_ok; }

/* On the board U-Boot selects the Image (from the SD's or the NVMe
 * drive's FAT partition). Use the slot with the same build ID to select
 * its base tree, preferring the active slot. */
void bootinfo_match_external_slot(long *bb)
{
#ifdef arch_external_slot
    if (!have_bi || bi.slot >= 0 || !arch_external_slot()) return;
    static const char build[] = TRINIX_BUILD;
    for (long i = 0; i < 2; i++) {
        long s = i == 0 ? bb[BB_ACTIVE] == 1 : bb[BB_ACTIVE] != 1;
        long *sl = bb + BB_SLOT + s * BB_SLOTW;
        if (sl[SL_STATE] != SLOT_GOOD && sl[SL_STATE] != SLOT_TRIAL) continue;
        long n = 0, spaces = 0;
        while (n < SL_BUILDN - 1 && build[n] && !(build[n] == ' ' && ++spaces == 2) &&
               sl[SL_BUILD + n] == build[n]) n++;
        if (sl[SL_BUILD + n] || (n < SL_BUILDN - 1 && build[n] && spaces < 2)) continue;
        bi.slot = s;
        bi.active = bb[BB_ACTIVE];
        bi.ksum = sl[SL_SUM];
        bi.gen = sl[SL_GEN];
        kprintf("  boot partition's Image matches slot %c\n", (int)('A' + s));
        return;
    }
#else
    (void)bb;
#endif
}

/* kernel.bootok = 1 (init, once the system is up): when this boot was a
 * try of a newly installed kernel, that slot becomes good and the tries
 * counter is cleared, so the BIOS keeps booting it */
void bootinfo_confirm(void)
{
    if (boot_ok) return;
    boot_ok = 1;
    if (!have_bi || bi.slot < 0) return;
    struct buf *b = bread(0);
    long *w = b->data, *sl = w + BB_SLOT + bi.slot * BB_SLOTW;
    if (w[0] == BB_MAGIC && w[BB_VER] == BB_VERSION && w[BB_ACTIVE] == bi.slot &&
        sl[SL_STATE] == SLOT_TRIAL && sl[SL_SUM] == bi.ksum) {
        sl[SL_STATE] = SLOT_GOOD;
        w[BB_TRIES] = 0;
        bwrite(b);
        kprintf("boot: slot %c reached a good start: it is good now\n", (int)('A' + bi.slot));
    }
    brelse(b);
}

/* ---- /proc/bootinfo ---- */

static char *ob;
static long on, omax;

static void o_s(char *s) { while (*s && on < omax) ob[on++] = *s++; }

static void o_n(long v)
{
    char t[30];
    int i = 0;
    if (v < 0) { o_s("-"); v = -v; }
    do { t[i++] = (char)('0' + v % 10); v = v / 10; } while (v);
    while (i > 0 && on < omax) ob[on++] = t[--i];
}

static void o_k(char *k)
{
    o_s(k);
    for (long n = kstrlen(k); n < 13; n++) o_s(" ");
    o_s(": ");
}

static void o_kn(char *k, long v) { o_k(k); o_n(v); o_s("\n"); }
static void o_ks(char *k, char *v) { o_k(k); o_s(v); o_s("\n"); }
static void o_slot(long s) { char c[2]; c[0] = (char)('A' + s); c[1] = 0; o_s(c); }

long bootinfo_text(char *buf, long max)
{
    ob = buf;
    on = 0;
    omax = max;
    if (!have_bi) { o_s("none: the firmware left no boot information\n"); return on; }
    o_k("firmware"); o_s(MACHINE_NAME " "); o_s(arch_firmware()); o_s(" "); o_n(bi.firmware / 100); o_s(".");
    o_n(bi.firmware / 10 % 10); o_n(bi.firmware % 10); o_s("\n");
    o_k("memory"); o_n(bi.memsz); o_s(" " UNITS "\n");
    o_kn("harts", bi.nharts);
    o_ks("console", bi.con_tty ? "terminal" : "pipe or file");
    o_k("disk"); if (bi.disk_blocks) { o_n(bi.disk_blocks); o_s(" blocks\n"); } else o_s("none\n");
    o_ks("nic", bi.nic ? "yes" : "no");
    o_ks("rtc", bi.rtc > 0 ? "yes" : "no");
    o_ks("timer", bi.timer ? "yes" : "no");
    o_ks("entropy", bi.entropy ? "yes" : "no");
    o_ks("boot block", bi.bootfmt == BB_VERSION ? "slots A and B" : "one kernel (old format)");
    if (bi.slot >= 0) {
        o_k("slot"); o_slot(bi.slot); o_s("\n");
        o_k("active"); o_slot(bi.active); o_s("\n");
        o_kn("generation", bi.gen);
        if (bi.build[0]) o_ks("build", bi.build);
        o_kn("checksum", bi.ksum);
        o_k("tries");
        if (bi.tries) { o_n(bi.tries); o_s(" of "); o_n(bi.maxtries); o_s("\n"); } else o_s("-\n");
        o_k("fallback");
        if (bi.fallback > 0 && bi.fallback < 3) { o_s("from slot "); o_slot(bi.failed); o_s(": "); o_s(why[bi.fallback]); o_s("\n"); }
        else o_s("none\n");
        o_ks("picked", bi.chosen ? "in the boot menu" : "default");
    }
    o_kn("kernel words", bi.kwords);
    o_ks("bootargs", bi.args);
    o_ks("confirmed", boot_ok ? "yes" : "no");
    return on;
}
