# SHADOW(5)

## NAME

shadow - the password hashes

## SYNOPSIS

    /etc/shadow

    name:hash:lastchg:min:max:warn:inactive:expire:flag

## DESCRIPTION

/etc/shadow holds the password hash of each account in /etc/passwd
(passwd(5), which has `x` in its place). It is mode 600, readable by
root alone, so the hashes are not open to everyone.

- **name**: the login name, as in /etc/passwd.
- **hash**: the password's hash, `$6$SALT$HASH` (SHA-512-crypt,
  crypt(3)); empty for an account without a password; `*` or `!` for
  one that cannot log in with a password.
- **lastchg**, **min**, **max**, **warn**, **inactive**, **expire**,
  **flag**: the ageing fields of other systems. getspent reads them (an
  empty field as -1), but nothing on trinix acts on them: passwords do
  not expire.

passwd(1) writes the hash; login(8), su(1) and dropbear(8) check it.

## FILES

- /etc/shadow

## EXAMPLES

    user:$6$Zq8yK2.../...$AbC...:::::::

## STANDARDS

Not in POSIX; Linux's line. The C interface is <shadow.h>: getspent,
getspnam, setspent, endspent.

## SEE ALSO

passwd(5), group(5), crypt(3), passwd(1), login(8)
