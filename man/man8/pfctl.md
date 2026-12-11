# PFCTL(8)

## NAME

pfctl - control the packet filter and NAT

## SYNOPSIS

    pfctl [-nv] -f FILE [-e]
    pfctl -e | -d
    pfctl [-v] -s rules | nat | state | info | all
    pfctl -F rules | nat | states | all

## DESCRIPTION

**pfctl** loads pf.conf(5) rules into inet4's packet filter and shows
what it holds. The filter is off until `-e`; its rules and states stay
while it is off. Every option needs root.

- **-f FILE** reads FILE (`-` for standard input), checks all of it and
  loads it as one ruleset: the kernel switches to the new rules in one
  step, and a file with an error loads nothing (each error is reported
  with its line). States made under the old rules stay.
- **-n** with -f: check only (with -v, print the rules it would load).
- **-e**, **-d**: enable, disable.
- **-s rules**: the filter rules as loaded, one a line, lists already
  expanded. **-s nat**: the nat and rdr rules. **-s state**: the states:
  interface, protocol, the endpoints (for NAT `GWY (LAN) -> EXT`, for a
  redirect `LAN (GWY) <- EXT`) and the TCP state of each side.
  **-s info**: whether the filter is on, the rule counts, the state
  table and the counters of passed, blocked and translated packets.
  **-s all**: all of these.
- **-v**: with -s, each rule's evaluations, packets, bytes and states,
  each state's age, expiry and traffic.
- **-F rules**, **-F nat**: load the active rules again without the
  filter or the translation rules; **-F states**: drop every state;
  **-F all**: all three.

The flags combine: `pfctl -f /etc/pf.conf -e` loads and enables.

## EXIT STATUS

0 on success, 1 on an error in the file or a refusal of the kernel, 2
for a wrong command line.

## FILES

/etc/pf.conf, read by the `pf` service at boot (`pf_enable`, `pf_rules`
and `pf_flags` in rc.conf(5)); /usr/share/doc/examples/pf.conf.

## EXAMPLES

    pfctl -nf /etc/pf.conf          # check the file
    pfctl -f /etc/pf.conf -e
    pfctl -s state
    pfctl -vs rules
    pfctl -F states

## STANDARDS

OpenBSD's pfctl, the options above only: no anchors, tables, queues,
-k, -x or -i.

## SEE ALSO

pf.conf(5), route(8), sysctl(8), rc.conf(5)
