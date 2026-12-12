# GETGROUPLIST(3)

## NAME

getgrouplist - read a user's memberships from the group database

## SYNOPSIS

    #include <grp.h>

    int getgrouplist(const char *user, long gid, long *groups, int *count);

## DESCRIPTION

**getgrouplist** writes *gid* first, then adds the IDs of groups in
`/etc/group` that list *user* as a member, excluding entries whose
ID equals *gid*. On entry, *count* points to the number of slots
in *groups*. A zero capacity and a null *groups* pointer queries
the required size.

## EXIT STATUS

The number of group IDs on success. When the buffer is too short,
the function fills the available slots, writes the required size to
*count*, and returns -1. A read error also returns -1.

## STANDARDS

A BSD extension. Trinix uses long for group IDs.

## SEE ALSO

group(5), id(1), passwd(5)
