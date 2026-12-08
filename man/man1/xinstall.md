# XINSTALL(1)

## NAME

xinstall - copy files into place and set their mode and owner

## SYNOPSIS

    xinstall [-g GROUP] [-o OWNER] [-m MODE] [-D] SOURCE TARGET
    xinstall [-g GROUP] [-o OWNER] [-m MODE] [-D] SOURCE... DIR
    xinstall [-g GROUP] [-o OWNER] [-m MODE] [-D] -t DIR SOURCE...
    xinstall [-g GROUP] [-o OWNER] [-m MODE] -d DIR...

## DESCRIPTION

**xinstall** copies each SOURCE to TARGET, or into DIR under its own
last name, and gives the copy MODE (default 0755), OWNER and GROUP
(default: those of the user running it). An existing target is
replaced; if it cannot be opened for writing it is removed first. It is
the program other systems call install, used by makefiles to put built
programs into their directories.

With **-d** it makes each DIR instead, and the directories on the way,
each with MODE, OWNER and GROUP.

## OPTIONS

- **-m** *MODE*: the permissions, in octal or symbolic as chmod(1)
  takes them.
- **-o** *OWNER*: the owner, a user name or a number. Only the
  superuser may give files away.
- **-g** *GROUP*: the group, a group name or a number.
- **-d**: make directories instead of copying files.
- **-D**: make the directories the target needs that do not exist yet
  (with mode 0755); with two arguments, the directories above TARGET.
- **-t** *DIR*: copy all SOURCEs into DIR.
- **-c**, **-s**: accepted and ignored (the old "copy" and "strip").

## EXIT STATUS

0 on success, 1 on an error, which stops **xinstall** at once; a copy
that could not be finished is removed.

## EXAMPLES

    xinstall -m 755 prog /usr/local/bin/prog
    xinstall -m 644 -D prog.1.md /usr/local/share/man/man1/prog.md
    xinstall -d -m 700 /var/db/myapp

## STANDARDS

Not in POSIX. It is the install program of the BSD and GNU systems,
installed on trinix as xinstall, without long options, backups,
comparing (-C) or stripping. -t and -D are as on GNU systems.

## SEE ALSO

cp(1), chmod(1), chown(1), mkdir(1), make(1)
