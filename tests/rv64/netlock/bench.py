"""Optional QEMU measurements. Run with NETLOCK_BENCH=1 sh tests/rv64/netlock/run.sh."""
import concurrent.futures
import json
import re
import socket
import subprocess
import sys
from pathlib import Path


def port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def send(p):
    data = subprocess.check_output(['iperf3', '-c', '127.0.0.1', '-p', str(p),
                                    '-t', '4', '-J'], timeout=40)
    return json.loads(data)['end']['sum_received']['bits_per_second'] / 1e6


def command(line):
    guest.stdin.write((line + '\n').encode())
    guest.stdin.flush()


def until(pattern):
    for line in guest.stdout:
        log.write(line)
        if re.search(pattern, line):
            return line
    raise RuntimeError(f'QEMU exited waiting for {pattern}')


a, b = port(), port()
while a == b:
    b = port()
args = sys.argv[1:]
for i, arg in enumerate(args):
    if arg.startswith('user,id=a'):
        args[i] += f',hostfwd=tcp:127.0.0.1:{a}-10.0.2.15:5201'
    elif arg.startswith('user,id=b'):
        args[i] += f',hostfwd=tcp:127.0.0.1:{b}-10.0.3.15:5203'

with Path('out/test-rv64netlock/bench.log').open('wb') as log, \
        subprocess.Popen(['timeout', '300', *args], stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as guest:
    try:
        until(b'^New here')
        for i in range(3):
            command('iperf3 -s -1 --forceflush')
            until(b'Server listening on 5201')
            single = send(a)
            until(b'receiver')
            command('iperf3 -s -1 -p 5202 --forceflush &')
            until(b'Server listening on 5202')
            command('iperf3 -c 127.0.0.1 -p 5202 -t 4 -i 0; echo LOOP""END')
            loop = until(b'receiver').decode().strip()
            until(b'^LOOPEND')
            command('iperf3 -s -1 -p 5201 --forceflush &')
            until(b'Server listening on 5201')
            command('iperf3 -s -1 -p 5203 --forceflush &')
            until(b'Server listening on 5203')
            with concurrent.futures.ThreadPoolExecutor(2) as clients:
                x, y = clients.map(send, [a, b])
            print(f'round {i+1} single {single:.2f} dual {x:.2f} + {y:.2f} = {x+y:.2f} Mbit/s')
            print('loop', loop, flush=True)
        command('cat /proc/interrupts; sh /etc/scale.sh && echo BENCH""OK || echo BENCH""FAIL')
        print(until(b'^connections=').decode().strip(), flush=True)
        if b'FAIL' in until(b'^BENCH(OK|FAIL)'):
            raise RuntimeError('httpd load failed')
        command('shutdown 0')
        guest.wait(timeout=30)
        if guest.returncode:
            raise RuntimeError(f'QEMU returned {guest.returncode}')
    finally:
        if guest.poll() is None:
            guest.terminate()
