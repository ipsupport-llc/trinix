import json
import sys
import time

sys.path.insert(0, "tests/lib")
from x86vm import boot

devices = ["-device", "virtio-serial-pci,disable-legacy=on",
           "-chardev", "socket,id=ga,path=@socket",
           "-device", "virtserialport,chardev=ga,name=org.qemu.guest_agent.0",
           "-netdev", "user,id=n", "-device", "virtio-net-pci,netdev=n,disable-legacy=on"]
with boot("qga", devices) as (vm, sock, log):
    while b"login:" not in log.read_bytes():
        assert vm.poll() is None
        time.sleep(.1)
    sock.settimeout(20)
    stream = sock.makefile("rb")

    def call(cmd, **args):
        req = {"execute": "guest-" + cmd, "arguments": args, "id": "test"}
        sock.sendall(json.dumps(req).encode() + b"\n")
        if cmd == "shutdown":
            return
        line = stream.readline()
        if cmd == "sync-delimited":
            assert line.startswith(b"\xff"), line
            line = line[1:]
        response = json.loads(line)
        assert response["id"] == "test", response
        if cmd == "unknown":
            return response["error"]["class"]
        print(cmd, response["return"] if cmd != "info" else "ok", flush=True)
        return response["return"]

    sock.sendall(b'{"partial":\xff')
    assert call("sync-delimited", id=987654321012345678) == 987654321012345678
    assert call("sync", id=7) == 7
    assert call("ping") == {}
    assert any(c["name"] == "guest-shutdown" for c in call("info")["supported_commands"])
    assert call("get-osinfo")["id"] == "trinix"
    assert call("get-host-name")["host-name"]
    assert call("get-time") > 10**18
    assert call("get-fsinfo")[0]["used-bytes"] > 0
    assert call("fsfreeze-status") == "thawed"
    assert call("fsfreeze-freeze") == call("fsfreeze-thaw") == 0
    assert call("unknown") == "CommandNotFound"
    eth = next(i for i in call("network-get-interfaces") if i["name"] == "eth0")
    assert len(eth["hardware-address"]) == 17
    assert eth["ip-addresses"] == [{"ip-address": "10.0.2.15", "prefix": 24, "ip-address-type": "ipv4"}]
    call("shutdown", mode="powerdown")
    assert vm.wait(timeout=60) == 0
    print("x86qga: passed (sync, guest information, IPv4, shutdown)")
