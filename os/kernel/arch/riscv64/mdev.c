/* mdev.c - what trivm's RV64 machine says about itself in /proc
 * (trivm's is arch/trivm/mdev.c): /proc/cpuinfo's lines about the
 * machine and /proc/meminfo's note on units. */
#include "../../kernel.h"

#ifdef __riscv
#include "board.h"

static void ci(char *k, char *v) { procfs_key(k); procfs_put(v); procfs_put("\n"); }

/* /proc/cpuinfo for hart 0: part 0 before the generic lines, part 1
 * after them */
void arch_cpuinfo(int part)
{
    if (part == 0) {
        if (rv_board) {
            ci("model name", "RISC-V (SBI/FDT)");
            ci("timer", rv_hw.sstc[0] ? "Sstc" : "SBI TIME");
            ci("console", rv_hw.plic_context >= 0 ? "8250 via PLIC" : "8250 polled");
        } else {
            ci("vendor_id", "trivm");
            ci("model name", CPU_MODEL);
            ci("isa", "rv64imafd_zicsr_zifencei_sstc");
        }
        ci("mmu", "sv39");
        procfs_key("memory"); procfs_putn(bootinfo_memsz()); procfs_put(" bytes\n");
        procfs_key("page size"); procfs_putn(PAGE); procfs_put(" bytes\n");
        return;
    }
    if (rv_board) return;
    ci("flags", "mmu paging umode wfi timer-irq console-irq dma-disk");
    procfs_key("emulated on");
    char c[2];
    c[1] = 0;
    arch_hostinfo_rewind();
    for (int i = 0; i < 200; i++) {
        long ch = arch_hostinfo_getc();
        if (ch <= 0) break;
        c[0] = (char)ch;
        procfs_put(c);
    }
    procfs_put("\n");
}

void arch_meminfo(void) { procfs_put("(B = bytes)\n"); }

#endif
