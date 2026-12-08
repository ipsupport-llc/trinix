#ifndef DHCP_H
#define DHCP_H

#define DHCP_BROADCAST 4294967295L
#define DHCP_DISCOVER 1
#define DHCP_OFFER 2
#define DHCP_REQUEST 3
#define DHCP_ACK 5
#define DHCP_NAK 6
#define DHCP_RELEASE 7
#define DHCP_DNS_MAX 3

struct lease {
    long addr, server, mask, gateway, dns[DHCP_DNS_MAX];
    long seconds, t1, t2;
};

extern unsigned char mac[6], xid[4];
int dhcp_send(int fd, int type, long dest, long client, const struct lease *offer, long secs);
int dhcp_recv(int fd, struct lease *lease);

#endif
