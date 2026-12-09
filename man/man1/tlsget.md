# TLSGET(1)

## NAME

tlsget - make a TLS 1.3 connection and measure it

## SYNOPSIS

    tlsget [-k] [-q] [-s chacha | -s aes] [-c CAFILE] [-n NAME] HOST PORT [PATH]
    tlsget -t
    tlsget -g KB

## DESCRIPTION

**tlsget** is the test and measuring tool of trinix's TLS library, the
one wget(1) and Tryton's ssl module use. It loads the trusted
certificates and says how many there were and what loading them cost;
connects to PORT on HOST (an address or a name); makes a TLS 1.3
handshake, checking the server's certificate for HOST; and prints the
cipher suite, the handshake's time in milliseconds and the user-mode
instructions it took, in millions (from /proc/cpuinfo).

With PATH it then sends an HTTP/1.0 GET for PATH and prints the
response, headers and all, and then its size and how long it took.

When the handshake fails, tlsget prints the reason and, for a
certificate that did not pass, its OpenSSL verify code (for example 20
"unable to get local issuer certificate", 62 for a host name that does
not match, 10 for an expired certificate).

## OPTIONS

- **-k**: do not check the certificate.
- **-q**: with PATH, print only the response's size.
- **-s** *SUITE*: offer one cipher suite only: `aes` for
  TLS\_AES\_128\_GCM\_SHA256, any other word for
  TLS\_CHACHA20\_POLY1305\_SHA256. Both are offered by default,
  ChaCha20 first.
- **-c** *CAFILE*: the trusted certificates (PEM), instead of
  /etc/ssl/certs/ca-certificates.crt.
- **-n** *NAME*: check the certificate for NAME instead of HOST, and
  send NAME as the server name and in the Host header.
- **-t**: run the known-answer tests and exit: AES-128-GCM (test case 4
  of the GCM specification: ciphertext and tag) and the key schedule
  values of RFC 8448 section 3; a line `ok` or `FAIL` for each.
- **-g** *KB*: run GHASH alone over KB kilobytes and print its time
  and user-mode instructions, then exit.

## EXIT STATUS

0 when the handshake (and the GET) succeeded, or when every
known-answer test passed; 1 when one failed, the host is unknown, the
connection or the certificate file failed; 2 for a wrong command line.
Errors after the connection are printed on standard output, with the
rest.

## FILES

- `/etc/ssl/certs/ca-certificates.crt`: the trusted certificates,
  Mozilla's root store as curl extracts it.

## EXAMPLES

    tlsget example.com 443 /
    tlsget -q -s aes www.wikipedia.org 443 /
    tlsget -k -n test.local 10.0.2.2 8443
    tlsget -t

## STANDARDS

Not in POSIX; trinix's own. The client speaks TLS 1.3 only (RFC
8446): full handshakes with X25519, no resumption, no 0-RTT, no client
certificates, no TLS 1.2. It checks the chain, the names (subjectAltName
only, never the subject's CN), the key usages, the dates, and keys and
signatures (no RSA below 2048 bits, no SHA-1), with OpenSSL's verify
codes, but not revocation (no CRL, no OCSP), Certificate Transparency
or name constraints. The code is not constant-time. Its randomness is
the kernel's /dev/urandom.

## SEE ALSO

wget(1), nc(1), random(4)
