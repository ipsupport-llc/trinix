# JLS(8)

## NAME

jls - list the jails

## SYNOPSIS

    jls [-N]

## DESCRIPTION

**jls** prints a line for each jail: its jid, name, hostname, IPv4
mode (inherit or disable), the processes in it and its directory.
Inside a jail it prints that jail alone, whose directory is `/`.

## OPTIONS

- **-N**: the names alone, one a line.

## EXIT STATUS

0; 2 for a wrong command line.

## EXAMPLES

    $ jls
       JID  Name             Hostname         IP4      Procs  Path
         1  www              www              inherit      3  /jails/www

## STANDARDS

FreeBSD's jls(8) in part: other columns, no -v, -d, -h or parameter
names, and -N here means names alone.

## SEE ALSO

jail(8), jexec(8), jail(2)
