# patch on trinix

OpenBSD's patch, usr.bin/patch of OpenBSD's source tree at commit
206955fabd04e01dec733f46df729e5b33781e4a (2026-12-01, the GitHub
mirror openbsd/src): the sources, their headers and patch.1. It is a
package (pkg/recipes/patch.recipe), in the default set (pkg/default),
not part of the base: `/pkg/bin/patch`.

## Licenses

There is no license file upstream; each source carries its own in its
header, kept as it is:

- patch.c, pch.c, inp.c, util.c, common.h and their headers: Larry
  Wall's one-condition BSD license.
- ed.c, ed.h: ISC (Tobias Stoeckmann).
- mkpath.c: 3-clause BSD (University of California).
- backupfile.c, backupfile.h: copyright the Free Software Foundation,
  but "free software; you can redistribute it and/or modify it without
  restriction", not the GPL.

No GPL code.

## Changes (`__trinix__`)

trinix's libc is not OpenBSD's. What patch needed and libc lacked
when it was ported is in files of the port's own, under names of their
own (`compat_*`). err(3), strlcpy, strlcat, reallocarray and strtonum
have since gone into libc for m4; patch keeps its own names so the two
cannot clash:

- compat.h, included by common.h: `pledge` and `unveil` do nothing;
  `__dead`; `sig_t`; `strlcpy`, `strlcat`, `reallocarray`,
  `recallocarray`, `strtonum` and `fgetln` are in compat.c.
- err.h and getopt.h: `err` and its kin, `getopt_long` (it does not
  permute: options first).
- sys/queue.h: the `LIST_*` macros ed.c uses.
- inp.c reads the file it patches into memory instead of mapping it
  (trinix had no `mmap` when it was ported; reading is kept).
- backupfile.c: trinix's `struct dirent` has no `d_namlen`; it takes
  `strlen(d_name)`.
- util.c's `fetchname`: OpenBSD confines patch with `unveil(".")`
  (and the files named on the command line), so a patch's own file
  names cannot reach outside the current directory. With no unveil,
  a name from the patch (or typed at "File to patch:") that is
  absolute, or has a `..` component after -p, is refused with a
  message, as if the patch named no file.
- patch.c gives `dirname` a copy of the file named on the command
  line: POSIX lets dirname change its argument and trinix's does, so
  `patch /tmp/x p` patched "/tmp" (2026-12-01).
- compat.c's `strtonum` relies on libc's `strtoll`, which reports a
  number out of range (ERANGE); a -p or hunk number beyond `long
  long` is "too large", not a wrapped value.

## Tests

tests/utils applies diff -u output with patch in trinix on both
machines (the round trip gives the new file back), with -R, and the
host's diff -u to a file in trinix; patches that name `../escape.txt`
(after -p1) and `/tmp/abs.txt` are refused and write nothing.
