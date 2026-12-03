# JAIL.CONF(5)

## NAME

jail.conf - the jails jail(8) makes by name

## SYNOPSIS

    /etc/jail.conf

## DESCRIPTION

**jail.conf** names jails and their parameters, for `jail -c name`,
`jail -r name` and the service jail. Parameters at the top apply to
every jail; a block applies to the jail it names, after them:

    path = "/jails/$name";
    host.hostname = "$name";

    www {
        exec.start = "service -A start";
        exec.stop = "service -A stop";
        persist;
    }

A parameter is `name = value;`, or `name;` for a flag (persist). A
value is a word or a "string" (`\"` for a quote in it); `$name` and
`${name}` in a value are the jail's name. `#` and `//` start comments.
The parameters are jail(8)'s, without command.

`exec.start = "service -A start"` starts the services the jail's own
/etc/rc.conf enables, with its rc.d; `exec.stop = "service -A stop"`
stops them before the jail is removed.

At boot the service jail makes the jails `jail_list` names in
/etc/rc.conf (every one in jail.conf when it is empty), when
`jail_enable` is YES, and removes them at shutdown.

## FILES

- `/etc/jail.conf`
- `/etc/rc.d/jail`: the service.

## EXAMPLES

    sysrc jail_enable=YES
    sysrc jail_list=www
    service jail start

## STANDARDS

FreeBSD's jail.conf(5) in part: no `+=`, wildcards, dependencies or
variables other than $name.

## SEE ALSO

jail(8), mkjail(8), rc.conf(5), service(8)
