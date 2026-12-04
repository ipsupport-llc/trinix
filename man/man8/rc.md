# RC(8)

## NAME

rc, rc.net, rc.local, rc.shutdown, rc.subr - the scripts that start and stop the system

## SYNOPSIS

    /etc/rc.net
    /etc/rc
    /etc/rc.local
    /etc/rc.shutdown
    /etc/rc.subr
    /etc/rc.d/NAME start | stop | restart | status | ...

## DESCRIPTION

init(8) runs these sh(1) scripts, as root, when the system enters
multi-user mode and when it halts or reboots. In single-user mode none
of them runs.

### At boot

When init first enters runlevel 3, after it has checked the disk and
mounted it read-write, it runs, in this order:

1. **/etc/rc.net**, the network. On trivm it loads the modules
   `inet4` (IPv4) and `tnic` (the network card) with insmod(8); on
   riscv64 both are in the kernel. If the machine has a network card,
   eth0, it gives it the address 10.0.2.15/24 and sets the default
   gateway 10.0.2.2, the emulator's (ifconfig(8), route(8)).
2. **pkg boot**, when packages are installed: /pkg/bin for the running
   release (pkg(8)).
3. **service -A start**: every service enabled in /etc/rc.conf, in
   name order, syslogd first (service(8)).
4. **/etc/rc**, once. Its exit status is sent to the system log. As
   shipped, it only sources /etc/rc.local if that exists.
5. **/etc/rc.local**: your own commands for every boot (setting the
   host name, a sysctl(8) setting, a program of your own). It runs in
   the shell of /etc/rc, so a long-running program must be started in
   the background (`&`).

Then init starts login(8) on the console.

Once /etc/rc has run, none of these runs again, even when init
returns to level 3 from level 1.

### At shutdown

When the machine halts or reboots (shutdown(8)), init runs
`service -A stop`, which stops every running service in reverse name
order, syslogd last; then **/etc/rc.shutdown**, the place for anything
that must end cleanly and is not a service. As shipped it holds only
comments. After it, every process gets SIGTERM and, 3 seconds later,
SIGKILL.

### Services: /etc/rc.d and /etc/rc.subr

A service is a script /etc/rc.d/NAME that sets a few variables and
calls the functions of /etc/rc.subr:

    # /etc/rc.d/web - an example
    . /etc/rc.subr

    name=web
    command=/usr/local/bin/webd
    command_args=-f
    start_precmd=web_prestart

    web_prestart()
    {
        mkdir -p /var/web
    }

    load_rc_config
    run_rc_command "$1"

The variables:

- `name`: the service's name; `NAME_enable` and `NAME_flags` in
  rc.conf belong to it.
- `command`, `command_args`: the program and its arguments. The
  program must stay in the foreground: rc.subr puts it in the
  background itself.
- `pidfile`: where its pid is kept (/var/run/NAME.pid by default).
- `start_precmd`: a function or command run before the start; when it
  fails, the service is not started.
- `start_postcmd`: run after the start with the new pid as its
  argument (syslogd's waits until its socket answers); when it fails,
  the program is killed and the start fails.
- `start_cmd`, `stop_cmd`, `status_cmd`: for a service that is not one
  program (jail): functions run instead of starting, stopping and
  asking about a program; stop_cmd gets `quiet` at the shutdown
  (faststop).

`load_rc_config` reads /etc/defaults/rc.conf and then /etc/rc.conf.
`run_rc_command` does what its argument asks:

- **start**: start the program if `NAME_enable` is YES, yes, true, on
  or 1, and it is not already running: the command with
  `command_args` and then `NAME_flags`, its output appended to
  /var/log/NAME.log and its pid written to the pidfile.
- **onestart**, **forcestart**: start it even when it is not enabled.
- **stop**, **onestop**: SIGTERM to the pid; SIGKILL if it is still
  there after 5 seconds; the pidfile is removed.
- **faststop**: the same, but not an error when it is not running.
- **restart**: stop it if it runs, then start it (enabled or not).
- **status**: whether it runs, and its pid.
- **enabled**: exit 0 if it is enabled.
- **rcvar**: print `NAME_enable="VALUE"`.

A service is running when its pidfile names a live process.

The services shipped are cron(8), dropbear(8), httpd(8) and
syslogd(8), all disabled until you enable them (`service NAME enable`
or sysrc(8)).

## FILES

- `/etc/rc.net`, `/etc/rc`, `/etc/rc.local`, `/etc/rc.shutdown`: the
  boot and shutdown scripts. An update of the system keeps your copies.
- `/etc/rc.subr`: the functions of the service scripts.
- `/etc/rc.d/NAME`: the services. They belong to the base and an
  update replaces them: a service of your own belongs in a package.
- `/etc/rc.conf`: your settings; `/etc/defaults/rc.conf`: the
  defaults, replaced by an update (rc.conf(5)).
- `/var/run/NAME.pid`, `/var/log/NAME.log`: a service's pid and
  output.

## EXAMPLES

Lines for /etc/rc.local:

    hostname ternary
    sysctl kernel.core_pattern=/tmp/core.%e.%p
    echo "booted at $(date)" >> /root/boots

## STANDARDS

Not in POSIX. The services follow the BSD rc.d and rc.subr, much
reduced: no dependencies between scripts (they start in name order),
no `NAME_user` or `NAME_chdir`, no `reload` or `extra_commands`.
/usr/share/doc/reference/OS.md, "Runlevels and shutdown" and
"Services", and the handbook's 05-services.md describe them too.

## SEE ALSO

init(8), service(8), sysrc(8), shutdown(8), pkg(8), insmod(8),
ifconfig(8), route(8), rc.conf(5), sh(1)
