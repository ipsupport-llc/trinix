## FILES

- `/usr/libexec/sftp-server` is the executable Dropbear starts for the
  SFTP subsystem. It runs as the user authenticated by Dropbear.
- syslogd(8) writes messages to `/var/log/messages` by default. When
  the logging socket is unavailable, root messages go to the kernel
  log (dmesg(8)).

## STANDARDS

The server implements version 3 of the SSH File Transfer Protocol.
Trinix omits the `fstatvfs@openssh.com` and `lsetstat@openssh.com`
extensions. SFTP is outside POSIX.

On riscv64, file contents and offsets are in bytes. On trivm each
tryte occupies one SFTP octet, as in scp(1). Reads send the low
eight bits of each tryte and writes store one tryte per octet. Use
tbytes(1) to encode arbitrary trytes before transferring them.
