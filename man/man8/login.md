# LOGIN(8)

## NAME

login - sign a user in on the console

## SYNOPSIS

    login

## DESCRIPTION

init(8) runs **login** on the console in multi-user mode. It prints
`HOST login: ` and reads a user name, then reads a password with echo
off. When the password matches the account's hash, login starts the
user's session; otherwise it says `Login incorrect` after a short
pause and asks again. After five failed tries it exits, and init
starts a new login.

An account whose hash is empty has no password: login does not ask
for one. For a name that does not exist, login asks for a password
anyway and then fails, so the prompt does not tell which names exist.
An account whose password field is `*` or `!` cannot log in.

To start the session, login takes the account's group id and user id,
changes to its home directory (or / when that fails), sets HOME, USER,
LOGNAME and SHELL, and runs the account's shell (/bin/sh when the
field is empty) as a login shell: its name with a `-` in front, so sh
reads /etc/profile and ~/.profile. Before that it writes the
terminal's login record (USER_PROCESS, with the user's name and its
pid, which becomes the shell's) to /var/run/utmpx, which who(1) reads;
init(8) marks it ended when the shell exits.

If /etc/autologin exists and its first line names an account, login
starts that account's session at once, without asking anything.

Each login, and each failed one, is sent to the system log with the
facility auth (syslogd(8)); while syslogd is not running, these
records go to the kernel log instead (dmesg(8)).

## EXIT STATUS

login does not return when it starts a shell. It exits 0 at the end
of input, and 1 after five failed tries or when it cannot change to
the user or run the shell.

## ENVIRONMENT

login sets HOME, USER, LOGNAME and SHELL from the account; the rest
of the environment comes from init.

## FILES

- `/etc/passwd`, `/etc/shadow`: the accounts and their password
  hashes (passwd(5), shadow(5)).
- `/etc/autologin`: a user name to log in without asking.
- `/etc/profile`: read by the login shell.
- `/etc/motd`: shown by the login shell (motd(5)).
- `/var/run/utmpx`: the login records (utmpx(5)).

## EXAMPLES

    echo root > /etc/autologin      # boot straight into a root shell
    rm /etc/autologin               # ask again

## STANDARDS

Not in POSIX. login takes no arguments: it cannot be told a user name
or a terminal. It sets only
the account's primary group, not the groups /etc/group lists it in.
Logins over the network go through dropbear(8), not login.

## SEE ALSO

init(8), adduser(8), nologin(8), su(1), passwd(1), sh(1), dropbear(8),
passwd(5), shadow(5), motd(5), utmpx(5), who(1)
