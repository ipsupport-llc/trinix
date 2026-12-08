/* bios.c - riscv64 firmware (docs/OS.md "Boot", docs/ARCH-PORT.md):
 * riscv64's part around the shared boot program os/boot/boot.c (the
 * slots, the menu, the hand-off order): trivm's device registers in the
 * MMIO window, busy waits on CLOCK (a WFI with nothing to wake it would
 * stop the machine), and a kernel slot holding an ELF64 file, read into
 * a staging area, checked, and its PT_LOAD segments put in place.
 *
 * The emulator loads this ELF instead of a kernel (trivm -m rv64 -d DISK
 * bios.elf) and starts every hart in M mode with the struct bootinfo it
 * filled at the top of RAM; hart 0 fills in the boot fields and starts
 * the kernel, the others wait (sbi.c). A kernel marked KERNEL_SMODE
 * (<sys/boot.h>) is entered in S mode, the firmware staying resident to
 * answer its SBI calls (sbi.c), and bootinfo says which RAM it keeps;
 * an older kernel is entered in M mode, as the emulator would. Linked
 * at FW_BASE (Makefile.inc); RAM below it is the kernel's to load
 * into, the staging area lies above (not kept). */
#include <sys/boot.h>

#define FW_NAME      "riscv64 firmware 1.0"
#define FW_VERSION   100
#define MEM_UNIT     " bytes, "

#define RAM_BASE     0x80000000L
#define FW_BASE      0x84000000L          /* this program: RAM_BASE + 64 MiB */
#define STAGE        0x84800000L          /* the slot's file, read here: up to 4 MiB */
#define STAGE_END    0x84C00000L

#define REG(k) (*(volatile long *)(0x10000000L + 8 * (k)))
#define IPEND     21
#define IACK      22
#define IRQ_POWER 5
#define BW 512                 /* 8-byte words in a 4096-byte block */
#define BB 4096

extern long fw_bootinfo;       /* start.tas: where the emulator left it */
void jump(long entry);
void enter_s(long hart, long entry, long arg);
long fw_end(void);
void sbi_init(void);           /* sbi.c */
#define BI ((struct bootinfo *)fw_bootinfo)

static void idle(void) { }                /* busy: nothing would wake a WFI here */
static void wait_begin(void) { }
static void wait_end(void) { }

static int load_image(long *sl);
static void handoff(long entry);
static long entry_point;

/* old disks (no slots) hold no kernel: the emulator loaded it */
static long boot_first(void);

#include "../boot.c"

static long boot_first(void) { return fail("no kernel slots on this disk (an old riscv64 disk: make a new one)"); }

/* little-endian fields of the staged file */
static long le(long off, int n)
{
    unsigned char *p = (unsigned char *)(STAGE + off);
    long v = 0;
    for (int i = n - 1; i >= 0; i--) v = v * 256 + p[i];
    return v;
}

/* a slot holds the kernel's ELF64 file in words: read it, check the
 * sum, then copy each PT_LOAD segment to its physical address and zero
 * the rest of it, as the emulator's loader does */
static int load_image(long *sl)
{
    long words = sl[SL_WORDS], nb = (words + BW - 1) / BW;
    if (STAGE + nb * BB > STAGE_END) return 0;
    for (long k = 0; k < nb; k++)
        if (!disk_io(sl[SL_START] + k, STAGE + k * BB, 1)) return 0;
    if (words_sum((long *)STAGE, words) != sl[SL_SUM]) return 0;
    unsigned char *h = (unsigned char *)STAGE;
    if (h[0] != 127 || h[1] != 'E' || h[2] != 'L' || h[3] != 'F' || h[4] != 2 || h[5] != 1 ||
        le(18, 2) != 243 || le(16, 2) != 2) { cputs("  not a riscv64 ELF executable\n"); return 0; }
    long phoff = le(32, 8), phsz = le(54, 2), phnum = le(56, 2), size = words * 8;
    long top = fw_bootinfo < FW_BASE ? fw_bootinfo : FW_BASE;
    for (long i = 0; i < phnum; i++) {
        long ph = phoff + i * phsz;
        if (ph + 56 > size) return 0;
        if (le(ph, 4) != 1) continue;                     /* PT_LOAD */
        long off = le(ph + 8, 8), pa = le(ph + 24, 8), fsz = le(ph + 32, 8), msz = le(ph + 40, 8);
        if (fsz > msz || off + fsz > size) return 0;
        if (!msz) continue;
        if (pa < RAM_BASE || pa + msz > top) { cputs("  a kernel segment over the firmware\n"); return 0; }
        unsigned char *d = (unsigned char *)pa, *s = (unsigned char *)(STAGE + off);
        for (long j = 0; j < fsz; j++) d[j] = s[j];
        for (long j = fsz; j < msz; j++) d[j] = 0;
    }
    entry_point = le(24, 8);
    return 1;
}

/* does the kernel at e start in S mode? its second word is KERNEL_SMODE */
static int smode_kernel(long e)
{
    unsigned char *p = (unsigned char *)(e + 4);
    long v = 0;
    for (int i = 3; i >= 0; i--) v = v * 256 + p[i];
    return v == KERNEL_SMODE;
}

/* the entry is the ELF's own (the slot's SL_ENTRY says the same) */
static void handoff(long entry)
{
    long e = entry_point ? entry_point : entry;
    if (!smode_kernel(e)) jump(e);                 /* an older kernel: M mode, no SBI */
    BI->resv_base = FW_BASE;                       /* this program's text, data and stacks */
    BI->resv_size = (fw_end() - FW_BASE + 4095) / 4096 * 4096;
    BI->sbi = 1;
    sbi_init();
    enter_s(0, e, fw_bootinfo);
}
