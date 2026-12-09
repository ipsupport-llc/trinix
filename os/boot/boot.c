/* boot.c - the boot program every machine's firmware shares
 * (docs/OS.md "Boot", docs/ARCH-PORT.md "The rule for every port"):
 * read the boot block (disk block 0, <sys/boot.h>), pick the kernel
 * slot - the active one, unless a freshly installed kernel has used up
 * its tries or a kernel fails its checksum, then the other one - offer
 * the boot menu, load the kernel, fill struct bootinfo and start it.
 *
 * The menu: on a terminal the firmware waits a second for Esc (any
 * other key boots at once). It does not wait when the console is a pipe
 * or a file (tests, scripts), nor when input is already waiting: that
 * input belongs to the system. The boot argument bootwait=N waits N
 * seconds anyway (0: never).
 *
 * The machine's firmware (os/boot/MACHINE/bios.c) includes this file
 * after defining:
 *   REG(k)          device register k (docs/ISA.md "Device registers")
 *   BW              words in a disk block
 *   BI              its struct bootinfo
 *   FW_NAME, FW_VERSION, MEM_UNIT   for the banner and bootinfo
 *   idle()          wait a little (for a key or the clock)
 *   wait_begin(), wait_end()   around a timed wait for Esc
 *   load_image(sl)  load slot sl's kernel; 1 when it is in place
 *   handoff(entry)  start the kernel
 * It runs on physical addresses with IRQs off; no libc, and no bit
 * operations (trc compiles it for trivm too). */

#define CON_OUT   1
#define CON_STAT  2
#define CON_IN    3
#define CON_TTY   6
#define BLK_CMD   10
#define BLK_SECT  11
#define BLK_BUF   12
#define BLK_STAT  13
#define BLK_SIZE  14
#define IRQ_CON   2
#define MEMSZ     30
#define NHARTS    53
#define CLOCK     61
#define RTC       62
#define BOOTARGS  67
#define ENTROPY   68
#define NET_MACLO 80
#define NET_MACHI 81
#define NET_STAT  87
#define ESC 27

static long bb[BW];            /* the boot block */
static char *args;             /* BI->args */
static long pushback = -1;     /* a key read ahead */

/* ---- console ---- */

static void cputc(long c) { REG(CON_OUT) = c; }
static void cputs(char *s) { while (*s) cputc(*s++); }

static void cputn(long v)
{
    char b[30];
    int i = 0;
    if (v < 0) { cputc('-'); v = -v; }
    do { b[i++] = (char)('0' + v % 10); v = v / 10; } while (v);
    while (i > 0) cputc(b[--i]);
}

/* Leave the power event pending for the kernel and end a menu wait.
 * An already consumed console event can still be ahead of it. */
static int power_waiting(void)
{
    long n = REG(IPEND);
    if (n == IRQ_CON && REG(CON_STAT) <= 0) {
        REG(IACK) = IRQ_CON;
        n = REG(IPEND);
    }
    return n == IRQ_POWER;
}

static long getkey(void)
{
    long c;
    if (pushback >= 0) { c = pushback; pushback = -1; return c; }
    for (;;) {
        long st = REG(CON_STAT);
        if (st > 0) return REG(CON_IN);
        if (st < 0 || power_waiting()) return -1;
        idle();
    }
}

/* after a menu key: drop a newline that is already waiting (a line
 * typed into a pipe), keep anything else for the next getkey */
static void drop_eol(void)
{
    if (pushback < 0 && REG(CON_STAT) > 0) {
        long c = REG(CON_IN);
        if (c != '\n' && c != '\r') pushback = c;
    }
}

/* wait up to ms for a key: 1 for Esc, 0 for any other key or none */
static int wait_esc(long ms)
{
    long t0 = REG(CLOCK);
    int esc = 0;
    wait_begin();
    while (REG(CLOCK) - t0 < ms) {
        long st = REG(CON_STAT);
        if (st > 0) { esc = REG(CON_IN) == ESC; break; }
        if (st < 0 || power_waiting()) break;
        idle();
    }
    wait_end();
    return esc;
}

/* ---- disk and boot block ---- */

static int disk_io(long blk, long addr, long cmd)
{
    REG(BLK_SECT) = blk;
    REG(BLK_BUF) = addr;
    REG(BLK_CMD) = cmd;
    return REG(BLK_STAT) == 0;
}

static void write_bb(void)
{
    if (!disk_io(0, (long)bb, -1)) cputs("  (cannot write the boot block)\n");
}

static long *slot(long s) { return bb + BB_SLOT + s * BB_SLOTW; }

/* make slot s the active one; words 1..5 mirror it for old readers */
static void set_active(long s)
{
    long *sl = slot(s);
    bb[BB_ACTIVE] = s;
    bb[BB_START] = sl[SL_START];
    bb[BB_BLOCKS] = sl[SL_BLOCKS];
    bb[BB_WORDS] = sl[SL_WORDS];
    bb[BB_LOAD] = sl[SL_LOAD];
    bb[BB_ENTRY] = sl[SL_ENTRY];
}

/* load slot s and check its sum: 1 when it is good to run */
static int load(long s)
{
    long *sl = slot(s);
    if (sl[SL_WORDS] <= 0 || sl[SL_WORDS] > sl[SL_BLOCKS] * BW) return 0;
    return load_image(sl);
}

/* the sum of n words at w */
static long words_sum(long *w, long n)
{
    long ab[2];
    ab[0] = 0;
    ab[1] = 0;
    boot_sum_step(ab, w, n);
    return boot_sum_end(ab);
}

static char *state_name(long st)
{
    return st == SLOT_GOOD ? "good" : st == SLOT_TRIAL ? "trial" : st == SLOT_BAD ? "bad" : "empty";
}

/* "slot A: good, gen 2, #812 7f26fd0, 168840 words (active)" */
static void show_slot(long s, int check)
{
    long *sl = slot(s);
    cputs("slot ");
    cputc('A' + s);
    cputs(": ");
    cputs(state_name(sl[SL_STATE]));
    if (sl[SL_WORDS] > 0) {
        cputs(", gen ");
        cputn(sl[SL_GEN]);
        if (sl[SL_BUILD]) {
            cputs(", ");
            for (int k = 0; k < SL_BUILDN && sl[SL_BUILD + k]; k++) cputc(sl[SL_BUILD + k]);
        }
        cputs(", ");
        cputn(sl[SL_WORDS]);
        cputs(" words");
        if (sl[SL_STATE] == SLOT_TRIAL && s == bb[BB_ACTIVE]) {
            cputs(", tried ");
            cputn(bb[BB_TRIES]);
            cputs(" of ");
            cputn(bb[BB_MAXTRIES]);
        }
        if (check) cputs(load(s) ? ", checksum ok" : ", CHECKSUM BAD");
    }
    if (s == bb[BB_ACTIVE]) cputs(" (active)");
}

/* ---- boot arguments ---- */

static long slen(char *s) { long n = 0; while (s[n]) n++; return n; }

/* where the word t starts in args (t ending in '=' matches a prefix), -1 */
static long arg_find(char *t)
{
    long n = slen(t);
    for (long i = 0; args[i]; i++) {
        if (i > 0 && args[i - 1] != ' ') continue;
        long k = 0;
        while (k < n && args[i + k] == t[k]) k++;
        if (k == n && (t[n - 1] == '=' || args[i + n] == 0 || args[i + n] == ' ')) return i;
    }
    return -1;
}

/* the number after "name=", or def */
static long arg_num(char *t, long def)
{
    long i = arg_find(t), v = 0;
    if (i < 0) return def;
    for (i = i + slen(t); args[i] >= '0' && args[i] <= '9'; i++) v = v * 10 + args[i] - '0';
    return v;
}

/* add the word t to args, or take it out */
static void arg_toggle(char *t)
{
    long i = arg_find(t), n = slen(t), k;
    if (i >= 0) {
        long j = i + n;
        while (args[j] == ' ') j++;
        for (k = i; args[j]; ) args[k++] = args[j++];
        while (k > 0 && args[k - 1] == ' ') k--;
        args[k] = 0;
        return;
    }
    k = slen(args);
    if (k + n + 1 > 126) return;
    if (k) args[k++] = ' ';
    for (long m = 0; m < n; m++) args[k++] = t[m];
    args[k] = 0;
}

/* edit the line: typing appends, Backspace erases, ^U clears, Enter ends */
static void edit(void)
{
    long n = slen(args);
    cputs("boot arguments (^U clears): ");
    cputs(args);
    for (;;) {
        long c = getkey();
        if (c == -1 || c == '\r' || c == '\n') break;
        if ((c == 127 || c == 8 || c == 21) && n > 0) {
            do { args[--n] = 0; cputs("\b \b"); } while (c == 21 && n > 0);
            continue;
        }
        if (c < ' ' || n >= 126) continue;
        args[n++] = (char)c;
        args[n] = 0;
        cputc(c);
    }
    cputc('\n');
}

/* ---- the menu: returns the slot picked for this boot, or -1 ---- */

static long menu(void)
{
    long pick = -1;
    for (;;) {
        cputs("\nboot menu\n");
        for (long s = 0; s < 2; s++) {
            cputs("  ");
            cputc('a' + s);
            cputs("      ");
            show_slot(s, 1);
            if (pick == s) cputs("  <- this boot");
            cputc('\n');
        }
        cputs("  s      single user: ");
        cputs(arg_find("single") >= 0 ? "on\n" : "off\n");
        cputs("  e      boot arguments: \"");
        cputs(args);
        cputs("\"\n  Enter  boot ");
        if (pick < 0) cputs("the active slot\n> ");
        else { cputs("slot "); cputc('A' + pick); cputs("\n> "); }
        long c = getkey();
        if (c == -1 || c == '\r' || c == '\n') { cputc('\n'); return pick; }
        cputc(c);
        cputc('\n');
        drop_eol();
        if (c == 'a' || c == 'A' || c == 'b' || c == 'B') {
            long s = c == 'a' || c == 'A' ? 0 : 1;
            if (slot(s)[SL_WORDS] > 0) pick = s;
            else cputs("that slot is empty\n");
        }
        else if (c == 's' || c == 'S') arg_toggle("single");
        else if (c == 'e' || c == 'E') edit();
    }
}

/* ---- boot ---- */

static void probe(void)
{
    BI->magic = BI_MAGIC;
    BI->version = BI_VERSION;
    BI->size = sizeof(struct bootinfo);
    BI->firmware = FW_VERSION;
    BI->memsz = REG(MEMSZ);
    BI->nharts = REG(NHARTS);
    BI->con_tty = REG(CON_TTY) > 0;
    BI->disk_blocks = REG(BLK_SIZE);
    BI->nic = REG(NET_STAT) != 0;
    if (BI->nic) { BI->mac_lo = REG(NET_MACLO); BI->mac_hi = REG(NET_MACHI); }
    BI->timer = 1;                      /* every machine has a timer and CLOCK */
    BI->entropy = REG(ENTROPY) != 0 || REG(ENTROPY) != 0;
    BI->slot = -1;
    REG(BOOTARGS) = 0;
    for (int i = 0; i < 127; i++) {
        long c = REG(BOOTARGS);
        if (c <= 0) break;
        args[i] = (char)c;
    }
    REG(BOOTARGS) = 0;                 /* the index back at the start for other readers */
}

static void banner(void)
{
    cputs(FW_NAME);
    cputs("\n  memory ");
    cputn(BI->memsz);
    cputs(MEM_UNIT);
    cputn(BI->nharts);
    cputs(BI->nharts == 1 ? " hart\n  devices: console" : " harts\n  devices: console");
    if (BI->disk_blocks) { cputs(", disk ("); cputn(BI->disk_blocks); cputs(" blocks)"); }
    cputs(", timer");
    if (REG(RTC) > 0) cputs(", rtc");
    if (BI->entropy) cputs(", entropy");
    if (BI->nic) cputs(", nic");
    cputc('\n');
}

static long fail(char *m)
{
    cputs(m);
    cputc('\n');
    return 1;
}

/* fill in what the boot block says and start the kernel */
static void start(long entry)
{
    BI->active = bb[BB_ACTIVE];
    BI->rtc = REG(RTC);
    BI->clock_ms = REG(CLOCK);
    handoff(entry);
}

static void say_slot(long s, char *m)
{
    cputs("  slot ");
    cputc('A' + s);
    cputs(m);
}

int main(void)
{
    char *p = (char *)BI;
    for (long i = 0; i < sizeof(struct bootinfo); i++) p[i] = 0;
    args = BI->args;
    probe();
    banner();
    if (!BI->disk_blocks) return fail("no disk");
    if (!disk_io(0, (long)bb, 1)) return fail("disk error");
    if (bb[0] != BB_MAGIC) return fail("no boot block on the disk");
    if (bb[BB_VER] != BB_VERSION) return boot_first();      /* the machine's: old disks */
    BI->bootfmt = BB_VERSION;
    if (bb[BB_ACTIVE] != 1) bb[BB_ACTIVE] = 0;
    for (long s = 0; s < 2; s++) { cputs("  "); show_slot(s, 0); cputc('\n'); }

    long pick = -1, wait = arg_num("bootwait=", BI->con_tty ? 1 : 0);
    if (wait > 0 && REG(CON_STAT) == 0) {
        cputs("  Esc: boot menu\n");
        if (wait_esc(wait * 1000)) pick = menu();
    }

    long act = bb[BB_ACTIVE], s = act;
    BI->maxtries = bb[BB_MAXTRIES];
    if (pick >= 0) { s = pick; BI->chosen = 1; }
    else if (slot(act)[SL_STATE] == SLOT_TRIAL) {
        if (bb[BB_TRIES] >= bb[BB_MAXTRIES]) {
            say_slot(act, ": ");
            cputn(bb[BB_TRIES]);
            cputs(" boots without a good start; back to slot ");
            cputc('A' + 1 - act);
            cputc('\n');
            slot(act)[SL_STATE] = SLOT_BAD;
            BI->fallback = BI_FB_TRIES;
            BI->failed = act;
            s = 1 - act;
            set_active(s);
            bb[BB_TRIES] = 0;
            write_bb();
        } else {
            bb[BB_TRIES] = bb[BB_TRIES] + 1;
            write_bb();
            BI->tries = bb[BB_TRIES];
            say_slot(act, ": new kernel, try ");
            cputn(bb[BB_TRIES]);
            cputs(" of ");
            cputn(bb[BB_MAXTRIES]);
            cputc('\n');
        }
    }
    if (!load(s)) {
        say_slot(s, slot(s)[SL_WORDS] > 0 ? ": checksum mismatch, or it cannot be loaded\n" : ": empty\n");
        if (slot(s)[SL_WORDS] > 0) slot(s)[SL_STATE] = SLOT_BAD;
        if (bb[BB_ACTIVE] == s) { set_active(1 - s); bb[BB_TRIES] = 0; }
        write_bb();
        if (BI->fallback) return fail("  no other kernel to boot");
        BI->fallback = BI_FB_SUM;
        BI->failed = s;
        BI->tries = 0;
        s = 1 - s;
        if (!load(s)) { say_slot(s, ": "); return fail("cannot be loaded either: no kernel to boot"); }
        say_slot(s, ": booting it instead\n");
    }
    long *sl = slot(s);
    BI->slot = s;
    BI->gen = sl[SL_GEN];
    BI->kwords = sl[SL_WORDS];
    BI->ksum = sl[SL_SUM];
    for (int k = 0; k < SL_BUILDN - 1 && sl[SL_BUILD + k]; k++) BI->build[k] = (char)sl[SL_BUILD + k];
    say_slot(s, ": kernel loaded\n");
    start(sl[SL_ENTRY]);
    return 1;
}
