/* Noncoherent DMA cache maintenance for JH7110. RAM is identity mapped. */
#include "../../kernel.h"
#ifdef __riscv
#include "board.h"
#include "dma.h"

static void flush_line(unsigned long pa)
{
    long addr = rv_device_va(RV_CCACHE_SLOT, rv_hw.ccache) + RV_CCACHE_FLUSH64;
    *(volatile unsigned long *)addr = pa;
}

void rv_dma_sync(unsigned long pa, long len)
{
    if (!rv_hw.ccache) panic("DMA cache controller unavailable");
    rv_ccache_sync(pa, len, flush_line, rv_io_fence);
}
#endif
