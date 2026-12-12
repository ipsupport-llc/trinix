/* The loadable driver for the ternary machine. */
#include "kernel.h"
#include "net.h"

#define NIC(k) (*(volatile long *)(-(k)))
#define NIC_DMA(p) V2P(p)
#include "../../tnic.h"

long mod_init(void)
{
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
