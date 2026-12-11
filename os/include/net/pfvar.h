#ifndef _NET_PFVAR_H
#define _NET_PFVAR_H
/* The packet filter of inet4 (os/modules/inet4/pf.h) as pfctl(8) sees
 * it: ioctls on an AF_INET socket, root only. A ruleset is loaded into
 * the inactive set (SIOCPFBEGIN, SIOCPFADD for each rule in order) and
 * made active in one step (SIOCPFCOMMIT); states outlive a reload.
 * Addresses and ports are host-order numbers (as struct in_addr's
 * s_addr holds them here). */

#define SIOCPFSTART     0x8A10          /* enable */
#define SIOCPFSTOP      0x8A11          /* disable */
#define SIOCPFBEGIN     0x8A12          /* empty the inactive ruleset */
#define SIOCPFADD       0x8A13          /* struct pf_ioc_rule at the end of the inactive set */
#define SIOCPFCOMMIT    0x8A14          /* the inactive set becomes the active one */
#define SIOCPFGETRULE   0x8A15          /* struct pf_ioc_rule: nr and list in; the rule and its counters out */
#define SIOCPFGETSTATE  0x8A16          /* struct pf_ioc_state: the first state at slot nr or after; nr out: the next slot */
#define SIOCPFSTATUS    0x8A17          /* struct pf_ioc_status */
#define SIOCPFCLRSTATES 0x8A18          /* every state gone */
#define SIOCPFSETOPT    0x8A19          /* struct pf_ioc_opt: into the inactive set, with its rules */

enum { PF_PASS = 1, PF_BLOCK, PF_NAT, PF_RDR };          /* action */
enum { PF_LIST_FILTER, PF_LIST_NAT, PF_LIST_RDR };     /* list */
enum { PF_INOUT, PF_IN, PF_OUT };                      /* dir */
enum { PF_ADDR_ANY, PF_ADDR_MASK, PF_ADDR_IF, PF_ADDR_IFNET };   /* an address: any, a/m, (if), if:network */

struct pf_ioc_addr {
    long type, addr, mask, neg;          /* addr/mask for PF_ADDR_MASK */
    char ifname[16];                     /* for PF_ADDR_IF and PF_ADDR_IFNET */
};

struct pf_ioc_rule {
    long nr, list;                       /* the rule's place (SIOCPFGETRULE) and list */
    long action, dir, quick, log, keep, ret;   /* keep: keep state; ret: block return */
    long proto;                          /* 0 any, else IPPROTO_* */
    long ifneg;
    char ifname[16];                     /* on IF; "" any */
    struct pf_ioc_addr src, dst;
    long sport_lo, sport_hi, dport_lo, dport_hi;   /* lo > hi: any port */
    long icmp_type;                      /* -1 any */
    long flags, flagmask;                /* flags S/SA: TCP flags under flagmask must equal flags */
    struct pf_ioc_addr to;               /* nat/rdr: the new address (PF_ADDR_IF: the interface's) */
    long to_port_lo, to_port_hi;         /* rdr: the new port (and range); nat: the port range, 0 default */
    long evaluations, packets, bytes, states;   /* counters, out */
};

struct pf_ioc_state {
    long nr;
    long proto, dir, nat;                /* nat: 0 none, 1 source NAT, 2 redirect */
    long lan_addr, lan_port, gwy_addr, gwy_port, ext_addr, ext_port;
    long src_state, dst_state;           /* TCP: PF_TCPS_* of each side */
    long age, expire;                    /* seconds since creation, until it goes */
    long packets, bytes;
    char ifname[16];
};
enum { PF_TCPS_NONE, PF_TCPS_SYN, PF_TCPS_EST, PF_TCPS_FIN, PF_TCPS_CLOSED };

struct pf_ioc_status {
    long enabled, since, states, rules, nat_rules, rdr_rules;
    long searches, inserts, removals, state_limit, max_states;
    long passed, blocked, matched, fragments, short_packets, bad_offset, translate_fail;
    long bytes_in, bytes_out, packets_in, packets_out;
};

struct pf_ioc_opt {
    long block_return;                   /* set block-policy return */
    char skip[4][16];                    /* set skip on IF: no filtering there ("lo" always) */
};

#endif
