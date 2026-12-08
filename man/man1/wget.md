# WGET(1)

## NAME

wget - fetch a file over HTTP or HTTPS

## SYNOPSIS

    wget [-q] [-k] [--tbytes] [--ca-certificate=FILE] [-O FILE] URL

## DESCRIPTION

**wget** fetches URL, an `http://` or `https://` address (a URL
without a scheme is taken as http), with an HTTP/1.0 GET, and saves
the body in a file named as the last part of the URL's path (without
its query), or `index.html` when the path ends in a slash.

For https it speaks TLS 1.3 and checks the server's certificate chain
against the trusted certificates in /etc/ssl/certs/ca-certificates.crt
(Mozilla's root store), and the certificate's name against the host's.
A certificate that does not pass is reported with the reason and its
OpenSSL verify code, and nothing is fetched.

Redirects (301, 302, 303, 307 and 308) are followed, up to five, also
from http to https. Any status other than 2xx is an error, and no file
is written.

On a terminal, a progress line shows how much has come, of how much
when the server said, and how fast; at the end wget prints the size,
the time (the connection and the handshake included) and the mean
speed. Messages go to standard error.

Network data is bytes, and the body is saved a byte per character. A
body the server marks `Content-Encoding: x-tbytes` (trinix's httpd(8)
sends files of trytes that way) is decoded from the byte view of
<tbytes.h> back into trytes, so `wget http://host/bin/sh` from another
trinix gets the program as it was. --tbytes does that for any body.

## OPTIONS

- **-O** *FILE*: save into FILE; `-` is standard output.
- **-q**: quiet: no progress and no messages but errors.
- **-k**, **--no-check-certificate**: fetch over https without
  checking the certificate.
- **--ca-certificate**=*FILE*: trust the certificates in FILE (PEM)
  instead of the system's.
- **--tbytes**: decode the body from the byte view, whatever the
  server says; for a file of trytes kept on a server of bytes.

## EXIT STATUS

0 when the file was saved; 1 when the URL, the connection, TLS or the
server failed, the status was not 2xx, the body was cut short, or the
file could not be written; 2 without a URL.

## FILES

- `/etc/ssl/certs/ca-certificates.crt`: the trusted certificates.

## EXAMPLES

    wget https://example.com/
    wget -O - -q http://10.0.2.2:8000/notes.txt | more
    wget http://otherhost/bin/sh            # a program, from trinix's httpd
    wget -k https://192.168.1.10/self-signed.txt

## STANDARDS

Not in POSIX. A small part of GNU wget: one URL, no recursion, no
resuming, no cookies, no proxies, no POST, no IPv6, HTTP/1.0 without
chunked transfer. The TLS client is trinix's own: TLS 1.3 only (no
1.2), X25519 key exchange, ChaCha20-Poly1305 or AES-128-GCM, no
client certificates, no revocation checks (no CRL or OCSP). x-tbytes
and --tbytes are trinix's.

## SEE ALSO

tlsget(1), nc(1), tbytes(1), httpd(8), tbytes(3)
