"""A bounded q35 boot with the console logged and a Unix socket for QEMU."""
import contextlib
import pathlib
import signal
import socket
import subprocess
import tempfile


def expired(*_):
    raise TimeoutError("guest timed out")


@contextlib.contextmanager
def boot(name, devices):
    out = pathlib.Path("out/test-x86" + name)
    signal.signal(signal.SIGALRM, expired)
    signal.alarm(900)
    with tempfile.TemporaryDirectory(dir="/tmp") as tmp, socket.socket(socket.AF_UNIX) as server:
        path = tmp + "/control"
        server.bind(path)
        server.listen(1)
        args = ["qemu-system-x86_64", "-machine", "q35", "-m", "768",
                "-kernel", "out/x86_64/kernel.elf", "-display", "none", "-no-reboot",
                "-drive", f"file={out}/disk.img,if=none,id=d0,format=raw",
                "-device", "virtio-blk-pci,drive=d0,disable-legacy=on",
                "-serial", "stdio"] + [s.replace("@socket", path) for s in devices]
        with (out / "console").open("wb") as log:
            vm = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
            try:
                server.settimeout(30)
                with server.accept()[0] as sock:
                    yield vm, sock, out / "console"
            except Exception:
                print((out / "console").read_text(errors="replace")[-2000:])
                raise
            finally:
                signal.alarm(0)
                if vm.poll() is None:
                    vm.kill()
                vm.wait()
