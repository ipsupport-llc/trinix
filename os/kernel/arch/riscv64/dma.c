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

/* n pieces of len bytes, stride apart: one fence before and after all
 * of them (a glyph's 16 rows), not a pair per piece */
void rv_dma_sync_rows(unsigned long pa, long stride, int n, long len)
{
    if (!rv_hw.ccache) {
        if (rv_hw.jh7110) panic("DMA cache controller unavailable");
        rv_io_fence();
        return;
    }
    rv_io_fence();
    for (int i = 0; i < n; i++) {
        unsigned long a = pa + (unsigned long)(i * stride), end = a + (unsigned long)len;
        for (unsigned long line = a & ~(unsigned long)(RV_DMA_LINE - 1); line < end; line += RV_DMA_LINE)
            flush_line(line);
    }
    rv_io_fence();
}

void rv_dma_sync(unsigned long pa, long len)
{
    if (!rv_hw.ccache) {
        if (rv_hw.jh7110) panic("DMA cache controller unavailable");
        rv_io_fence();              /* QEMU virt is cache coherent */
        return;
    }
    rv_ccache_sync(pa, len, flush_line, rv_io_fence);
}
#endif
