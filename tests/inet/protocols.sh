#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
${CC:-cc} -std=c11 -Wall -Wextra -Werror -o "$d/protocols" tests/inet/protocols.c
"$d/protocols"
# Use the guest headers only for the inet4 translation unit. The gateway
# uses host headers and its host socket calls are redirected in the test.
${CC:-cc} -std=c11 -ffreestanding -Wno-missing-declarations -D__trinix_archcheck__ -I os/include \
    -c -o "$d/inet4.o" tests/inet/host-inet4.c
${CC:-cc} -std=c11 -Wall -Wextra -Werror \
    -Dconnect=fake_connect -Dgetsockopt=fake_getsockopt -Dsetsockopt=fake_setsockopt \
    -Dsendto=fake_sendto -Drecvfrom=fake_recvfrom -Drecv=fake_recv -Dshutdown=fake_shutdown \
    -o "$d/host-path" tests/inet/host-path.c "$d/inet4.o" \
    emulator/src/slirp/slirp.c emulator/src/slirp/tcp.c emulator/src/slirp/dhcp.c
"$d/host-path"
