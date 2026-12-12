<!-- A port? docs/PORTING.md says what it needs; one port a pull request,
     from a branch named port/NAME. Anything else: say what and why. -->

**What:** <!-- the program, its version and license; or the change -->

**Changed from upstream:** <!-- for a port: the list in its TRINIX.md, briefly -->

**Does not work:** <!-- what is left out, and why -->

**Checked:** <!-- the last lines of `make port-check PORT=NAME`, or the suites you ran -->

- [ ] upstream's files unmodified in the first commit, changes after it
- [ ] TRINIX.md, the manual page(s), licenses/components, NOTICE, tests/licenses/want
- [ ] pkg/recipes/NAME.recipe and the row in ports/README.md
- [ ] ports/NAME/check.sh and check.out
- [ ] `make port-check PORT=NAME` passes
