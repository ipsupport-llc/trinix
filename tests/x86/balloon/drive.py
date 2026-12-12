import json
import pathlib
import subprocess
import sys
import time

sys.path.insert(0, "tests/lib")
from x86vm import boot

MiB = 1024 * 1024
devices = ["-device", "virtio-balloon-pci,id=b,disable-legacy=on,free-page-reporting=on,deflate-on-oom=on",
           "-qmp", "unix:@socket"]
with boot("balloon", devices) as (vm, sock, log):
    stream = sock.makefile("rb")
    assert "QMP" in json.loads(stream.readline())

    def qmp(command, **args):
        sock.sendall(json.dumps({"execute": command, "arguments": args}).encode() + b"\n")
        while True:
            result = json.loads(stream.readline())
            if "event" not in result:
                assert "return" in result, result
                return result["return"]

    def until(check, seconds=90):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            value = check()
            if value:
                return value
            assert vm.poll() is None
            time.sleep(.1)
        raise TimeoutError(check)

    def rss():
        if sys.platform == "darwin":
            import ctypes
            # rusage_info_v0 through ri_resident_size (after uuid and six counters).
            usage = (ctypes.c_uint64 * 16)()
            if ctypes.CDLL(None).proc_pid_rusage(vm.pid, 0, usage):
                raise OSError("proc_pid_rusage")
            return usage[8]
        if sys.platform.startswith("linux"):
            status = pathlib.Path(f"/proc/{vm.pid}/status").read_text()
            return int(status.split("VmRSS:")[1].split()[0]) * 1024
        return int(subprocess.check_output(["ps", "-o", "rss=", "-p", str(vm.pid)])) * 1024

    def stats():
        return qmp("qom-get", path="/machine/peripheral/b", property="guest-stats")["stats"]

    def free():
        return stats()["stat-free-memory"]

    def target(mib):
        qmp("balloon", value=mib * MiB)
        until(lambda: qmp("query-balloon")["actual"] == mib * MiB)

    qmp("qmp_capabilities")
    qmp("qom-set", path="/machine/peripheral/b", property="guest-stats-polling-interval", value=1)
    until(lambda: b"pages filled" in log.read_bytes(), 540)
    assert b"balloon: stats 1, pressure deflate 1, reporting 1" in log.read_bytes()
    until(lambda: 0 < free() < 448 * MiB)
    filled = free()
    before = rss()
    print("filled RSS", before // MiB, "MiB", flush=True)
    vm.stdin.write(b"\n")
    vm.stdin.flush()
    until(lambda: b"pages released" in log.read_bytes())
    until(lambda: free() > filled + 300 * MiB)
    if sys.platform == "darwin":
        # Without Linux, compressed memory can make RSS fall even
        # during allocation. Check QEMU's actual report completions.
        def completed():
            q = qmp("x-query-virtio-queue-status",
                    path="/machine/peripheral/b/virtio-backend", queue=3)
            return q["used-idx"] >= 18   # at most 16 MiB per descriptor
        until(completed)
    else:
        until(lambda: rss() < before - 280 * MiB)
    # Wait for a fresh stats sample after the last loan comes back.
    until(lambda: free() >= filled + 319 * MiB)
    print("released RSS", rss() // MiB, "MiB", flush=True)
    initial = free()
    mem = stats()
    assert 760 * MiB < mem["stat-total-memory"] <= 768 * MiB
    assert mem["stat-disk-caches"] > 0
    assert mem["stat-swap-in"] == mem["stat-swap-out"] == 0
    assert mem["stat-available-memory"] == mem["stat-free-memory"]
    target(640)
    until(lambda: abs(initial - free() - 128 * MiB) < MiB)
    reduced = free()
    target(768)
    until(lambda: abs(free() - initial) < MiB)
    print("free MiB (initial, inflated, restored)", initial // MiB, reduced // MiB, free() // MiB)
    qmp("quit")
    print("x86balloon: passed (reporting, stats, inflate, deflate)")
