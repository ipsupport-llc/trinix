names: dbclient, ssh

## STANDARDS

SSH is not in POSIX. On trinix dbclient is also /bin/ssh, and scp(1)
runs it. Not built here: agent forwarding (-A: no Unix-domain sockets
for an agent), compression, the post-quantum key exchanges, and
dropbearconvert. Data on a session without a pty (`ssh host cmd`) is
bytes: on trivm a character outside 0..255 does not survive it; with a
pty (`ssh -t`) characters cross as UTF-8.

This page is Dropbear's own dbclient.1, converted to Markdown by
man/troff2md.py; it is under Dropbear's MIT-style license
(ports/dropbear/LICENSE).
