/* mdev.c - what trivm's RV64 machine says about itself in /proc
 * (trivm's is arch/trivm/mdev.c): /proc/cpuinfo's lines about the
 * machine and /proc/meminfo's note on units. */
#include "../../kernel.h"

#ifdef __riscv
#include "board.h"

static void ci(char *k, const char *v) { procfs_key(k); procfs_put(v); procfs_put("\n"); }

void rv_cpuinfo_hart(int h)
{
    struct rv_cpu_info *cpu = &rv_hw.cpu[h];
    procfs_key("hart"); procfs_putn(rv_hw.hart[h]); procfs_put("\n");
    ci("model name", cpu->model ? cpu->model : "RISC-V (SBI/FDT)");
    if (cpu->isa) ci("isa", cpu->isa);
    if (cpu->isa_base) ci("isa base", cpu->isa_base);
    if (cpu->extensions) {
        procfs_key("isa extensions");
        long len = cpu->extensions_len;
        if (len > 512) len = 512;
        for (long i = 0; i < len; i++) {
            char c[2];
            c[0] = cpu->extensions[i];
            c[1] = 0;
            if (c[0]) procfs_put(c);
            else if (i + 1 < len) procfs_put(" ");
        }
        procfs_put("\n");
    }
    ci("timer", rv_hw.sstc[h] ? "Sstc" : "SBI TIME");
}

/* Machine-wide /proc/cpuinfo: part 0 before the generic lines, part 1
 * after them */
void arch_cpuinfo(int part)
{
    if (part == 0) {
        if (rv_board) {
            ci("console", rv_hw.plic_context >= 0 ? "8250 via PLIC" : "8250 polled");
            if (rv_hw.gmac[0].base || rv_hw.gmac[1].base) ci("ethernet driver", "gmac");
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
    if (rv_board) {
        long cycles = rv_cycle_count();
        procfs_key("cycles");
        if (cycles < 0) procfs_put("not available on this machine\n");
        else { procfs_putn(cycles); procfs_put("k\n"); }
        return;
    }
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
