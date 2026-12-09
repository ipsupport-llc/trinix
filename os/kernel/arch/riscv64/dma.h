/* SiFive CCACHE Flush64. DMA buffers must occupy private cache lines.
 * Synchronize before giving memory to a device and again before CPU
 * access to device-written memory. The same operation writes back and
 * invalidates, so the CPU may not dirty a line while the device owns it. */
#ifndef RV_DMA_H
#define RV_DMA_H

#define RV_DMA_LINE 64
#define RV_CCACHE_FLUSH64 0x200

void rv_dma_sync(unsigned long pa, long len);
void rv_dma_sync_rows(unsigned long pa, long stride, int n, long len);

static inline void rv_ccache_sync(unsigned long pa, long len,
                                  void (*flush)(unsigned long), void (*fence)(void))
{
    if (len <= 0) return;
    unsigned long end = pa + (unsigned long)len;
    unsigned long line = pa & ~(unsigned long)(RV_DMA_LINE - 1);
    fence();
    for (; line < end; line += RV_DMA_LINE) flush(line);
    fence();
}

#endif
