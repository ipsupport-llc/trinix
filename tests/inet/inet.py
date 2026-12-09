# tests/inet/inet.py OUTDIR - the host side of tests/inet/run.sh: an HTTP
# server on 127.0.0.1 (the guest reaches it as 10.0.2.2), and a client
# that fetches the guest's httpd through the -N port forward, and a
# stream that the guest's closed end must reset (firehose, below).
import http.server, os, socket, sys, threading, time, urllib.request

out = sys.argv[1]
www = os.path.join(out, "www")
os.makedirs(www, exist_ok=True)
with open(os.path.join(www, "hi.txt"), "w") as f:
    f.write("hello from the host\n")
big = "".join("line %d of a file the guest fetches over TCP\n" % i for i in range(3000))
with open(os.path.join(www, "big.txt"), "w") as f:
    f.write(big)

class H(http.server.SimpleHTTPRequestHandler):
    def __init__(self, *a, **k): super().__init__(*a, directory=www, **k)
    def log_message(self, *a): pass

srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
threading.Thread(target=srv.serve_forever, daemon=True).start()
def forwarded(path, guestport):
    """the host port the emulator listens on for guestport: it picks a
    free one for -N 0:G and writes them to $TRIVM_FORWARDS (path)"""
    end = time.time() + 600
    while time.time() < end:
        try:
            with open(path) as f:
                for line in f:
                    h, g = line.split()
                    if int(g) == guestport: return int(h)
        except OSError:
            pass
        time.sleep(0.1)
    raise SystemExit("no forward for guest port %d in %s" % (guestport, path))

# firehose: 1000 bytes, then 4 s of quiet, then a stream that goes on
# until the guest's end resets it. The guest kills its reader after 2 s,
# with nothing left unread: only a reset of a closed connection that
# still receives data (RST, not a 30 s FIN_WAIT_2) stops the stream in
# time. The result goes to OUTDIR/firehose.
fh = socket.socket()
fh.bind(("127.0.0.1", 0))
fh.listen(1)
def firehose():
    c, _ = fh.accept()
    res = "firehose: no reset in 25 s"
    try:
        c.sendall(b"x" * 1000)
        time.sleep(4)
        c.settimeout(1)
        t0 = time.time()
        while time.time() - t0 < 25:
            try:
                c.send(b"z" * 4096)
            except socket.timeout:
                continue
            except OSError:
                res = "firehose reset after %.1f s" % (time.time() - t0)
                break
    finally:
        with open(os.path.join(out, "firehose.tmp"), "w") as f:
            f.write(res + "\n")
        os.rename(os.path.join(out, "firehose.tmp"), os.path.join(out, "firehose"))
fht = threading.Thread(target=firehose, daemon=True)
fht.start()

# A single 20,000-byte message each way, with every byte checked.
udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
udp_data = (bytes(range(251)) * 80)[:20000]
if udp.getsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF) < len(udp_data):
    udp.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, len(udp_data))
udp.bind(("127.0.0.1", 0))

def datagram():
    with udp:
        data, peer = udp.recvfrom(65536)
        if data != udp_data:
            raise ValueError(f"UDP echo received {len(data)} bytes with unexpected contents")
        udp.sendto(data, peer)

bulk = socket.socket()
bulk.bind(("127.0.0.1", 0))
bulk.listen(1)

def bulk_download():
    with bulk:
        c, _ = bulk.accept()
        with c:
            c.settimeout(90)
            size = 4 * 1024 * 1024
            c.sendall((bytes(range(251)) * (size // 251 + 1))[:size])
            c.shutdown(socket.SHUT_WR)

threading.Thread(target=datagram, daemon=True).start()
threading.Thread(target=bulk_download, daemon=True).start()

with open(os.path.join(out, "ports.tmp"), "w") as f:
    f.write("%d\n%d\n%d\n%d\n" % (srv.server_address[1], fh.getsockname()[1],
                               udp.getsockname()[1], bulk.getsockname()[1]))
os.rename(os.path.join(out, "ports.tmp"), os.path.join(out, "ports"))
fwd = forwarded(os.path.join(out, "fwd"), 8080)
back = forwarded(os.path.join(out, "fwd"), 9999)

# fetch the guest's page once its httpd is up, then tell the guest how
# it went through the second forward (it waits there with nc -l): no
# step depends on how fast either side is
result = "no answer"
end = time.time() + 600
while time.time() < end:
    try:
        body = urllib.request.urlopen("http://127.0.0.1:%d/g.txt" % fwd, timeout=5).read().decode()
        result = "ok" if body == "guest page\n" else "bad body %r" % body
        break
    except Exception:
        time.sleep(0.2)
while time.time() < end:
    try:
        c = socket.create_connection(("127.0.0.1", back), timeout=5)
        c.sendall(("HOST-RESULT " + result + "\n").encode())
        c.close()
        break
    except Exception:
        time.sleep(0.2)
fht.join(40)                       # its result, before this process ends
