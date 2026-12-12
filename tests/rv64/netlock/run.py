"""Run three rounds against two host echo ports, on two PLIC harts."""
import re
import socket
import subprocess
import sys
import threading
from pathlib import Path


def echo(conn):
    with conn:
        while data := conn.recv(16384):
            conn.sendall(data)


def accept(listener):
    while True:
        threading.Thread(target=echo, args=(listener.accept()[0],), daemon=True).start()


def datagrams(sock):
    while True:
        packet, addr = sock.recvfrom(2048)
        sock.sendto(packet, addr)


tcp = socket.socket()
udp = socket.socket(type=socket.SOCK_DGRAM)
for sock in (tcp, udp):
    sock.bind(('127.0.0.1', 0))
tcp.listen(16)
threading.Thread(target=accept, args=(tcp,), daemon=True).start()
threading.Thread(target=datagrams, args=(udp,), daemon=True).start()

script = '?^New here\nnproc\n?^4$\n'
for i in range(3):
    script += f'''client {tcp.getsockname()[1]} {udp.getsockname()[1]} && (for j in $(seq 0 13); do cmp /tmp/in$j /tmp/out$j || exit 1; done) && echo PASS""{i} || echo FAIL""{i}
?^(PASS|FAIL){i}$
cat /proc/interrupts
?PLIC +gmac1
'''
script += 'rmmod tnic\n?overlapping input\nshutdown 0\n'
log = Path('out/test-rv64netlock/console')
with log.open('wb') as out:
    subprocess.run([sys.executable, '-I', 'tests/lib/drive.py', '-t', '180', '--',
                    *sys.argv[1:]], input=script.encode(), stdout=out,
                   stderr=subprocess.STDOUT, check=True)
text = log.read_text(errors='replace')
print(re.search(r'overlapping input [0-9]+', text)[0])
for i in range(3):
    if f'PASS{i}\n' not in text:
        sys.exit(f'round {i} failed, see {log}')
for i in range(2):
    values = re.findall(r' +([0-9]+) +([0-9]+) +([0-9]+) +([0-9]+) +PLIC +gmac' + str(i), text)
    counts = [int(row[i + 1]) for row in values]
    if len(counts) != 3 or any(b <= a for a, b in zip([0] + counts, counts)):
        sys.exit(f'missing interrupts on hart {i+1}, see {log}')
    print(f'hart {i+1} interrupts {counts}')
print('ok   rv64netlock (4 harts, 3 rounds of 12 TCP and 2 UDP, blocking I/O, poll, kevent, cmp)')
