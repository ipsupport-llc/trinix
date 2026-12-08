# tcpdump 4.99.7 on trinix

Upstream tcpdump 4.99.7 and libpcap 1.11.1, vendored from tcpdump.org
release archives. `config.h` is written by hand; configure does not
run. libcrypto/ESP decryption, libsmi, remote capture and the capture
mechanisms of other operating systems are off. tcpdump links statically
with the libpcap port, whose live backend is trinix's cloning `/dev/bpf`.

trinix changes:

- config.h defines the feature macros by hand and maps IF_NAMESIZE,
  IPPROTO_NONE and _MAX_PATH onto what trinix has.
- libpcap uses the BPF backend and getifaddrs. Its BPF record alignment
  is sizeof(long), as in the kernel's <net/bpf.h>; otherwise riscv64
  decodes every other record at the wrong offset. The generated parser
  and scanner are vendored, so neither bison nor flex is needed.
- the chunk allocator in gencode.c and BPF_WORDALIGN round by division,
  not by a power-of-two mask: on trivm their alignment is three trytes.
  The first chunk allocation is also rounded up so allocations from the
  end of a chunk stay word-aligned.
- savefiles are octet streams. sf-io.c is ordinary stdio: on trivm one
  octet occupies one tryte, the representation tfs getb/putb exchanges
  with byte machines. <tbytes.h> is not injective for arbitrary binary
  data and cannot be used for pcap. sf-pcap.c serializes classic pcap file
  and packet headers field by field in little-endian order instead of
  copying C structs. pcapng input is not enabled on trivm.
- pcap.c uses trinix's ifreq value union rather than a POSIX ifr_addr;
  nametoaddr.c leaves out getnetbyname/getprotobyname, which libc does
  not have.
- packet fields are not C objects in memory on trivm: a packet octet is
  one tryte while uint16_t and uint32_t are whole 27-trit words. trc
  matches none of extract.h's unaligned-load architecture branches, so
  the big-endian macros already assemble octets one at a time. The
  host-order EXTRACT_HE_* macros and EXTRACT_IPV4_TO_NETWORK_ORDER use
  that form too on trivm (its host order is network order) instead of
  copying sizeof(uintN_t) storage units; riscv64 keeps upstream's,
  being little endian. print-enc.c, the NFS XID cache and
  ipaddr_string use the extraction macros rather than memcpy
  (ipaddr_string the network-order one, as intoa expects).
- wire-unit counts use octet counts, not C storage sizes: print-ascii.c,
  print-bootp.c, print-dccp.c, print-icmp.c, print-icmp6.c, print-nfs.c,
  print-ospf6.c, print-pgm.c, print-ptp.c and print-rx.c no longer use
  sizeof(u_short) or sizeof(u?intN_t) as a count of packet octets.
  print-nfs.c's XDR words are nd_uint32_t wire units, so its pointer
  arithmetic advances four octets on trivm too; print-geneve.c uses the
  same wire type for option words. libpcap's BPF interpreter checks 2-
  and 4-octet loads with those octet counts, not sizeof(int16_t) or
  sizeof(int32_t).
- struct icmp contains a union with a nested struct ip. On trivm a
  struct type is word-aligned even when every field is an octet array,
  so that union starts two trytes later than the wire union. Echo and
  timestamp ids, sequence numbers and timestamp values are read at their
  explicit octet offsets instead; error advice uses bp+8 for the embedded
  IPv4 header, and redirect gateways, parameter-problem octets, address
  masks, router-discovery fields and PMTU values use their explicit
  offsets too.
- in_cksum.c sums packet octet pairs explicitly on trivm; the upstream
  type-punning loop casts octets to uint16_t words. print-ip.c writes
  the IPv4 checksum pseudo-header as twelve explicit octets there.
- missing/getopt_long.c uses libc's existing optarg/optind/opterr/optopt
  globals instead of defining duplicate copies.
- missing/strlcat.c, strlcpy.c, strsep.c, getopt_long.c and getservent.c
  are built because libc lacks those functions.

The package carries tcpdump and libpcap's common BSD license in
licenses/tcpdump.txt; both projects use the same text.

Provenance: libpcap-1.11.1.tar.xz sha256
ac3b1ee6c6b3a52f77d530b4b54d08f8adcb9929c2c47ac5bfd3db70e73df6da;
tcpdump-4.99.7.tar.xz sha256
39675dfa06fb0e99be8da5d4a1784acbaab58ae0870231d956ff7870cb99eec1.
The matching .sig files were downloaded, but this host had no gpg, so
the signatures were not verified locally.
