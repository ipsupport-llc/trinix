# tls: a TLS 1.3 client for trinix

trinix's own code (no upstream), on the crypto port (ports/crypto:
libtomcrypt, libtommath, dropbear's curve25519.c). It gives Tryton
`ssl` and `https://` for `urlopen` (docs/TRYTON-NET.md), `wget
https://...`, and the tool `tlsget`. The CA bundle is third-party data (below).

## What it does

- **TLS 1.3 only** (RFC 8446), client side, full handshakes: no
  resumption, no 0-RTT, no client certificates (a CertificateRequest
  gets an empty Certificate), no TLS 1.2. Servers that do not speak 1.3
  answer with a handshake_failure alert (the badssl.com test hosts, for
  example).
- **Key exchange:** X25519 only. A server that wants another group asks
  with a HelloRetryRequest; that ends the handshake with a clear error.
- **Cipher suites:** TLS_CHACHA20_POLY1305_SHA256 (offered first: the
  crypto port's ChaCha20 and Poly1305 are the fast ones here),
  TLS_AES_128_GCM_SHA256 (the suite every TLS 1.3 server must have) and
  TLS_AES_256_GCM_SHA384 (what OpenSSL servers that keep their own
  order pick first; SHA-384 then drives the key schedule: the
  transcript is hashed both ways until the ServerHello names the
  suite).
  AES-GCM is the port's AES (CTR blocks on trits) plus GHASH in gcm.c:
  Shoup's 4-bit tables - on 32-bit words with native shifts on the
  binary machines, and on trivm as eight 16-bit chunks kept as trits
  (XOR and the 4-bit shift are one instruction each there, where the
  word form's divisions and XOR helpers cost 2018M instructions a
  megabyte; `tlsget -g KB` measures it). On an x86-64 with PCLMULQDQ
  and SSSE3 the same multiply is one carry-less product a block
  (ghashx_mult in libc, behind <cpuid.h>), and the port's AES there
  is AES-NI; the table form stays as the fallback. Where the machine
  has a crypto engine (crypto(4): the VisionFive 2's), each AES-GCM
  record goes to /dev/crypto instead, and the client offers the two
  AES suites first: on the board 32 MB over https came in 1.44 s with
  AES-128-GCM and 1.55 s with AES-256-GCM (which a Python/OpenSSL
  server chose by itself), 7.2 s with this code's AES-GCM and 3.8 s
  with ChaCha20-Poly1305 (2026-12-11, a local server).
- **Signatures** the client accepts in CertificateVerify:
  ecdsa_secp256r1_sha256, ecdsa_secp384r1_sha384, ed25519,
  rsa_pss_rsae_sha256/384/512; in certificates also RSA PKCS#1 v1.5
  with SHA-256/384/512 and ECDSA with SHA-512.
- Middlebox compatibility: a 32-byte legacy session id, a
  ChangeCipherSpec before the client's Finished, the server's ignored.
- After the handshake: NewSessionTicket is ignored, KeyUpdate is obeyed
  (and answered when asked), close_notify reads as the end, and so does
  a connection closed between records (CPython's suppress_ragged_eofs);
  one closed inside a record is an error.

## Certificate verification

What is checked, in OpenSSL's order and with its verify codes, which
CPython shows as `verify_code` and `verify_message`:

1. The chain is built from the server's certificate by issuer name
   (the DER of the Name, byte for byte) and, when both certificates have
   them, matching key identifiers (authority's to subject's, as OpenSSL
   matches them), to a certificate of the trust store; intermediates
   come from the server's list, in any order. When several candidates
   have the name, the one whose signature verifies is taken. Any certificate of the store is a trust anchor (CPython 3.13+
   sets VERIFY_X509_PARTIAL_CHAIN too). No anchor: 20 "unable to get
   local issuer certificate"; a self-signed server certificate: 18; a
   self-signed one further up: 19; more than ten: 22.
2. Extensions: an unknown critical extension fails (34; name
   constraints count as unknown, policy extensions are accepted
   without policy processing); every issuer must have basicConstraints
   CA:TRUE (24), keyCertSign if it has keyUsage (32), and its path
   length constraint (25); an extendedKeyUsage on the server
   certificate must allow serverAuth (26).
3. The name (RFC 6125, as CPython asks OpenSSL): subjectAltName only,
   never the subject's CN; dNSName case-insensitively, `*` only as the
   whole first label and not right under a top-level label; an IPv4
   address against iPAddress entries. Mismatch: 62 "Hostname mismatch,
   certificate is not valid for 'x'." or 64 for an address.
4. From the anchor down: RSA keys of at least 2048 bits (66, 67), no
   SHA-1 signatures (68), each signature (7), and notBefore/notAfter
   against the clock (9, 10), the anchor's too. The outer and inner
   signature algorithms of a certificate must be the same.
5. Then the server's CertificateVerify over the transcript, with the
   server certificate's key, and its Finished.

Not checked: revocation (no CRL, no OCSP, no stapling), Certificate
Transparency, name constraints (refused when critical, ignored
otherwise), policies, the issuer and serial number form of the
authority key identifier, the canonical (case- and space-folded) comparison of names that OpenSSL
does, RSA-PSS-keyed certificates (id-RSASSA-PSS keys) and P-521. The
code is not constant-time. Dates use the machine's clock (time()).

## Randomness

The client random, the session id and the X25519 key come from the
crypto port's genrandom(): libtomcrypt's ChaCha20 PRNG seeded from
/dev/urandom, which is the kernel's ChaCha20 generator fed by the
emulator's ENTROPY register (the host's getentropy(); os/kernel/random.c,
ports/crypto/TRINIX.md). With an emulator without that register the
kernel falls back to the clock and says so in its boot log; TLS is not
secure then.

## The CA bundle

cacert.pem, installed as /etc/ssl/certs/ca-certificates.crt: the 118
certificates of curl's extract of Mozilla's root store (certdata.txt as
of 2026-11-05 04:12:01 GMT), https://curl.se/ca/cacert.pem, sha256
427c064216761a1e72a8b30f0d954d08cb6e4435a82091fb865afd20c8497285 (the
value of cacert.pem.sha256 next to it; fetched 2026-11-27). Only the
PEM blocks are kept (the names and comments, one of them not ASCII, are
dropped). License: Mozilla Public License 2.0, LICENSE.MPL. To update:
fetch both files, check the sum, and keep the PEM blocks again.

## Files

| file | what |
|---|---|
| tls.h | the API (tls_new, tls_handshake, tls_read, tls_write, tls_close, tls_ca_load) |
| tlsint.h | the inside: records, keys, certificates |
| record.c | records, AEAD (ChaCha20-Poly1305 per RFC 8439, AES-128-GCM), alerts, HKDF and the key schedule |
| gcm.c | GHASH |
| handshake.c | ClientHello, the server's flight, Finished, application data, KeyUpdate |
| x509.c | DER and the certificate fields |
| verify.c | trust anchors from PEM, RSA (PKCS#1 v1.5, PSS), ECDSA, Ed25519 |
| chain.c | chain building and the checks above |
| tytls.c | Tryton's ssl module (os/include/tryton.h) |
| tlsget.c | the tool |
| wget.c | wget, http and https (docs/NET.md); here because it links libtls.a |

The build makes libtls.a: these objects (less tlsget and wget) and the crypto
port's in one archive, installed as /usr/lib/libtls.a. ty adds it to
the link of a program that imports ssl or urllib.request, whose main()
then calls ty_ssl_init() to give urlopen its https hook.

## tlsget

```
tlsget [-k] [-q] [-s chacha|aes|aes256] [-c CAFILE] [-n NAME] HOST PORT [PATH]
tlsget -t
tlsget -g KB
```

Connects, prints the suite and the handshake's time and user-mode
instructions, then GETs PATH over HTTP/1.0. -k skips verification, -n
checks the certificate for NAME, -s offers one suite only. `tlsget -t`
runs the known-answer tests: the GCM specification's test case 4
(AES-128, ciphertext and tag) and the key schedule values of RFC 8448
section 3.

## Testing

`tests/ty/net.sh` (suite tynet) makes a throwaway PKI with openssl
(tests/ty/net/pki.sh: an RSA root, a P-384 intermediate, an RSA server
certificate and a P-256 one signed with ecdsa-with-SHA384, valid
2020-2099) and runs two TLS 1.3 servers on the host with CPython's ssl
(tests/ty/net/server.py): A with only TLS_CHACHA20_POLY1305_SHA256 and
the RSA certificate, B with only TLS_AES_128_GCM_SHA256 and the ECDSA
chain. tests/ty/net/tls.ty runs under CPython and in trinix and must
print the same: each suite's handshake by address and by DNS name,
12000 bytes posted and echoed back reversed, urlopen of 95 KB over
https, a wrong host name (62), an untrusted CA (20) for wrap_socket and
urlopen, an address mismatch (64). The same boot runs `tlsget -t`, a
handshake with each server (the times appear in the log), and two more
servers that must fail: C with a certificate from a forged root (the
real root's name, another key, no key identifiers: 7 "certificate
signature failure"; with key identifiers it would be 20, as in
OpenSSL) and D with an expired one (10).

Not exercised by the tests: Ed25519 and RSA with SHA-384/512
signatures, KeyUpdate, the HelloRetryRequest error, CertificateRequest,
a bad CertificateVerify or Finished from the server.

Known differences from RFC 8446: alerts the client sends before its
handshake keys are on go out unprotected as they should, but alerts it
sends during the server's encrypted flight (after a failed check) are
not encrypted either; and an unprotected alert from the server is still
accepted after the keys are on.

Measured in trinix (one hart), handshake with verification. The
instruction counts are the figure to compare; the times are from a
quiet host (with the whole `make test` running beside it the same two
test handshakes took 0.55-1.0 s and 1.2-1.9 s):

| server | suite | certificates | instructions | time |
|---|---|---|---:|---:|
| test A | ChaCha20-Poly1305 | RSA-2048 leaf, RSA root | 77 M | 0.27-0.39 s |
| test B | AES-128-GCM | P-256 leaf, P-384 intermediate, RSA root | 192 M | 0.65-0.93 s |
| example.com | ChaCha20-Poly1305 | public chain | 294 M | 1.0 s |
| www.google.com, github.com, www.cloudflare.com | ChaCha20-Poly1305 | public chains | 195-199 M | |
| www.wikipedia.org (-s aes) | AES-128-GCM | public chain | 363 M | 2.2 s |

Loading the 118 anchors of the bundle takes 14 million instructions. A
manual check against those sites (not part of `make test`: it needs the
internet) worked: the pages came back whole (github.com 544 KB,
www.cloudflare.com 1.3 MB).

For debugging, everything but tytls.c also builds on the host with
upstream libtomcrypt 1.18.2 and libtommath 1.2.0 (compiled with
-DLTC_SOURCE -DLTM_DESC -DUSE_LTM) and a genrandom() of the host's;
that is how the state machine was first tried against CPython's server.
