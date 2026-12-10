# DOAS.CONF(5)

## NAME

doas.conf - authorization rules for doas

## SYNOPSIS

    /etc/doas.conf
    /pkg/share/doas/doas.conf   (the default, while /etc/doas.conf is absent)

    permit [options] identity [as target] [cmd command [args ...]]
    deny identity [as target] [cmd command [args ...]]

## DESCRIPTION

The live configuration must be a regular file owned by root, with
group and other write permissions clear. It has one rule per line.
A blank line is ignored. A `#` begins a comment outside a quoted or
escaped word. Double quotes and backslashes quote special characters.
A backslash can continue a rule on the next line.

The last matching rule determines the result. If no rule matches,
doas denies the command. An identity is a user name or numeric user
ID. Prefix a group name or numeric group ID with `:` to match the
caller's primary group and memberships listed in `/etc/group`.
A target is a user name or numeric ID. Omit `as` to match any target.

Omit `cmd` to match any command. A specified command matches the
word as passed to doas. Use an absolute path or a bare command
name that resolves in doas's safe PATH. The `args` keyword requires
an exact argument list, in order. Use `args` alone to require zero
arguments. Omit `args` to allow any arguments.

## OPTIONS

- **nopass** permits the command without authentication.
- **nolog** suppresses logging of a permitted command.
- **keepenv** preserves the caller's environment alongside the
  variables doas sets for the target.
- **setenv { ... }** modifies the environment. A name copies the
  caller's value, a name prefixed with `-` removes it, and
  `name=value` assigns it. A value starting with `$` copies the
  named variable from the caller.

- **persist** reuses a successful authentication for five minutes in
  the same terminal session. The timestamp records the session leader,
  controlling terminal and process start time; another session or an
  expired timestamp asks again. `doas -L` clears it. Persist cannot be
  combined with nopass.

## EXAMPLES

    # Allow wheel members to become root after entering their password.
    permit :wheel as root

    # Allow this command with exactly one argument.
    permit user as root cmd /bin/id args -u

    # Refuse shell access for this user even if a previous rule permits it.
    deny user as root cmd /bin/sh

## STANDARDS

The format follows OpenDoas 6.8.2. POSIX does not specify it.

## SEE ALSO

doas(1), group(5), passwd(5), shadow(5)
