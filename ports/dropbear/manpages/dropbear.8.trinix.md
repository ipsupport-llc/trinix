## STANDARDS

SSH is not in POSIX. On trinix dropbear is a service, off until
enabled (`service dropbear enable`, then `service dropbear start`):
/etc/rc.d/dropbear makes an ed25519 host key in
/etc/dropbear/ed25519_key on the first start and runs dropbear in the
foreground (-F), its log in the kernel log (dmesg(8)). Not built here:
agent forwarding, compression, the post-quantum key exchanges, wtmp
and lastlog, PAM, and privilege dropping (the connection's process
stays root until the user's shell). A session with a terminal gets a
login record in /var/run/utmpx (utmpx(5)), which who(1) shows, with
the client's address. There are eight ptys, so
eight sessions with a terminal at once. There is no sftp-server: an
OpenSSH scp needs -O to copy files to trinix.

This page is Dropbear's own dropbear.8, converted to Markdown by
man/troff2md.py; it is under Dropbear's MIT-style license
(ports/dropbear/LICENSE).
