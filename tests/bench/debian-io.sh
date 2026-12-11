#!/bin/sh
# Used for docs/BOARDS.md "Reference numbers: Debian on the same board": run as the
# image's default user (password starfive), with an iperf3 -s on another machine:
#   SERVER=address sh debian-io.sh
: "${SERVER:?set SERVER to the iperf3 server's address}"
echo "== SD sequential read 512 MB (direct)"
echo starfive | sudo -S -p '' dd if=/dev/mmcblk1 of=/dev/null bs=1M count=512 iflag=direct 2>&1 | tail -1
echo "== SD 4 KB reads, 4000 (direct, scattered)"
t0=$(date +%s.%N); i=0
while [ $i -lt 4000 ]; do echo starfive | sudo -S -p '' dd if=/dev/mmcblk1 of=/dev/null bs=4k count=1 skip=$(( (i * 7919) % 6000000 )) iflag=direct 2>/dev/null; i=$((i+1)); done
t1=$(date +%s.%N); echo "4000 reads in $(echo "$t1 - $t0" | bc) s (includes a process per read)"
echo "== SD sequential write 256 MB to a file (direct)"
dd if=/dev/zero of=/home/user/w.bin bs=1M count=256 oflag=direct 2>&1 | tail -1; rm -f /home/user/w.bin
echo "== SD 4 KB writes, 2000 to a file (O_DSYNC)"
dd if=/dev/zero of=/home/user/w4.bin bs=4k count=2000 oflag=dsync 2>&1 | tail -1; rm -f /home/user/w4.bin
echo "== NVMe sequential read 2 GB (direct, read only)"
echo starfive | sudo -S -p '' dd if=/dev/nvme0n1 of=/dev/null bs=1M count=2048 iflag=direct 2>&1 | tail -1
echo "== ping 100 to the server"
ping -c 100 -i 0.2 -q $SERVER | tail -2
echo "== iperf3 UDP 64-byte payloads, unlimited rate, 5 s"
iperf3 -c $SERVER -u -b 0 -l 64 -t 5 | grep -E "sender|receiver" | tail -2
echo "== CPU busy during TCP iperf3 to the server (10 s)"
read cpu a b c d e f g h rest < /proc/stat; b0=$((a+b+c+f+g+h)); t0=$((a+b+c+d+e+f+g+h))
iperf3 -c $SERVER -t 10 | grep sender
read cpu a b c d e f g h rest < /proc/stat; b1=$((a+b+c+f+g+h)); t1=$((a+b+c+d+e+f+g+h))
echo "all 4 cores busy: $(( (b1 - b0) * 100 / (t1 - t0) ))% (one core = 25%)"
echo "== openssl speed (3 s each)"
openssl speed -seconds 3 -evp aes-128-gcm 2>/dev/null | tail -1
openssl speed -seconds 3 -evp chacha20-poly1305 2>/dev/null | tail -1
openssl speed -seconds 3 -evp sha256 2>/dev/null | tail -1
openssl speed -seconds 3 rsa2048 2>/dev/null | tail -1
openssl speed -seconds 3 x25519 2>/dev/null | tail -1
openssl speed -seconds 3 ed25519 2>/dev/null | tail -1
