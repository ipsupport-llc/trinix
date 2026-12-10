# SYSRC(8)

## NAME

sysrc - read and set the variables of /etc/rc.conf

## SYNOPSIS

    sysrc NAME
    sysrc NAME=VALUE
    sysrc -x NAME

## DESCRIPTION

/etc/rc.conf holds your settings for the services (rc.conf(5)): lines
of `NAME="VALUE"` read by sh. Its defaults are in
/etc/defaults/rc.conf, which an install replaces; /etc/rc.conf is
kept. **sysrc** reads and changes it without an editor.

- `sysrc NAME` prints `NAME: VALUE`, the value in /etc/rc.conf, or the
  default from /etc/defaults/rc.conf when /etc/rc.conf does not set
  it. When a name is set more than once, the last line counts, as it
  does for sh.
- `sysrc NAME=VALUE` sets it in /etc/rc.conf and prints
  `NAME: OLD -> VALUE`. The first line that sets NAME is replaced by
  `NAME="VALUE"` and any later ones are removed; when there is none,
  the line is added at the end. Comments and other lines stay as they
  are.
- `sysrc -x NAME` removes every line that sets NAME, so the default
  holds again.

NAME is letters, digits and `_`, not beginning with a digit. VALUE may
hold spaces (quote the argument for the shell) but no `"` and no
newline. The file is written as /etc/rc.conf.new and renamed over the
old one, so it is never half written. Changing it needs root.

## EXIT STATUS

0 on success; 1 when NAME is set nowhere, or the file cannot be
written; 2 for a bad name or value, or a wrong command line.

## FILES

- `/etc/rc.conf`: your settings.
- `/etc/defaults/rc.conf`: the defaults.

## EXAMPLES

    sysrc httpd_enable
    sysrc httpd_enable=YES
    sysrc 'syslogd_flags=-l info'
    sysrc -x syslogd_flags

## STANDARDS

Not in POSIX. It follows the BSD sysrc(8) in its three basic forms.
It takes one variable at a time, always works on /etc/rc.conf, and
has no options but -x.

## SEE ALSO

service(8), rc(8), rc.conf(5), sh(1)
