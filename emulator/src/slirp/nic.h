/* Ethernet device shared by the two emulated machines: up to NIC_MAX
 * cards. The MMIO window uses these register numbers for card 0, and
 * card k's are NIC_STRIDE * k above them; trivm's registers are their
 * negatives. One IRQ (4) for all cards. */
#ifndef NIC_H
#define NIC_H
#include <stdint.h>

enum {
    NIC_MACLO = 80, NIC_MACHI, NIC_TXADDR, NIC_TXLEN,
    NIC_RXADDR, NIC_RXLEN, NIC_RXCTL, NIC_STAT
};

#define NIC_MAX    4
#define NIC_STRIDE 32

typedef struct Net Net;

int nic_add_forward(int hostport, int guestport);   /* hostport 0: any free one */
int nic_forward_arg(const char *arg);               /* -N H:G; 0 when bad */
int nic_tap_arg(const char *name);                  /* --tap NAME (Linux): card 0's frames to a TAP device, no slirp; 0 when not here */
void nic_gateway_arg(void);                         /* -n: card 0 is the user-mode gateway */
int nic_link_arg(const char *dir);                  /* --link DIR: one more card, on the hub DIR; 0 when too many or not here */
int nic_reg(int reg, int *card);                    /* a card's register: NIC_MACLO..NIC_STAT, or 0 */
Net *nic_open(void *machine,
              int (*tx)(void *, uint64_t, uint8_t *, int),
              int (*rx)(void *, uint64_t, const uint8_t *, int),
              void (*wake)(void *));
void nic_close(Net *nic);
int nic_fd(Net *nic);            /* when wake is NULL, poll this fd for input */
int nic_poll(Net *nic);          /* the guest CPU copies one frame into RAM */
uint64_t nic_read(Net *nic, int reg);
void nic_write(Net *nic, int reg, uint64_t value, int wake);
void nic_dump_request(void);     /* kill -USR1: the gateway's state into a file, soon */

#endif
