# DOAS(1)

## NAME

doas - run a command as another user

## SYNOPSIS

    doas [-n] [-u user] command [args ...]
    doas [-n] [-u user] -s
    doas [-u user] -C config [command [args ...]]
    doas -L

## DESCRIPTION

The package installs the same program as **sudo** too, so `sudo
command` and `sudo -u user command` work as habit expects; the options
are doas's (no sudoers, no sudo-only flags), and its messages say doas.

**doas** runs a command as another user under the rules in
`/etc/doas.conf`. The target defaults to root. By default, a matching
permit rule requires the invoking user's password, read without echo
from the controlling terminal. A rule with `persist` reuses that
authentication for five minutes in the same terminal session. A rule
can permit execution without a password.

The working directory stays the same. By default doas sets HOME,
LOGNAME, PATH, SHELL and USER for the target, preserves DISPLAY and
TERM, and sets DOAS_USER to the invoking user's name. A rule can
change the environment. A rule that names a command resolves a bare
command name through `/bin:/sbin:/usr/bin:/usr/sbin:/pkg/bin`.
For rules that permit any command, lookup uses the caller's PATH.

doas sends denials and authentication failures to syslog. It also
logs successful authorization unless the rule uses `nolog`.

## OPTIONS

- **-C** *config* checks the configuration with the caller's privileges.
  With a command, it prints `permit`, `permit nopass` or `deny` for
  that invocation and exits without running the command.
- **-L** clears the caller's persist timestamp, returning success when
  one was removed.
- **-n** requests non-interactive operation. It fails when the rule
  requires a password, unless a `persist` rule's timestamp is still
  valid (as on OpenBSD).
- **-s** runs the shell from SHELL, or the caller's login shell when
  SHELL is empty or unset.
- **-u** *user* selects the target by name or numeric user ID.

## EXIT STATUS

The exit status of the command on execution. 1 on a configuration,
authorization, authentication or execution error, or when a command
checked with **-C** is denied.

## FILES

- `/etc/doas.conf` supplies the authorization rules.
- `/pkg/share/doas/doas.conf`, the package's default (`permit persist
  :wheel`), is used while `/etc/doas.conf` does not exist.
- `/etc/shadow` holds the password hashes.
- `/run/doas` holds persist timestamps, root-owned mode 700.
- `/var/log/messages` is syslogd's default log.

## EXAMPLES

    doas id -u
    doas -u other id -u
    doas -C /etc/doas.conf id -u

## STANDARDS

doas follows OpenDoas 6.8.2, with shadow authentication. POSIX does
not specify doas.

## SEE ALSO

doas.conf(5), id(1), su(1), shadow(5), syslogd(8)
