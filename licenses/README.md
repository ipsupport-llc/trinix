# licenses

trinix is IPSupport LLC's, under the Apache License 2.0 (LICENSE at
the top of the tree; NOTICE says the same in short and lists what is
others'). This directory says what of others' software the release
files carry and under which license, in one place that the rest reads:

- `components`: one block per component (its fields, in their order,
  are described at the top of the file): its name, authors, license
  (an SPDX expression), the path of its license text (and of a notice
  that goes with it), its source in this tree, where it goes and its
  home.
- `NAME.txt`: a license text made here, where a component's sources
  carry their notices in their headers instead of a file of their own,
  or more than its license file says (each says which files it took
  them from: neatvi, patch, sbase, dropbear, sqlite); and the texts of
  the libraries the emulator's builds link in, as their projects
  publish them (musl and compiler_rt as zig 0.17.1 carries them, the
  MinGW-w64 runtime and winpthreads as LLVM MinGW 20261117 does).
- `check.py`: the one reader of `components`. Without arguments it
  checks the manifest against the tree; with `--disk MACHINE` it prints
  the license files of a new disk, with `--emulator TOOLCHAIN` the texts
  of an emulator archive (its docstring has the rest).

What reads it:

- os/install.sh puts what `check.py --disk` names onto each disk:
  trinix's LICENSE and NOTICE and the text of every `in = base`
  component into /usr/share/licenses, and on every disk TriLM's text
  and change notice (`in = model trivm riscv64`; the model itself is not in the
  base, and `make trilm` or trilm.ty's download put both beside it in
  /var/db/nn);
- each package's recipe (pkg/recipes) ships its text as
  share/licenses/NAME, linked into /pkg/share/licenses: a component's
  text, or for trinix's own packages LICENSE; a GPL package also
  carries share/licenses/NAME.SOURCE, which pkg/mkmirror.py writes:
  where its Corresponding Source is (a release's package names the
  commit and the source archive on the mirror, which keeps it for as
  long as it offers the package);
- the release's emulator archives carry, under licenses/, the texts of
  what their toolchain links in (`in = emulator TOOLCHAIN`, check.py's
  TOOLCHAINS); a toolchain that links nothing of others' in says so in
  check.py (NOTHING_STATIC), and the compiler-rt builtins LLVM MinGW
  links go under the LLVM exception, which needs no text for object
  code embedded by compiling;
- the site's license page (trinixos.com/license/) lists them all, with
  their texts.

check.py checks: the manifest's form (fields in order, one token where
one is meant), each license an SPDX expression of the ids whose texts
were compared (LicenseRef-NAME where none fits), every text there and
not empty, every directory in ports/ some component's source, NOTICE
naming every component, every package's recipe shipping its text with
the manifest's license (and a GPL one its SOURCE note), every emulator
toolchain decided, and a scan of the headers of the shipped trees
(ports/, emulator/, os/, tools/, nn/, pkg/src): a copyright line must
be in the text of the component whose source holds the file (a GPL
component's sources keep theirs: they go with it), or be trinix's own.
The suite licenses (tests/licenses) runs it, compares the manifest with
a list of its own, plants notices for the scan to find, and checks what
a new disk and pkg install.

A new port comes with its block here, its line in NOTICE, its line in
tests/licenses/want, and, for a package, the two lines in its recipe
(CONTRIBUTING.md); a file of others with a notice the port's text lacks
goes into a licenses/NAME.txt.
