/* bios.c - trivm firmware (docs/OS.md "Boot"): trivm's part around the
 * shared boot program os/boot/boot.c (the slots, the menu, the
 * hand-off order): its device registers at negative addresses, waiting
 * with the timer, a kernel as raw words at its load address, and the
 * first boot-block format of old disks.
 *
 * Linked raw at BIOS_BASE (3^14), far above any kernel, by tld -r; runs
 * in S mode on physical addresses with IRQs off; no libc. trc compiles
 * it, so no bit operations. */
#include <sys/boot.h>

#define BIOS_BASE    4782969L  /* tld -r -b in the Makefile */
#define FW_NAME      "trivm bios 3.0"
#define FW_VERSION   300       /* 3.00 */
#define MEM_UNIT     " trytes, "

#define REG(k) (*(long *)(-(k)))
#define IPEND     21
#define IACK      22
#define IRQ_POWER 5
#define TVEC      40
#define EPC       41
#define ECAUSE    42
#define TMR       60

#define BW 729                 /* words in a block */
#define BT 2187                /* trytes in a block */

void wfi(void);                /* start.tas */
void jump(long entry);
void early(void);

#define BI ((struct bootinfo *)BOOTINFO_PA)

static void irq_ack(void)
{
    long n;
    while ((n = REG(IPEND)) != 0 && n != IRQ_POWER) REG(IACK) = n;
}

/* sleep until an IRQ: console input, or the timer of a timed wait */
static void idle(void)
{
    wfi();
    irq_ack();
}

static void wait_begin(void) { REG(TMR) = 50; }          /* wake up to look at the clock */
static void wait_end(void) { REG(TMR) = 0; irq_ack(); }

static int load_image(long *sl);
static long boot_first(void);
static void handoff(long entry);

#include "../boot.c"

/* read `words` kernel words from block `start` to `at`; 0 when it does
 * not fit between page 0 and the BIOS, or on a disk error */
static int load_words(long start, long words, long at)
{
    long n = (words + BW - 1) / BW;
    if (words <= 0 || at < BT || at % 3 != 0 || at + n * BT > BIOS_BASE) return 0;
    for (long k = 0; k < n; k++)
        if (!disk_io(start + k, at + k * BT, 1)) return 0;
    return 1;
}

/* a slot holds the kernel's words, raw-linked: they go to its load
 * address, and the sum is over them there */
static int load_image(long *sl)
{
    if (!load_words(sl[SL_START], sl[SL_WORDS], sl[SL_LOAD])) return 0;
    return words_sum((long *)sl[SL_LOAD], sl[SL_WORDS]) == sl[SL_SUM];
}

/* a trap before the kernel set its TVEC (start.tas: early) */
long early_trap(void)
{
    cputs("\nbios: the kernel trapped before it set its trap vector (cause ");
    cputn(REG(ECAUSE));
    cputs(", pc ");
    cputn(REG(EPC));
    cputs(")\n");
    return 98;
}

static void handoff(long entry)
{
    REG(TVEC) = (long)early;
    jump(entry);
}

/* the first boot-block format: one kernel at words 1..5, no checksum */
static long boot_first(void)
{
    if (!load_words(bb[BB_START], bb[BB_WORDS], bb[BB_LOAD])) return fail("no kernel on disk");
    cputs("  one kernel (old boot block; tfs upgrade makes slots A and B)\n");
    BI->bootfmt = 0;
    BI->kwords = bb[BB_WORDS];
    bb[BB_ACTIVE] = 0;
    start(bb[BB_ENTRY]);
    return 1;
}
