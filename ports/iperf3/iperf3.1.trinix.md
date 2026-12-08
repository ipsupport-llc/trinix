## STANDARDS

This page is iperf 3.22.1's own iperf3.1, converted to Markdown by
man/troff2md.py; its license is in /pkg/share/licenses/iperf3. The
trinix build has TCP and UDP over IPv4 only. It leaves out SCTP, IPv6
and its flow labels, MPTCP, authentication (`--rsa-*`, `--username`: no
OpenSSL), the congestion control choice (-C), TCP_INFO (no
retransmission or RTT figures), pacing by the socket (`--fq-rate`),
zero copy (-Z), CPU affinity (-A), `--bind-dev`, `--dont-fragment`,
`--tcp-user-timeout` and UDP segmentation offload (GSO, GRO). Its wire
format is upstream's, so a trinix iperf3 talks to iperf3 on any other
system.
