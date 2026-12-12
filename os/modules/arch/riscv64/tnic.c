/* The loadable driver for the RV64 machine: the emulator's NIC in the
 * MMIO window (register k at 0x10000000 + 8k), DMA to real addresses. */
#include "kernel.h"
#include "net.h"

#define NIC(k) MMIO(k)
#define NIC_DMA(p) ((long)(p))
#include "../../tnic.h"

long mod_init(void)
{
    if (rv_board) return -ENODEV;
    long r = tnic_init();
    if (r == -ENODEV) kprintf("tnic: no NIC (start trivm with -n)\n");
    return r;
}

long mod_exit(void)
{
    irq_register(IRQ_NET, 0);
    tnic_stop();
    return 0;
}
