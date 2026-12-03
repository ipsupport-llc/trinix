# CRYPT(3)

## NAME

crypt, crypt_newsalt - password hashes

## SYNOPSIS

    #include <pwd.h>

    char *crypt(char *key, char *salt);
    char *crypt_newsalt(void);

## DESCRIPTION

**crypt** hashes the password key with the setting salt and returns the
result, the form /etc/shadow keeps, in a static buffer that the next
call overwrites:

- A salt starting `$6$` is SHA-512-crypt, Ulrich Drepper's
  specification, as glibc and OpenSSH systems have it: `$6$SALT$HASH`,
  up to 16 characters of salt, 5000 rounds unless the salt says
  `$6$rounds=N$` (N from 1000 to 999999999). A hash made here checks
  on Linux and the other way round.
- Any other salt is the old `tri1$SALT$HASH` hash of the first
  trinix releases, kept so that entries made then still log in.

A password is checked by hashing it with the stored hash as the salt
and comparing the two strings.

**crypt_newsalt** makes the setting for a new password: `$6$`, 16
characters from /dev/urandom and `$`, in a static buffer.

## EXIT STATUS

crypt returns 0 when memory runs out or the rounds field is not a
number; crypt_newsalt returns 0 when /dev/urandom cannot be read.

## FILES

- /etc/shadow: the hashes (shadow(5)).
- /dev/urandom: the salt (random(4)).

## STANDARDS

POSIX has crypt in <unistd.h> with a `const char *` interface and
leaves the methods open; here it is declared in <pwd.h>, and DES and
MD5 hashes are not supported. On trivm the SHA-512 words are kept as
trits (TMUL is xor, TMAX and, TMIN or, tern(3)): 5000 rounds take some
330 million instructions, about two seconds a login. riscv64 computes
it on 64-bit words.

## SEE ALSO

passwd(1), login(8), adduser(8), shadow(5), tern(3)
