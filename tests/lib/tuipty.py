"""Bounded pty driver for the Tryton terminal and agent checks."""
import errno
import fcntl
import os
import pty
import re
import select
import signal
import struct
import subprocess
import termios
import time

ESC = re.compile(rb'\x1b7.*?\x1b8|\x1b\[[0-9;?!]*[A-Za-z~]|\x1b[78=>]|\x1b[()].|\r', re.S)


class Guest:
    def __init__(self, machine, image, log, network=False, command=None, quiet=False):
        self.log = log
        self.buf = b''
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            if command:
                os.execvp(command[0], command)
            args = ['out/trivm']
            if quiet: args += ['-q']
            if machine == 'riscv64': args += ['-m', 'rv64', '--no-host-calls']
            if network: args += ['-n']
            args += ['-d', image, 'out/bios.trx' if machine == 'trivm' else 'out/riscv64/bios.elf']
            os.execv(args[0], args)
        self.resize(24, 80)

    def resize(self, rows, cols):
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))

    def step(self, keys, want, timeout=300):
        mark = len(self.buf)
        if keys: os.write(self.fd, keys.encode() if isinstance(keys, str) else keys)
        pattern = re.compile(want.encode() if isinstance(want, str) else want)
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if pattern.search(ESC.sub(b'', self.buf[mark:])): return self.buf[mark:]
            if select.select([self.fd], [], [], min(.1, max(0, end-time.monotonic())))[0]:
                try:
                    part = os.read(self.fd, 65536)
                except OSError as e:
                    if e.errno == errno.EIO: break
                    raise
                if not part: break
                self.buf += part
                with open(self.log, 'wb') as f: f.write(self.buf)
        raise AssertionError(f'waiting for {want!r} after {keys!r}; log: {self.log}')

    def pump(self, secs):
        """read what the guest writes for secs: a wait that does not read
        would fill the pty, and the emulator's write to it blocks"""
        end = time.monotonic() + secs
        while time.monotonic() < end:
            if select.select([self.fd], [], [], max(0, end - time.monotonic()))[0]:
                try:
                    part = os.read(self.fd, 65536)
                except OSError as e:
                    if e.errno == errno.EIO: return
                    raise
                if not part: return
                self.buf += part

    def close(self):
        if self.pid and b'trinix: shutdown' in self.buf:
            # the guest is down; let the emulator write its disk out and
            # exit rather than kill it in the middle (a busy CI host)
            end = time.monotonic() + 60
            while time.monotonic() < end:
                pid, status = os.waitpid(self.pid, os.WNOHANG)
                if pid:
                    self.pid = None
                    break
                self.pump(.1)
        with open(self.log, 'wb') as f: f.write(self.buf)
        if self.pid:
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if not pid:
                os.kill(self.pid, signal.SIGKILL)
                os.waitpid(self.pid, 0)
            self.pid = None
        os.close(self.fd)


def put(image, source, dest):
    subprocess.run(['out/tfs', 'put', image, source, dest], check=True, stdout=subprocess.DEVNULL)
