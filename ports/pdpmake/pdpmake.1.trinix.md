names: pdpmake, make

## STANDARDS

On trinix pdpmake is also the system's **make**: /bin/make is the same
program. One change to upstream: **-j** *N* runs up to N jobs at once
through a jobserver pipe, as GNU make does (upstream accepts -j and
runs one job at a time). Archive members, lib(member), need the
common ar format; trinix's own libraries are plain concatenations of
objects, so such targets do not apply to them.

This page is pdpmake's own pdpmake.1 by Ron Yorston, converted to
Markdown by man/troff2md.py; pdpmake is in the public domain
(ports/pdpmake/LICENSE).
