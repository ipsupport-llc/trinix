# Programming on trinix

Read this before writing code on a running trinix system. Start with
`pwd`, `ls -a`, and `uname -m`. Read the project's instructions and build
files, check the commands it uses, and run its existing checks if available.
Use `man NAME` for the trinix version of a command or C interface and
`man -k WORD` to find a page. For a noninteractive shell, use commands
that finish without prompting.

## The two machines

trinix is a small Unix-like OS with its own C toolchain. It runs on two
machines in the trivm emulator. `uname -m` prints `trivm` or `riscv64`.
In C, trc predefines `__trinix__` for the OS and `__TRC__` for the
compiler on both machines. Use `__trivm__` for the ternary target and
`__riscv` with `__riscv_xlen == 64` for RV64.

On trivm a trit is −1, 0 or +1. A tryte is nine trits and holds
−9841 through 9841. A word is three trytes (27 trits) and holds
−3812798742493 through 3812798742493. Addresses count trytes. A text
file or console stream holds one Unicode code point per tryte, up to
9841. On riscv64 addresses count octets, plain `char`
is unsigned, and text is UTF-8.

| C type | trivm size in trytes | riscv64 size in octets |
| --- | ---: | ---: |
| `char`, `signed char`, `unsigned char` | 1 | 1 |
| `short`, `unsigned short` | 3 | 2 |
| `int`, `unsigned int` | 3 | 4 |
| `long`, `unsigned long` | 3 | 8 |
| `long long`, `unsigned long long` | 6 | 8 |
| pointer | 3 | 8 |
| `float` | 3 | 4 |
| `double`, `long double` | 6 | 8 |

On trivm `CHAR_BIT` is 9 (trits), plain and signed `char` have the
tryte's signed range, and `int` and `long` have the word's signed range.
`unsigned char` holds 0..19682 and wraps modulo 19683. The underlying
machine wraps word arithmetic modulo 3^27 into the balanced range.
trc gives C's `unsigned int` and `unsigned long` modulo 2^32 arithmetic.
`uint8_t` and `uint16_t` wrap at 2^8 and 2^16. `long long` and its
unsigned counterpart have binary 64-bit ranges on both machines.
Ternary floating point has `FLT_RADIX == 3`.

On riscv64 `CHAR_BIT` is 8. Signed char, short, int and long use the
signed 8-, 16-, 32- and 64-bit ranges. Unsigned types wrap at powers
of two. The machine is little-endian and uses IEEE binary floating point.

## Tools on the system

- `cc hello.c -o hello && ./hello` compiles, assembles, links and runs
  a C program. `cc -c file.c` makes an object and `cc -S file.c` shows
  the assembly. `cc -v` prints the commands as they run.
- The native compiler, assembler and linker are `trc`, `tas` and `tld`.
  Use `tas` and `tld` in rules that need a standalone assembler or linker.
  Read `man tas` and `man tld` for their flags and formats. Link static
  libraries by path, after the objects that need them. For example,
  `cc -o query query.c /usr/lib/libsqlite3.a`. The driver has no
  `-E`, `-L` or `-l` options. See `man cc`.
- `make` is pdpmake, a POSIX make. Use POSIX rules and shell recipes.
  `/bin/sh` implements a subset of POSIX sh. Read `man sh` or use
  its `help` builtin. Use portable sh syntax in scripts.
- Look in `/bin`, `/sbin` and `/pkg/bin`. Useful commands include
  `ls`, `cat`, `grep`, `find`, `sed`, `sort`, `uniq`, `wc`, `head`,
  `tail`, `cut`, `tr`, `xargs` and `tar`. New images include the
  `awk`, `diff` and `patch` packages.
- Bash, Python and curl are absent. Use `wget` for HTTP or HTTPS
  downloads. Git is a package. `pkg update` refreshes the package list,
  `pkg search WORD` searches it, and `pkg install NAME` installs a
  package as root. Check `man pkg` and the installed command's manual.

### Tryton

`ty prog.ty [args]` compiles and runs a statically typed subset of
Python 3. `ty -c prog.ty -o prog` keeps the executable. `ty -C prog.ty`
prints the generated C. ty uses cc to build the executable.

Annotate parameters and returns, for example `def twice(n: int) -> int:`.
Locals take the type of their first assignment. Annotate empty
containers, for example `xs: list[int] = []`. Tryton supports `int`,
`bool`, `str`, `bytes`, typed lists, tuples, dictionaries and sets,
and exceptions. Integers are machine-sized `long` values. Keep
arithmetic within their range for agreement with Python. On trivm a
Tryton string can hold code points up to 9841 and excludes NUL.

Tryton has default and keyword arguments, nested functions with
`nonlocal`, list, dict and set comprehensions, `else` on loops, and
the program's own modules (`import name`, `from name import f` find
`name.ty` or `name.py` beside the file). ty rejects floats and `/` (use
`//` for floor division), classes other than exceptions, lambdas and
function values, generators (`yield`), `del` of a name, and numeric
format specs. Put imports at the top of the file after any docstring.
Besides the program's own modules, only the supplied modules and their
implemented APIs are available: `sys`, `os`, `os.path`, `shutil`,
`subprocess`, `json`, `hashlib`, `sqlite3`, `zlib`, `socket`, `select`,
`ssl`, `urllib.request`, `urllib.error`, `time`, `random`, `term`,
`gc`, `typing`, `tryton` and `tnn`. Read `man ty` and the `TRYTON*.md` reference files for the
supported calls. Try `ty /usr/share/doc/examples/sockets.ty` or read
`/usr/share/doc/examples/sqlite.ty` for database code.

## Portable C and data

- Use `sizeof` for memory allocation and copying C objects. A C char
  occupies one addressable unit. `sizeof(char)` is 1 even on trivm.
  Count array elements with `sizeof a / sizeof a[0]` on an actual
  array. Keep octet counts for a file format or protocol explicitly.
- For binary shifts, masks and hashes, choose an unsigned type of the
  algorithm's width, such as `uint32_t` for a 32-bit hash. Normalize
  the input to octets first. Plain `char` can be signed and an
  `unsigned char` increment can wrap at 19683. trc implements C bit
  operations on trivm using arithmetic and helper calls. Use unsigned
  operands and shift counts within their bit width.
- Define the byte order in the format. Write or read octets individually
  and combine them with shifts and masks. A pointer cast, union view,
  or `fwrite(&value, sizeof value, 1, f)` uses native object layout,
  including any padding. That layout varies across architectures.
- The `st_size` from `stat` and regular file offsets count stored units, trytes
  on trivm and octets on riscv64. `strlen` counts the units in the
  string before NUL. For non-ASCII text these counts can differ from
  the UTF-8 length or the number of displayed characters.

A byte file on trivm stores one value in 0..255 per tryte. In C,
`fopen(path, "rb")` and `fread` read the stored units. Opening a
tryte text file with `"rb"` does not turn it into UTF-8. In Tryton,
`open(path, "rb")` exposes the stored octet values and rejects trytes
outside that range. Keep raw byte files separate from files of native
text. From the host, with the emulator stopped, use `out/tfs put`
for UTF-8 text and `out/tfs putb` for raw bytes. On riscv64 those
commands both store the source bytes.

For a native file crossing a byte channel, use the byte view. In sh,
`tbytes FILE` encodes it and `tbytes -d` decodes it. In C,
`<tbytes.h>` provides `tb_read` and `tb_write` with a zeroed
`struct tbstate` per stream. On output to a native file, call
`tb_flush` at the end of decoding and check for I/O errors. The view
maps nonnegative trytes to UTF-8 and negative trytes to reserved
four-octet sequences. It is the identity on riscv64. Use the same
view when hashing a native file on each machine. Tryton provides
`tryton.tbytes_read` and `tryton.tbytes_write`.

IPv4 sockets carry octets. On trivm a value sent to one is reduced
modulo 256, so encode text as UTF-8 first. Read and write in loops on
stream sockets to handle short transfers. Unix-domain sockets carry
native units, including whole trytes on trivm.

This program reads a four-octet big-endian value from a raw byte file.
Save it as `word.c`, build it with `cc word.c -o word`, then run
`printf 'ABCD' > word.bin; ./word word.bin`. Both machines should print
`41424344`.

```c
#include <stdint.h>
#include <stdio.h>

static uint32_t read_be32(const unsigned char b[4])
{
    /* Assemble the octets explicitly. A *(uint32_t *)b load
       depends on native layout and alignment. */
    return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16)
         | ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

int main(int argc, char **argv)
{
    unsigned char b[4];
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 1;
    size_t n = fread(b, 1, sizeof b, f);
    if (fclose(f) != 0 || n != sizeof b) return 1;
    for (int i = 0; i < 4; i++)
        if (b[i] > 255) return 1;
    printf("%08x\n", (unsigned int)read_be32(b));
    return 0;
}
```

To hash native text by its UTF-8 octets, read the byte view in chunks.
Hashing `fgetc` values directly would feed one value per tryte on trivm.
Save this as `text-hash.c`, build it with `cc text-hash.c -o text-hash`,
and give it a native text file on standard input.

```c
#include <stdint.h>
#include <stdio.h>
#include <tbytes.h>

int main(void)
{
    struct tbstate state = { 0 };
    unsigned char buf[256];
    uint32_t hash = 2166136261U;
    long n;
    while ((n = tb_read(stdin, buf, sizeof buf, &state)) > 0) {
        for (long i = 0; i < n; i++)
            hash = (hash ^ (uint32_t)buf[i]) * 16777619U;
    }
    if (ferror(stdin)) return 1;
    printf("%08x\n", (unsigned int)hash);
    return 0;
}
```

## Porting a program

1. Keep upstream sources and licenses. In a port, put the local build
   rules in `Makefile.trinix` and record changes in `TRINIX.md`. Look
   at the repository's `ports/README.md` and the closest existing port.
   Dropbear uses checked-in configuration headers and static libraries
   in place of running upstream configure on trinix.
2. Start with a small build and audit the boundaries for files, sockets,
   terminal I/O and encodings. zlib and bzip2 use the byte view. Screen
   uses `ioctl(master, TIOCSCHARS, 1)` on a pty master connected to a
   trinix terminal. The master defaults to UTF-8 octets on trivm and
   the slave carries characters. On riscv64 the ioctl changes nothing.
3. Guard machine-specific code with `__trivm__`, OS-specific code
   with `__trinix__`, and compiler workarounds with `__TRC__`. For
   upstream byte code, `#pragma trc byte_char` gives `unsigned char`
   modulo 256 on trivm. `#pragma trc int32` changes conversions of
   unsigned 32-bit values to signed int to wrap in the signed 32-bit
   range. See `man trc` before using either pragma.
4. Build the same sources in a guest of each machine and run the same
   inputs. Compare results, including non-ASCII text, octets above 127,
   and truncated input when the program handles those cases. From the
   source tree the host launcher selects guests with
   `./trinix.sh --arch trivm` or `./trinix.sh --arch riscv64`.
5. Check `cc -v`, the manual, and headers in `/usr/include` when a
   build fails. For a crash try `tdb core` for a backtrace and
   `MALLOC_CHECK=1 ./prog` for allocator checks. `dmesg` shows kernel
   messages. `ty -C` can help localize Tryton build failures.

## Paths, users and limits

- `/usr` is the active base system, with headers in `/usr/include`,
  libraries in `/usr/lib` and sources in `/usr/src`. `/bin`, `/sbin`
  and `/lib` link into it. Base updates can replace this tree.
- Packages use `/pkg`, with commands in `/pkg/bin` on the login PATH.
  `/usr/local` has no standard role in this layout. Keep project files
  in your home directory and temporary build files in `/tmp`.
- User homes are in `/home` and root's is `/root`. Use `id` to check
  your identity. Accounts and groups live in `/etc/passwd` and
  `/etc/group`. Root can use `adduser NAME` and `passwd NAME`.
- Keep service settings in `/etc/rc.conf` (edited with `sysrc`).
  Base service scripts are in `/etc/rc.d`. `service -l` lists them.
  `service NAME enable` enables startup at boot and `service NAME start`
  starts an enabled service now. Check `/var/log` for service logs.
- As root, `mkjail -n NAME` creates and starts a jail with a copy of the
  base under `/jails/NAME` and configures it for boot. Enter it with
  `jexec NAME sh`. Jails share IPv4 addresses and ports by default.
  `mkjail --nonet -n NAME` disables IPv4 in that jail.
- IPv4 (TCP and UDP) and Unix-domain sockets are available. IPv6 is
  absent. `ifconfig`, `route` and `netstat` show network state. With
  the emulator's network on, the guest is normally `10.0.2.15`, the
  gateway and host loopback are reached at `10.0.2.2`, and DNS goes
  through `10.0.2.3`. `127.0.0.1` in the guest is its own loopback.
- User programs link statically (TRX on trivm, ELF64 on riscv64).
  There is no dynamic linker or shared library support. POSIX threads
  are available through `<pthread.h>`. See "Threads" in the installed
  `OS.md` reference.
- `NAME_MAX` is 255 units per component. `PATH_MAX` is 1024 units
  for a path buffer, including NUL. Check allocation failures. The
  user address space tops out at 43046721 trytes on trivm and
  0x10000000 bytes on riscv64. The stack can grow to 256 pages of
  2187 trytes or 2048 pages of 4096 bytes, respectively. Available
  heap is smaller than the address space and depends on the program,
  its mappings and available RAM. See `top` and `/proc` for usage.

Keep changes small. Build and run the changed program. Check exit
status and output with representative inputs, and test on both
machines when the change touches a machine-dependent boundary.
The installed handbook starts at `/usr/share/doc/handbook/README.md`.
The machine, OS and language references are in `/usr/share/doc/reference`.
