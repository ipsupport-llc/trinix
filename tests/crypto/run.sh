#!/bin/sh
# tests/crypto/run.sh - the crypto port (ports/crypto, what dropbear
# needs): known-answer vectors inside trinix (cryptotest kat), then
# fresh random inputs computed both inside trinix and on the host
# (python3 for hashes, HMAC, Poly1305, bignums and DH; openssl for
# AES-CTR, ChaCha20, RSA, X25519, Ed25519, ECDH and ECDSA). Files go in
# with tfs put/putb, results come back with tfs cat/getb.
# CRYPTO_PART=light runs the fast half, =math the bignum and public-key
# half (run-all runs both side by side); unset, everything in one boot.
cd "$(dirname "$0")/../.."
fail=0
PART=${CRYPTO_PART:-all}
case $PART in
all|light) N=crypto ;;
math) N=cryptobn ;;
*) echo "FAIL crypto: CRYPTO_PART is all, light or math"; exit 2 ;;
esac
D=out/test-$N.img
W=out/test-$N
rm -rf $W && mkdir -p $W
OPENSSL=${OPENSSL:-openssl}
$OPENSSL version >/dev/null 2>&1 || { echo "FAIL crypto: no openssl on the host"; exit 1; }
sh os/mkdisk.sh $D >/dev/null
out/tfs put $D tests/lib/autologin /etc/autologin

# the inputs, the guest script ($W/t.sh) and the host's answers ($W/want)
python3 -I - "$W" "$D" "$OPENSSL" "$PART" <<'EOF' || exit 1
import hashlib, hmac, os, random, re, subprocess, sys
W, D, OPENSSL, PART = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
rnd = random.Random(int.from_bytes(os.urandom(8), 'little'))
script, want, skip, ran = [], [], [], []

def heavy(name):
    return name == 'kat' or bool(re.match(r'^(bn|dh14|rsa|x25519|ecdh|ecdsa)', name))
def use(name):
    return PART == 'all' or heavy(name) == (PART == 'math')

def run(*args, data=None):
    return subprocess.run(list(args), input=data, capture_output=True, check=True).stdout
def ssl(*args, data=None):
    return run(OPENSSL, *args, data=data)
def put(host, guest, binary=False):
    subprocess.run(['out/tfs', 'putb' if binary else 'put', D, host, guest], check=True, capture_output=True)
def rbytes(n):
    return bytes(rnd.randrange(256) for _ in range(n))
def wfile(name, data):
    p = os.path.join(W, name)
    open(p, 'wb' if isinstance(data, bytes) else 'w').write(data)
    return p
def bfile(name, data):          # a byte file in /tmp/c on the guest
    put(wfile(name, data), '/tmp/c/' + name, True)
    return '/tmp/c/' + name
def hfile(name, text):          # a text (hex) file
    put(wfile(name, text), '/tmp/c/' + name)
    return '@/tmp/c/' + name
def cmd(name, line, answer=None):
    if not use(name):
        return
    ran.append(name)
    script.append('cryptotest %s > /tmp/o/%s' % (line, name))
    if answer is not None:
        want.append('%s %s' % (name, answer))
def works(*args):
    try:
        ssl(*args); return True
    except Exception:
        return False

subprocess.run(['out/tfs', 'mkdir', D, '/tmp/c'], check=True)
subprocess.run(['out/tfs', 'mkdir', D, '/tmp/o'], check=True)
cmd('kat', 'kat -q')

# hashes and HMAC: lengths around the block boundaries
lens = [0, 1, 3, 55, 56, 57, 63, 64, 65, 111, 112, 113, 127, 128, 129, 1000, 4097]
files = []
for n in lens:
    data = rbytes(n)
    files.append((bfile('m%d' % n, data), data))
for alg in ['sha1', 'sha256', 'sha384', 'sha512']:
    cmd('hash_' + alg, 'hash %s %s' % (alg, ' '.join(f for f, _ in files)),
        ','.join(hashlib.new(alg, d).hexdigest() for _, d in files))
for i, kl in enumerate([1, 16, 64, 65, 131]):
    key = rbytes(kl)
    f, data = files[(5 * i + 3) % len(files)]
    for alg in ['sha1', 'sha256', 'sha512']:
        cmd('hmac_%s_%d' % (alg, i), 'hmac %s %s %s' % (alg, key.hex(), f), hmac.new(key, data, alg).hexdigest())

# AES-CTR: big-endian 128-bit counter, one IV that carries across words
big = rbytes(3077)
bigf = bfile('big', big)
for kl, iv in [(16, rbytes(16)), (32, rbytes(16)), (16, bytes(8) + b'\xff' * 7 + b'\xfe')]:
    key = rbytes(kl)
    name = 'aes%d_%s' % (kl * 8, iv[-1:].hex())
    wfile(name + '.want', ssl('enc', '-aes-%d-ctr' % (kl * 8), '-K', key.hex(), '-iv', iv.hex(), data=big))
    cmd(name, 'aesctr %s %s %s /tmp/c/%s.out' % (key.hex(), iv.hex(), bigf, name))
    if use(name): want.append('%s file' % name)

# ChaCha20: the RFC 8439 form (32-bit counter, 96-bit nonce) and the
# SSH form dropbear uses (64-bit counter, 64-bit nonce). openssl's
# 16-byte IV is the state's words 12..15: the counter, then the nonce.
key, nonce = rbytes(32), rbytes(12)
if works('enc', '-chacha20', '-K', key.hex(), '-iv', bytes(16).hex(), '-in', '/dev/null'):
    wfile('chacha.want', ssl('enc', '-chacha20', '-K', key.hex(), '-iv', ((5).to_bytes(4, 'little') + nonce).hex(), data=big))
    cmd('chacha', 'chacha %s %s 5 %s /tmp/c/chacha.out' % (key.hex(), nonce.hex(), bigf))
    if use('chacha'): want.append('chacha file')
    n8 = nonce[:8]
    for c in [0, 1]:
        wfile('chacha64_%d.want' % c, ssl('enc', '-chacha20', '-K', key.hex(), '-iv', (c.to_bytes(8, 'little') + n8).hex(), data=big))
        cmd('chacha64_%d' % c, 'chacha64 %s %s %d %s /tmp/c/chacha64_%d.out' % (key.hex(), n8.hex(), c, bigf, c))
        if use('chacha64_%d' % c): want.append('chacha64_%d file' % c)
else:
    skip.append('chacha20')

# Poly1305
def poly1305(k, m):
    r = int.from_bytes(k[:16], 'little') & 0x0ffffffc0ffffffc0ffffffc0fffffff
    s, p, a = int.from_bytes(k[16:], 'little'), (1 << 130) - 5, 0
    for i in range(0, len(m), 16):
        a = (a + int.from_bytes(m[i:i + 16] + b'\x01', 'little')) * r % p
    return ((a + s) % (1 << 128)).to_bytes(16, 'little')
for i, (f, data) in enumerate(files[::3]):
    key = rbytes(32) if i != 1 else b'\xff' * 32
    cmd('poly_%d' % i, 'poly1305 %s %s' % (key.hex(), f), poly1305(key, data).hex())

# bignums: random sizes and digit patterns (all-ones, zero digits),
# the comba limits (MP_WARRAY, MP_MAXFAST) and both Montgomery paths
def num(bits):
    kind = rnd.randrange(4)
    if kind == 0: return (1 << bits) - 1
    if kind == 1: return (1 << bits) - (1 << rnd.randrange(bits))
    if kind == 2: return rnd.getrandbits(bits) & ~(((1 << 64) - 1) << rnd.randrange(max(1, bits - 64))) | 1 << (bits - 1)
    return rnd.getrandbits(bits) | 1 << (bits - 1)
lines, ans = [], []
def op(o, *a):
    lines.append(o + ' ' + ' '.join('%x' % x for x in a))
for bits in [8, 16, 17, 100, 256, 521, 1024, 2048, 4096, 9000]:
    a, b = num(bits), num(rnd.randrange(8, bits + 9))
    op('mul', a, b); ans.append('%x' % (a * b))
    op('sqr', a); ans.append('%x' % (a * a))
    op('add', a, b); ans.append('%x' % (a + b))
    op('sub', a, b); ans.append('%x' % (a - b) if a >= b else '-%x' % (b - a))
    q, r = divmod(a, b)
    op('div', a, b); ans.append('%x %x' % (q, r))
a = (1 << 8160) - 1                         # 510 all-ones digits
op('mul', a, a); ans.append('%x' % (a * a))
op('sqr', a); ans.append('%x' % (a * a))
m = (1 << 8176) - 1                         # 511 all-ones digits, odd
e = (1 << 16) + 1
b = rnd.getrandbits(8170)
op('exptmod', b, e, m); ans.append('%x' % pow(b, e, m))
op('exptmod', m - 1, e, m); ans.append('%x' % pow(m - 1, e, m))
for bits in [64, 256, 1024, 2048, 3072, 8200]:
    m = num(bits) | 1
    a, e = rnd.getrandbits(bits) % m, num(17 if bits > 4096 else min(bits, 1024 if bits <= 1024 else 160))
    op('exptmod', a, e, m); ans.append('%x' % pow(a, e, m))
    op('mulmod', a, e, m); ans.append('%x' % (a * e % m))
    m2 = m + 1                                  # even: not Montgomery
    if bits <= 1024:
        op('exptmod', a, e, m2); ans.append('%x' % pow(a, e, m2))
    if bits <= 2048:
        try:
            ans.append('%x' % pow(a, -1, m)); op('invmod', a, m)
        except ValueError:
            pass
# primes as dropbear's genrsa.c finds them (the next prime above a
# random number), and a Mersenne prime and a product of two primes
def isprime(n):
    if n < 2: return False
    for p in [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37]:
        if n % p == 0: return n == p
    d, s = n - 1, 0
    while d % 2 == 0: d, s = d // 2, s + 1
    for a in [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53] + [rnd.randrange(2, n - 1) for _ in range(8)]:
        x = pow(a, d, n)
        if x in (1, n - 1): continue
        for _ in range(s - 1):
            x = x * x % n
            if x == n - 1: break
        else:
            return False
    return True
def nextprime(n):
    n += 1
    while not isprime(n): n += 1
    return n
for bits in [20, 64, 256]:
    a = rnd.getrandbits(bits) | 1 << (bits - 1)
    op('nextprime', a); ans.append('%x' % nextprime(a))
p, q = nextprime(rnd.getrandbits(64)), nextprime(rnd.getrandbits(64))
for n in [(1 << 521) - 1, p * q, p]:
    op('isprime', n); ans.append('%x' % (1 if isprime(n) else 0))
put(wfile('bn.txt', '\n'.join(lines) + '\n'), '/tmp/c/bn.txt')
cmd('bn', 'bn /tmp/c/bn.txt', '|'.join(ans))

# DH group14 (RFC 3526)
P14 = int('FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DD'
          'EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED'
          'EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F'
          '83655D23DCA3AD961C62F356208552BB9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B'
          'E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF6955817183995497CEA956AE515D2261898FA0510'
          '15728E5A8AACAA68FFFFFFFFFFFFFFFF', 16)
x = rnd.getrandbits(2048) % P14
cmd('dh14', 'dh14 %s' % hfile('dhx', '%x' % x), '%x' % pow(2, x, P14))

msg = rbytes(300)
msgf = bfile('msg', msg)
wfile('msg', msg)

# RSA-2048: dropbear's blinded PKCS#1 v1.5 rsa-sha2-256 is deterministic
ssl('genpkey', '-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:2048', '-out', W + '/rsa.pem')
t = ssl('pkey', '-in', W + '/rsa.pem', '-text', '-noout').decode()
fields, cur = {}, None
for l in t.splitlines():
    m = re.match(r'^(\w+):\s*(.*)$', l)
    if m:
        cur = m.group(1)
        mm = re.match(r'(\d+) \(0x([0-9a-f]+)\)', m.group(2))
        fields[cur] = mm.group(2) if mm else ''
    elif cur and l.startswith(' '):
        fields[cur] += l.strip().replace(':', '')
rk = '\n'.join('%x' % int(fields[k], 16) for k in ['modulus', 'publicExponent', 'privateExponent', 'prime1', 'prime2']) + '\n'
put(wfile('rsa.key', rk), '/tmp/c/rsa.key')
sig = ssl('dgst', '-sha256', '-sign', W + '/rsa.pem', W + '/msg')
cmd('rsasign', 'rsasign /tmp/c/rsa.key %s' % msgf, sig.hex())
cmd('rsaverify', 'rsaverify /tmp/c/rsa.key %s %s' % (hfile('rsasig', sig.hex()), msgf), 'good')
bad = bytearray(sig); bad[100] ^= 4
cmd('rsabad', 'rsaverify /tmp/c/rsa.key %s %s' % (hfile('rsabad', bytes(bad).hex()), msgf), 'bad')

# X25519 and Ed25519
X_PRIV, X_PUB = '302e020100300506032b656e04220420', '302a300506032b656e032100'
E_PRIV = '302e020100300506032b657004220420'
if works('genpkey', '-algorithm', 'X25519'):
    for i in range(2):
        k, peer = rbytes(32), rbytes(32)
        wfile('xk%d.der' % i, bytes.fromhex(X_PRIV) + k)
        wfile('xp%d.der' % i, bytes.fromhex(X_PRIV) + peer)
        u = ssl('pkey', '-inform', 'DER', '-in', W + '/xp%d.der' % i, '-pubout', '-outform', 'DER')[-32:]
        wfile('xu%d.der' % i, bytes.fromhex(X_PUB) + u)
        z = ssl('pkeyutl', '-derive', '-keyform', 'DER', '-inkey', W + '/xk%d.der' % i,
                '-peerform', 'DER', '-peerkey', W + '/xu%d.der' % i)
        cmd('x25519_%d' % i, 'x25519 %s %s' % (k.hex(), u.hex()), z.hex())
else:
    skip.append('x25519')
def edsig(sk, m):
    wfile('es.der', bytes.fromhex(E_PRIV) + sk)
    wfile('es.msg', m)
    pk = ssl('pkey', '-inform', 'DER', '-in', W + '/es.der', '-pubout', '-outform', 'DER')[-32:]
    return pk, ssl('pkeyutl', '-sign', '-rawin', '-keyform', 'DER', '-inkey', W + '/es.der', '-in', W + '/es.msg')
try:
    edsig(rbytes(32), b'x'); haved = True
except Exception:
    haved = False
if haved:
    for i in range(8):
        sk, m = rbytes(32), rbytes(rnd.randrange(1, 300))
        pk, sg = edsig(sk, m)
        mf = bfile('edm%d' % i, m)
        cmd('edsign_%d' % i, 'edsign %s %s %s' % (sk.hex(), pk.hex(), mf), sg.hex())
    sk = rbytes(32)
    wfile('ek.der', bytes.fromhex(E_PRIV) + sk)
    pk = ssl('pkey', '-inform', 'DER', '-in', W + '/ek.der', '-pubout', '-outform', 'DER')[-32:]
    esig = ssl('pkeyutl', '-sign', '-rawin', '-keyform', 'DER', '-inkey', W + '/ek.der', '-in', W + '/msg')
    cmd('edsign', 'edsign %s %s %s' % (sk.hex(), pk.hex(), msgf), esig.hex())
    cmd('edverify', 'edverify %s %s %s' % (pk.hex(), esig.hex(), msgf), 'good')
    bad = bytearray(esig); bad[40] ^= 1
    cmd('edbad', 'edverify %s %s %s' % (pk.hex(), bytes(bad).hex(), msgf), 'bad')
    cmd('edkey', 'edkey')        # checked after the run: the host derives pk from sk
else:
    skip.append('ed25519')

# ECDH and ECDSA on the three NIST curves (dropbear: SHA-256/384/512)
def ec_key(name, curve):
    ssl('genpkey', '-algorithm', 'EC', '-pkeyopt', 'ec_paramgen_curve:' + curve, '-out', W + '/' + name + '.pem')
    t = ssl('pkey', '-in', W + '/' + name + '.pem', '-text', '-noout').decode()
    f, cur = {}, None
    for l in t.splitlines():
        if re.match(r'^(priv|pub):', l): cur = l.split(':')[0]; f[cur] = ''
        elif cur and l.startswith('    '): f[cur] += l.strip().replace(':', '')
        else: cur = None
    ssl('pkey', '-in', W + '/' + name + '.pem', '-pubout', '-out', W + '/' + name + '.pub')
    return f['priv'], f['pub']
def der_ints(d):
    assert d[0] == 0x30
    i = 2 if d[1] < 0x80 else 2 + (d[1] & 0x7f)
    out = []
    while i < len(d):
        n = d[i + 1]; out.append(int.from_bytes(d[i + 2:i + 2 + n], 'big')); i += 2 + n
    return out
for bits, curve, h in [(256, 'prime256v1', 'sha256'), (384, 'secp384r1', 'sha384'), (521, 'secp521r1', 'sha512')]:
    pa, qa = ec_key('ea%d' % bits, curve)
    pb, qb = ec_key('eb%d' % bits, curve)
    z = ssl('pkeyutl', '-derive', '-inkey', W + '/ea%d.pem' % bits, '-peerkey', W + '/eb%d.pub' % bits)
    cmd('ecdh%d' % bits, 'ecdh %d %s %s' % (bits, pa, qb), z.hex())
    r, s = der_ints(ssl('dgst', '-' + h, '-sign', W + '/ea%d.pem' % bits, W + '/msg'))
    cmd('ecdsaverify%d' % bits, 'ecdsaverify %d %s %x %x %s' % (bits, qa, r, s, msgf), 'good')
    if bits == 256:
        cmd('ecdsabad%d' % bits, 'ecdsaverify %d %s %x %x %s' % (bits, qa, r, s ^ 2, msgf), 'bad')
    cmd('ecdsasign%d' % bits, 'ecdsasign %d %s %s' % (bits, pa, msgf))   # the host verifies it

cmd('rand1', 'random 64')
cmd('rand2', 'random 64')
script.append('shutdown 0')
open(os.path.join(W, 't.sh'), 'w').write('\n'.join(script) + '\n')
put(os.path.join(W, 't.sh'), '/tmp/c/t.sh')
open(os.path.join(W, 'want'), 'w').write('\n'.join(want) + '\n')
open(os.path.join(W, 'skip'), 'w').write(' '.join(skip))
open(os.path.join(W, 'commands'), 'w').write('\n'.join(ran) + '\n')
EOF

timeout -k 10 1800 out/trivm -q -d $D out/bios.trx > $W/console 2>&1 <<'EOS'
sh /tmp/c/t.sh
EOS
grep -q "trinix: shutdown" $W/console || { echo "FAIL crypto: trinix did not shut down"; tail -20 $W/console; fail=1; }

# compare: the guest's outputs against the host's answers
python3 -I - "$W" "$D" "$OPENSSL" <<'EOF' || fail=1
import os, subprocess, sys
W, D, OPENSSL = sys.argv[1], sys.argv[2], sys.argv[3]
bad = 0
def got(name):
    r = subprocess.run(['out/tfs', 'cat', D, '/tmp/o/' + name], capture_output=True, text=True)
    return r.stdout.strip()
def gotb(name):
    p = os.path.join(W, name + '.got')
    subprocess.run(['out/tfs', 'getb', D, '/tmp/c/' + name + '.out', p], check=True, capture_output=True)
    return open(p, 'rb').read()
def fail(msg):
    global bad
    bad = 1
    print('FAIL crypto: ' + msg)
def ssl(*args):
    return subprocess.run([OPENSSL] + list(args), capture_output=True)
ran = set(open(os.path.join(W, 'commands')).read().split())
if 'kat' in ran:
    k = got('kat')
    if not k.endswith(', 0 failed') or 'FAIL' in k:
        fail('known answers: ' + k.replace('\n', '; '))
for l in open(os.path.join(W, 'want')).read().split('\n'):
    if not l: continue
    name, w = l.split(' ', 1)
    if w == 'file':
        if gotb(name) != open(os.path.join(W, name + '.want'), 'rb').read():
            fail(name + ': output differs from openssl')
        continue
    sep = '|' if name == 'bn' else ','
    g = got(name).replace('\n', sep)
    if g != w:
        gl, wl = g.split(sep), w.split(sep)
        i = next((i for i in range(min(len(gl), len(wl))) if gl[i] != wl[i]), min(len(gl), len(wl)))
        fail('%s, item %d of %d: got %s, want %s' % (name, i, len(wl), (gl[i] if i < len(gl) else '-')[:100],
                                                   (wl[i] if i < len(wl) else '-')[:100]))
msg = os.path.join(W, 'msg')
skip = open(os.path.join(W, 'skip')).read().split()
if 'ed25519' not in skip and 'edkey' in ran:
    sk, pk = got('edkey').split()
    open(os.path.join(W, 'nk.der'), 'wb').write(bytes.fromhex('302e020100300506032b657004220420' + sk))
    r = ssl('pkey', '-inform', 'DER', '-in', os.path.join(W, 'nk.der'), '-pubout', '-outform', 'DER')
    if r.returncode or r.stdout[-32:].hex() != pk:
        fail('edkey: the public key is not the one of the secret key')
def der(*ints):
    body = b''
    for x in ints:
        b = x.to_bytes((x.bit_length() + 8) // 8, 'big')
        body += bytes([2, len(b)]) + b
    return bytes([0x30, 0x81, len(body)]) + body if len(body) > 127 else bytes([0x30, len(body)]) + body
for bits, h in [(256, 'sha256'), (384, 'sha384'), (521, 'sha512')]:
    if 'ecdsasign%d' % bits not in ran:
        continue
    try:
        r, s = (int(x, 16) for x in got('ecdsasign%d' % bits).split())
    except ValueError:
        fail('ecdsasign%d: no signature' % bits); continue
    p = os.path.join(W, 'sig%d.der' % bits)
    open(p, 'wb').write(der(r, s))
    v = ssl('dgst', '-' + h, '-verify', os.path.join(W, 'ea%d.pub' % bits), '-signature', p, msg)
    if v.returncode:
        fail('ecdsasign%d: openssl does not verify the signature' % bits)
if 'rand1' in ran:
    r1, r2 = got('rand1'), got('rand2')
    if len(r1) != 128 or len(r2) != 128 or r1 == r2:
        fail('random: %s %s' % (r1, r2))
if skip:
    print('     (crypto: openssl here has no %s; not checked)' % ', '.join(skip))
sys.exit(bad)
EOF
[ $fail -eq 0 ] && echo "ok   $N (cryptotest known answers; hashes, HMAC, AES-CTR, ChaCha20, Poly1305, bignums, DH, RSA, X25519, Ed25519, ECDH, ECDSA agree with the host)"
rm -f $D
exit $fail
