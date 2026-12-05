# PKG.CONF(5)

## NAME

pkg.conf - where pkg fetches packages

## SYNOPSIS

    /etc/pkg.conf

    mirror URL

## DESCRIPTION

/etc/pkg.conf names the package mirrors, one `mirror URL` line each;
other lines (comments starting with `#`) are ignored. A URL is
http://, https:// or file:, and gets a `/` at the end if it lacks one.

pkg update asks every mirror for the index of the running release and
machine and keeps the one with the highest serial whose signature
checks with a key in /usr/share/pkg/keys; an index for another release
or machine, or older than the one pkg already has, is refused.
Packages are fetched from the mirrors in their order: the first that
has the file with the right size and hash gives it.

pkg's `--mirror URL` option takes the place of the file.

## FILES

- /etc/pkg.conf
- /usr/share/pkg/keys/*.pub: the public keys indexes must be signed
  with.

## EXAMPLES

    mirror https://mirror.trinixos.com/

A development disk, which runs with the mirror the host serves, has

    mirror http://mirror.trinixos.com:8180/

and /etc/hosts sends that name to the host.

## STANDARDS

trinix's own. An install keeps the file once it exists.

## SEE ALSO

pkg(8), hosts(5)
