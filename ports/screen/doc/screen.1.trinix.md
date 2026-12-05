## STANDARDS

screen is not in POSIX. On trinix it is a package (pkg(8)), installed
on a new disk, so the program is /pkg/bin/screen and its encoding
tables /pkg/share/screen. Sessions live in ~/.screen; screen is not
setuid, so there are no multiuser sessions and no ACLs between users,
and there is no utmp: the login and logout commands and the
utmp-related options do nothing. The attaching terminal is opened by
its name instead of passed over the socket. On trivm a character is a
code point and ptys carry them as they are, so the encoding commands
have nothing to convert; on riscv64 text is UTF-8.

This page is GNU screen 4.9.1's own screen.1, converted to Markdown
by man/troff2md.py; it is under the GNU General Public License,
version 3 or later (ports/screen/COPYING).
