#!/usr/bin/env python3
"""Exercise wrapped sh editing and console type-ahead through a pty."""
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'lib'))
from tuipty import Guest, put


def check(guest, name, cols):
    guest.resize(24, cols)
    try:
        guest.step(b'', rb"Type 'help'.*\n(?:[^\n]*\n)*?root@trinix[^\n]*# ")
        prompt = rb'\nEDIT> '
        guest.step(b"PS1='EDIT> '\r", prompt)
        prefix = b'x' * 222 + b'q'
        guest.step(b'echo ' + prefix, b'q')
        appends = [guest.step(b'Z', b'Z') for _ in range(14)]
        assert b'\n' in b''.join(appends), appends
        most = max(map(len, appends))
        assert most <= 8, appends

        # Move and insert in the tail, then execute the entire wrapped line.
        tail = guest.step(b'\x1b[D' * 3 + b'Y', b'YZZZ')
        assert b'x' not in tail, tail
        expected = prefix + b'Z' * 11 + b'YZZZ'
        guest.step(b'\r', rb'\n' + expected + prompt)

        # These lines arrive in one write while a foreground program
        # is reading. The first line belongs to it and the rest to sh.
        # The tty echoes the typed lines as they arrive, and that echo
        # can land in the middle of the program's output (seen under
        # load as "echo first-ogate=open"), so the transcript of this
        # stage is no place to check the lines. The program and each
        # pasted command therefore write into a file, which a pasted
        # cat at the end, with no typed echo left, prints clean:
        # gate's line first, then each command's, once and in order,
        # or the file the cat prints is not the four lines below.
        guest.step(b"/bin/sh -c 'echo PASTE-READY; read gate; "
                   b"echo \"gate=$gate\" >/tmp/paste'\r", rb'\nPASTE-READY\n')
        block = (b'open\recho first-one >>/tmp/paste\n'
                 b'echo second-two >>/tmp/paste\recho third-three >>/tmp/paste\n'
                 b'cat /tmp/paste\r')
        guest.step(block, rb'\ngate=open\nfirst-one\nsecond-two\nthird-three' + prompt)
        guest.step(b'shutdown 0\r', b'trinix: shutdown')
        print(f'ok   ttyedit on {name}: wrapped append at most {most} bytes per key, '
              'tail edit and pasted commands in order')
    finally:
        guest.close()


def main():
    os.chdir(Path(__file__).resolve().parents[2])
    if len(sys.argv) > 1:
        _, flag, qemu, bios, kernel, image = sys.argv
        assert flag == '--qemu'
        command = [qemu, '-M', 'virt', '-m', '512M', '-smp', '4', '-display', 'none',
                   '-monitor', 'none', '-serial', 'stdio', '-no-reboot',
                   '-bios', bios, '-kernel', kernel, '-initrd', image,
                   '-append', 'single vmcheck']
        check(Guest('riscv64', image, 'out/test-rv64virt/ttyedit.log', command=command),
              'QEMU virt', 80)
        return
    # run-all: ttyedit and rv64ttyedit
    for machine in os.environ.get('SUITE_MACHINES', 'trivm riscv64').split():
        image = f'out/test-ttyedit-{machine}.img'
        try:
            subprocess.run(['sh', 'os/mkdisk.sh', image], check=True, timeout=900,   # CI runs suites side by side
                           env={**os.environ, 'MACHINE': machine}, stdout=subprocess.DEVNULL)
            put(image, 'tests/lib/autologin', '/etc/autologin')
            check(Guest(machine, image, f'out/test-ttyedit-{machine}.log', quiet=True), machine, 24)
        finally:
            Path(image).unlink(missing_ok=True)


if __name__ == '__main__':
    main()
