#!/usr/bin/env python3
"""Make and check the tcpdump suite's known-fields pcap.

`make PCAP` writes five Ethernet/IPv4 packets (ICMP echo, ICMP port
unreachable, UDP DNS, plain UDP, TCP PSH+ACK). `check PCAP LOG` decodes the same pcap itself and
compares those fields with the tcpdump output between FIELDS-BEGIN and
FIELDS-END in LOG. It is the independent decoder: nothing here uses
tcpdump's output format as truth.
"""
import re
import socket
import struct
import sys

SRC = "192.0.2.1"
DST = "198.51.100.2"


def csum(data):
    if len(data) % 2:
        data += b"\0"
    words = struct.unpack("!%dH" % (len(data) // 2), data)
    s = sum(words)
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return (~s) & 0xffff


def ippkt(proto, payload, ident):
    hdr = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), ident,
                      0, 64, proto, 0, socket.inet_aton(SRC), socket.inet_aton(DST))
    hdr = hdr[:10] + struct.pack("!H", csum(hdr)) + hdr[12:]
    return hdr + payload


def eth(payload):
    return bytes.fromhex("00112233445566778899aabb0800") + payload


def icmp_echo():
    p = struct.pack("!BBHHH", 8, 0, 0, 0xBEEF, 7) + b"ab"
    return struct.pack("!BBHHH", 8, 0, csum(p), 0xBEEF, 7) + b"ab"


def udp_dns():
    q = b""
    for part in "example.com".split("."):
        q += bytes([len(part)]) + part.encode("ascii")
    q += b"\0" + struct.pack("!HH", 1, 1)
    dns = struct.pack("!HHHHHH", 0x1234, 0x0100, 1, 0, 0, 0) + q
    return struct.pack("!HHHH", 55321, 53, 8 + len(dns), 0) + dns


def udp_plain():
    return struct.pack("!HHHH", 10000, 20000, 12, 0) + b"abcd"


def icmp_unreach():
    inner = ippkt(17, udp_plain(), 0x2345)
    p = struct.pack("!BBH", 3, 3, 0) + b"\0\0\0\0" + inner[:28]
    return p[:2] + struct.pack("!H", csum(p)) + p[4:]


def tcpseg():
    data = b"X"
    seq, ack, win = 0x11223344, 0x55667788, 0x4321
    hdr = struct.pack("!HHIIHHHH", 40000, 80, seq, ack, (5 << 12) | 0x18, win, 0, 0)
    pseudo = socket.inet_aton(SRC) + socket.inet_aton(DST) + struct.pack("!BBH", 0, 6, len(hdr) + len(data))
    hdr = hdr[:16] + struct.pack("!H", csum(pseudo + hdr + data)) + hdr[18:]
    return hdr + data


def make(path):
    pkts = [
        ippkt(1, icmp_echo(), 0x1234),
        ippkt(1, icmp_unreach(), 0x7777),
        ippkt(17, udp_dns(), 0xABCD),
        ippkt(17, udp_plain(), 0x2345),
        ippkt(6, tcpseg(), 0x9876),
    ]
    out = struct.pack("<IHHIIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1)
    for i, p in enumerate(pkts):
        p = eth(p)
        out += struct.pack("<IIII", 1700000000 + i, 123456, len(p), len(p)) + p
    with open(path, "wb") as f:
        f.write(out)


def ipv4(data):
    src = socket.inet_ntoa(data[12:16])
    dst = socket.inet_ntoa(data[16:20])
    return {
        "id": struct.unpack("!H", data[4:6])[0],
        "proto": data[9],
        "src": src,
        "dst": dst,
        "payload": data[20:struct.unpack("!H", data[2:4])[0]],
    }


def decode(path):
    data = open(path, "rb").read()
    magic = data[:4]
    if magic != struct.pack("<I", 0xA1B2C3D4):
        raise SystemExit("fields.py: not the little-endian pcap made by make")
    pos = 24
    out = []
    while pos + 16 <= len(data):
        sec, usec, caplen, length = struct.unpack("<IIII", data[pos:pos + 16])
        pos += 16
        frame = data[pos:pos + caplen]
        pos += caplen
        if len(frame) < 14 or frame[12:14] != b"\x08\x00":
            continue
        ip = ipv4(frame[14:])
        p = ip["payload"]
        one = {"src": ip["src"], "dst": ip["dst"], "ipid": ip["id"], "proto": ip["proto"]}
        if ip["proto"] == 1:
            one.update({"icmp_type": p[0], "icmp_code": p[1]})
            if p[0] in (0, 8, 13, 14):
                one["icmp_id"] = struct.unpack("!H", p[4:6])[0]
            elif p[0] == 3 and len(p) >= 28:
                inner = ipv4(p[8:])
                if inner["proto"] == 17 and len(inner["payload"]) >= 4:
                    one["unreach_port"] = struct.unpack("!H", inner["payload"][2:4])[0]
        elif ip["proto"] == 17:
            one.update({"sport": struct.unpack("!H", p[:2])[0], "dport": struct.unpack("!H", p[2:4])[0],
                        "ulen": struct.unpack("!H", p[4:6])[0]})
            dns = p[8:]
            if one["dport"] == 53 or one["sport"] == 53:
                one["dns_id"] = struct.unpack("!H", dns[:2])[0]
                at, parts = 12, []
                while dns[at]:
                    n = dns[at]
                    at += 1
                    parts.append(dns[at:at + n].decode("ascii"))
                    at += n
                one["dns_name"] = ".".join(parts)
        elif ip["proto"] == 6:
            off = (p[12] >> 4) * 4
            one.update({"sport": struct.unpack("!H", p[:2])[0], "dport": struct.unpack("!H", p[2:4])[0],
                        "seq": struct.unpack("!I", p[4:8])[0], "ack": struct.unpack("!I", p[8:12])[0],
                        "win": struct.unpack("!H", p[14:16])[0], "payload_len": len(p) - off})
        out.append(one)
    return out


def output_entries(log):
    lines = open(log, errors="replace").read().splitlines()
    inside = False
    entries = []
    cur = ""
    for line in lines:
        line = line.strip()
        if line == "FIELDS-BEGIN":
            inside = True
            continue
        if line == "FIELDS-END":
            break
        if not inside or not line:
            continue
        if re.match(r"^\d\d:\d\d:\d\d\.\d+ ", line):
            if cur:
                entries.append(cur)
            cur = line
        elif cur:
            cur += " " + line
    if cur:
        entries.append(cur)
    return entries


def endpoint(entry):
    m = re.search(r"(\d+\.\d+\.\d+\.\d+)(?:\.(\d+))? > (\d+\.\d+\.\d+\.\d+)(?:\.(\d+))?: ", entry)
    if not m:
        raise ValueError("no endpoints in " + entry)
    return m.group(1), m.group(3), int(m.group(2) or 0), int(m.group(4) or 0)


def check_one(want, entry, errors, n):
    def bad(what):
        errors.append("packet %d: %s in %r" % (n + 1, what, entry))
    try:
        src, dst, sport, dport = endpoint(entry)
    except ValueError as e:
        errors.append("packet %d: %s" % (n + 1, e))
        return
    if (src, dst) != (want["src"], want["dst"]):
        bad("wrong IPv4 addresses")
    m = re.search(r"\bid (\d+),", entry)
    if not m or int(m.group(1)) != want["ipid"]:
        bad("wrong or missing IPv4 id")
    if want["proto"] == 1:
        if "icmp_id" in want:
            m = re.search(r"ICMP echo (request|reply), id (\d+), seq (\d+), length", entry)
            if not m:
                bad("no ICMP echo type/id")
            else:
                typ = 8 if m.group(1) == "request" else 0
                if typ != want["icmp_type"] or int(m.group(2)) != want["icmp_id"]:
                    bad("wrong ICMP type or id")
        elif want["icmp_type"] == 3 and want["icmp_code"] == 3:
            m = re.search(r"ICMP .* udp port (\d+) unreachable", entry)
            if not m or int(m.group(1)) != want.get("unreach_port", -1):
                bad("wrong or missing ICMP port-unreachable type, code or embedded port")
        else:
            bad("this decoder cannot verify this ICMP type and code")
    elif want["proto"] == 17:
        if (sport, dport) != (want["sport"], want["dport"]):
            bad("wrong UDP ports")
        if "dns_id" in want:
            m = re.search(r"(?:\[no cksum\] )?(\d+)\+ A\? ([A-Za-z0-9.-]+)\. \((\d+)\)", entry)
            if not m:
                bad("no DNS id/name/length")
            elif (int(m.group(1)), m.group(2), int(m.group(3))) != \
                    (want["dns_id"], want["dns_name"], want["ulen"] - 8):
                bad("wrong DNS id, name or UDP payload length")
        else:
            m = re.search(r"UDP, length (\d+)", entry)
            if not m or int(m.group(1)) != want["ulen"] - 8:
                bad("wrong or missing UDP length")
    elif want["proto"] == 6:
        if (sport, dport) != (want["sport"], want["dport"]):
            bad("wrong TCP ports")
        m = re.search(r"seq (\d+):(\d+), ack (\d+), win (\d+), length (\d+)", entry)
        if not m:
            bad("no TCP sequence/acknowledgment/window")
        else:
            seq = int(m.group(1))
            got = (seq, int(m.group(3)), int(m.group(4)), int(m.group(5)))
            exp = (want["seq"], want["ack"], want["win"], want["payload_len"])
            if got != exp or int(m.group(2)) != seq + want["payload_len"]:
                bad("wrong TCP sequence, acknowledgment, window or payload length")


def check(pcap, log):
    want = decode(pcap)
    entries = output_entries(log)
    errors = []
    if len(entries) != len(want):
        errors.append("tcpdump printed %d packets, the pcap has %d" % (len(entries), len(want)))
    for i in range(min(len(entries), len(want))):
        check_one(want[i], entries[i], errors, i)
    if errors:
        for e in errors:
            print("fields.py: " + e)
        return 1
    print("ok   fields: IPv4, ICMP, UDP, DNS and TCP fields match the pcap")
    return 0


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "make":
        make(sys.argv[2])
        return 0
    if len(sys.argv) == 4 and sys.argv[1] == "check":
        return check(sys.argv[2], sys.argv[3])
    sys.stderr.write("usage: fields.py make PCAP | fields.py check PCAP LOG\n")
    return 2


if __name__ == "__main__":
    sys.exit(main())
