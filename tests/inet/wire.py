"""Check the guest-facing Ethernet capture from the inet suites."""
import collections
import struct
import sys

GUEST = bytes((10, 0, 2, 15))
SIZE = 4 * 1024 * 1024
UDP_LEN = 20008
MASK = (1 << 32) - 1


def word(data, off):
    return int.from_bytes(data[off:off + 2], "big")


def frames(path):
    with open(path, "rb") as f:
        magic = f.read(24)[:4]
        endian = {b"\xd4\xc3\xb2\xa1": "<", b"\xa1\xb2\xc3\xd4": ">"}[magic]
        # The suite is time-limited. A generous record cap also bounds a bad capture.
        for _ in range(1_000_000):
            record = f.read(16)
            if not record:
                return
            sec, usec, n, _ = struct.unpack(endian + "IIII", record)
            assert 14 <= n <= 1514
            frame = f.read(n)
            assert len(frame) == n
            if frame[12:14] == b"\x08\x00":
                yield sec + usec / 1e6, frame[14:]
        raise AssertionError("too many frames")


def syn_scale(tcp):
    end = (tcp[12] >> 4) * 4
    i = 20
    for _ in range(40):
        if i >= end or tcp[i] == 0:
            break
        if tcp[i] == 1:
            i += 1
            continue
        n = tcp[i + 1]
        assert 2 <= n <= end - i
        if tcp[i] == 3:
            assert n == 3
            return tcp[i + 2]
        i += n
    return None


def check(path, udp_port, bulk_port, guest_shift):
    fragments = collections.defaultdict(dict)
    udp_ids = {}
    guest_syn = gateway_syn = guest_synack = gateway_syn_forward = False
    start = first_data = first_ack = done = None
    sent = acked = peak = 0
    for now, ip in frames(path):
        hl, total = (ip[0] & 15) * 4, word(ip, 2)
        assert 20 <= hl <= total <= len(ip)
        src, dst, payload = ip[12:16], ip[16:20], ip[hl:total]
        outgoing = src == GUEST
        if ip[9] == 17:
            frag = word(ip, 6)
            off, more = (frag & 8191) * 8, bool(frag & 8192)
            if not (off or more):
                continue
            key = (src, dst, word(ip, 4))
            fragments[key][off] = (len(payload), more)
            if not off and word(payload, 2 if outgoing else 0) == udp_port:
                assert word(payload, 4) == UDP_LEN
                udp_ids[outgoing] = key
        elif ip[9] == 6:
            sport, dport, seq, ack = struct.unpack_from("!HHII", payload)
            flags = payload[13]
            if flags & 2 and (sport if outgoing else dport) == 8080:
                assert syn_scale(payload) == (guest_shift if outgoing else 1)
                if outgoing:
                    guest_synack |= bool(flags & 16)
                else:
                    gateway_syn_forward |= not flags & 16
            if (dport if outgoing else sport) != bulk_port:
                continue
            if flags & 2:
                assert syn_scale(payload) == (guest_shift if outgoing else 1)
                if outgoing:
                    guest_syn = True
                else:
                    gateway_syn = True
                    start = (seq + 1) & MASK
                continue
            assert start is not None
            if outgoing and flags & 16:
                advance = (ack - start) & MASK
                if 0 < advance <= SIZE + 1:
                    if first_ack is None:
                        first_ack = now
                    acked = max(acked, advance)
                    if acked >= SIZE and done is None:
                        done = now
            if not outgoing:
                n = len(payload) - (payload[12] >> 4) * 4
                if n:
                    if first_data is None:
                        first_data = now
                    sent = max(sent, ((seq - start) & MASK) + n)
                    peak = max(peak, sent - acked)

    assert set(udp_ids) == {True, False}, "missing either UDP fragment train"
    for key in udp_ids.values():
        end = 0
        for off, (n, more) in sorted(fragments[key].items()):
            assert off == end and more == (off + n < UDP_LEN)
            assert not more or n % 8 == 0
            end += n
        assert end == UDP_LEN
    print("ok   wire UDP fragments in both directions")
    assert guest_syn and gateway_syn and guest_synack and gateway_syn_forward, "missing SYN options"
    print(f"ok   wire TCP window scale {guest_shift} from the guest, 1 from the gateway, active and passive opens")
    assert first_data is not None and done is not None, "incomplete bulk trace"
    assert first_ack - first_data >= .095, "expected a 100 ms delay on gateway TCP frames"
    assert peak > 65535, f"only {peak} bytes in flight"
    print(f"ok   delayed 4 MiB TCP transfer in {done - first_data:.2f} s, {peak} bytes in flight")


if __name__ == "__main__":
    try:
        check(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4]) if len(sys.argv) > 4 else 1)
    except (AssertionError, OSError, KeyError, struct.error) as e:
        sys.exit(f"FAIL wire capture: {e}")
