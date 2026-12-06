/* tfsmode.c - `trivm tfs ARGS`: the host tool tfs (tools/tfs.c, trivm's
 * TFS; tools/tfs8.c, the binary one) inside the emulator, so a release,
 * which ships the emulator alone, can still grow a disk (the launcher's
 * `trinix grow`) and look into one. */
#define main tfs_main
#include "../../tools/tfs.c"
