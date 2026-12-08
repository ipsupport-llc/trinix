# Toolchain: tas, tld, trc, cc, tfs

All tools except `tfs` are written in the C subset that `trc` compiles;
trc's binary back ends are plain C and are left out of the trc built
for trivm (docs/TOOLCHAIN-TARGETS.md §2.1, rule 4).
The host build (`make`) and the trinix build (`/usr/src`, `cc`) use the
same sources and produce byte-identical binaries
(`tests/self/run.sh`).

```
 file.c --trc--> file.tas --tas--> file.o --tld (+crt0.o, libc.a)--> prog (TRX)
```

**Targets.** trc, tas and tld take `--target=NAME`, the machine they
build for. Each is one binary with a core and a part per target
(docs/TOOLCHAIN-TARGETS.md): trc's back ends behind the `be_*` hooks
(tools/trc/target.c dispatches them), tas.c with tas/trivm.c and
tas/rv64.c and tas/x86_64.c, tld.c with tld/trivm.c, tld/rv64.c and
tld/x86_64.c. `trivm` is the default; `riscv64` is being added
(docs/TOOLCHAIN-RV64.md has its assembler, formats and back end, and
what is built so far); `x86_64` likewise (docs/PORT-X86-64.md §2 has
its assembler, formats and back end). cc and /usr/src's Makefile do not
pass `--target` yet; the host Makefile passes `--target=trivm` to all
three (tests/arch/clang.sh drops it from the trc commands it hands to
clang).

## tas: assembler

`tas [--target=trivm|riscv64|x86_64] [-o out.o] in.tas`. There is one statement per
line, and `;` starts a comment. tas.c is the core (lines, labels,
symbols, sections, `.equ`, expressions, the two passes, relocation
records, the object's layout); tas/trivm.c has the opcode table, the
encoders, the pseudo-instructions, `.word .tryte .zero .asciz`, word
alignment and the TOB3 words.

```
 label:                     local unless named in .global
 .text .data .bss           section
 .global a, b   .extern c   export / import (undeclared names are errors)
 .equ NAME, value           constant (define before use when it changes
                            an instruction's size, e.g. LI)
 .word e, ...               words: numbers or symbol[+-n]
 .tryte n, ...  .asciz "s"  .zero n
```

Every statement starts on a word boundary, and data directives pad to a
whole word.

Operands:

- registers: `r0..r26`, `sp`, `fp`, `lr`, `zero`;
- memory: `off(reg)`;
- immediates: numbers, `'c'`, `.equ` names, `symbol[+-n]`.

Pseudo-instructions:

```
 PUSH r     ADDI sp,sp,-3 ; STW r,0(sp)
 POP r      LDW r,0(sp)   ; ADDI sp,sp,3
 MOV d, s   ADDI d, s, 0
 NEG d, s   SUB d, r0, s
 LI d, v    MOVI (17 trits) or LUI+ADDI (any word)
 CALL x     B call, x
 J x        B jmp, x
 RET        JALR r0, lr, 0
```

### Object format (TOB3, binary)

A word stream, like a TRX executable: on the host a word is 8 bytes
(27 BCT trits), inside trinix 3 trytes, low first. `tfs put` converts
by the magic word. A *name* is its length (one word, at most 255) and
its characters three to a word.

```
 OBJ_MAGIC (3^14 + 3 = 4782972)
 module name
 size of text, data, bss                  trytes
 nsym,  per symbol:     name, section (0 text, 1 data, 2 bss), offset, global (1/0)
 next,  per external:   name
 nrel,  per relocation: section, offset, kind, target section,
                        [target name, only when the target section is -1],
                        addend (a local target: its offset plus the addend)
 text trytes, three to a word (the last word padded with zeros)
 data trytes, the same
```

The old text format (TOB2) is gone; tld names a stale object and asks
for a rebuild.

Relocation kinds:

| kind | field                                   |
|------|-----------------------------------------|
| 1    | I-type 12-trit immediate (absolute)     |
| 2    | U-type 17-trit immediate (absolute)     |
| 3    | B-type 17-trit word offset (pc-relative)|
| 4    | whole word                              |

Local symbols never leave the object. In the link map they are shown
mangled as `module$name`, so two objects can both have a `.L1` or a
static `readline`.

## tld: linker

`tld [--target=trivm|riscv64|x86_64] [-o out] [-r] [-s] [-b base] [-p physbase] [-e entry] [-M map] files...`
`tld -A lib.a objects...`

tld.c and tldar.h are the core (reading objects and libraries,
resolution, layout, maps, `-K`, `-A`); tld/trivm.c has the TOB3/TLIB
numbers, the page, the relocation kinds and the TRX writer. `-p`
sets the physical load base of an x86_64 ELF apart from `-b`'s
virtual addresses (a kernel loaded at 1 MiB linked above 2 GiB).

- **Libraries.** A file named `*.a` is a library. A member is linked
  only if it defines a symbol that is still undefined; the first member
  that defines a name provides it.
- **Libraries (TLIB, `tld -A`).** A word stream too: an index first,
  then the member objects unchanged:

  ```
  LIB_MAGIC (3^14 + 4 = 4782973), members
  per member: size in words, module name, nglobals, the global names
  the member objects, in order
  ```

  The linker reads the index, then only the members it links. libc.a
  and the ports' libport.a are built this way (`tools/tld/tldar.h`). A
  plain concatenation (`cat a.o b.o > lib.a`) still works, but every
  member's header has to be read.
- **Default layout (user programs).** Text starts at 2187 (page 1), data
  at the next page boundary, bss after data.
- **`-r` (BIOS, kernel).** Text, data and bss are packed together from
  `-b`, with bss zeros included in the image.
- **Symbols and errors.** Linker symbols: `_text _etext _data _edata
  _bss _end`. It is an error to have an undefined symbol, a duplicate
  global, or a value too large for its field.

### TRX executable

Eight header words, then the text words and the data words, then
(unless `-s` or `-r`) a symbol table that the loader never reads:

```
 magic 4782969 (3^14), entry, text base, text words,
 data base, data words, bss words, raw flag
 symbols: 4782971, count, then per symbol: address, section
          (0 text, 1 data, 2 bss), name length, name (3 chars/word)
```

Local symbols are named `module$name`; compiler labels are omitted.

On the host each word is a little-endian u64 of BCT trits (2 bits per
trit: 00 = 0, 01 = +1, 10 = −1). Inside trinix a word is three trytes,
low tryte first. `tools/wio.h` is the only code that knows the
difference.

## trc: C compiler

`trc [--target=trivm|riscv64|x86_64] [-I dir] [-D name[=v]] [-o out.tas] file.c`. The
default include directory is `/usr/include`; on the host, pass `-I
os/include`. The target's macros (`__trivm__`, the ternary machine),
`__trinix__` (the OS) and `__TRC__` (this compiler) are predefined. Code for the machine (trytes, trit
arithmetic, the builtins) goes under `__trivm__`, code for the OS under
`__trinix__` (docs/ARCH.md), so a build for another machine keeps the
second and drops the first.

### Language

- **Types:** `char` (one tryte, ±9841), `int`/`long`/`short` (one word),
  `long long` (two words, 64-bit), pointers, arrays, structs, unions,
  enums, typedefs, function pointers.
- **Unsigned types** wrap as in C:

  | type                                      | wraps modulo        |
  |-------------------------------------------|---------------------|
  | `unsigned int`/`unsigned long`/`uint32_t` | 2³²                 |
  | `uint16_t`                                | 2¹⁶                 |
  | `uint8_t` (`__uint8`)                     | 2⁸                  |
  | `unsigned char`                           | 3⁹ (0..19682)       |

  `unsigned char` keeps a whole tryte, so text codepoints survive.
  A string literal's UTF-8 is decoded into one code point per tryte;
  a code point a tryte cannot hold (above 19682, such as U+FDFC)
  becomes `?`, and tas refuses a `.tryte` outside -9841..19682.
  The usual arithmetic conversions apply, including signed/unsigned
  comparisons. trc implements them as C11 says (conv.c: promotions,
  then rank, signedness and precision); the target maps each C integer
  type to one of its type objects (target.c), and on trivm `short`,
  `long` and `_Bool` are `int` (41 value bits) and `unsigned long` is
  `unsigned int`, so `long` against `unsigned int` gives `unsigned
  int`.
- **64-bit integers** (`long long`, `int64_t`, `uint64_t`) have exact
  binary semantics. They are stored as two 32-bit limbs, and the
  arithmetic runs in helpers in `os/lib/arch/trivm/rt64.c`. Converted
  to an unsigned type that wraps (`uint32_t`, `uint16_t`, ...) they keep
  their value modulo its range, whatever their size; converted to a
  signed word type they are exact when they fit a word.
- **Floating point:** `float` (one word, 21-trit mantissa, about 10
  digits) and `double`/`long double` (two words, 45 trits, about 21.5
  digits) use the ternary FPU (docs/ISA.md). Real literals are
  converted exactly from their decimal digits and rounded once
  (`tools/trc/tfconv.c`, shared with libc's strtod and printf), and
  constant expressions fold with the FPU's rounding, so static
  initializers like `2 * M_PI` work. A `double` is handled like
  `long long`: expressions leave its address in r1. Float arguments to
  variadic functions are promoted to double. `FLT_RADIX` is 3.
- **Sizes are in trytes:** `sizeof(int)` is 3 and `sizeof(long long)`
  is 6. Code that hard-codes byte sizes or reinterprets memory as
  integers (type punning) is not portable to trivm. Code that builds
  integers from bytes with shifts and masks works.
- **Statements:** all of C's: `switch`, `goto`, `do`/`while`.
- **Expressions:** `?:` (its operands take the usual arithmetic
  conversions: `n ? 1 : x64` is 64-bit), the comma operator, compound
  assignments (`u32 += i64` and `u64 <<= i64` included), casts, `sizeof`
  (in trytes). A shift takes the type of its promoted left operand,
  including when trc folds it at compile time.
- **Initializers:** for globals they may contain addresses (`&x`,
  arrays, functions, string literals, plus or minus a constant); local
  arrays and structs can be initialized too, including nested struct
  members initialized from struct values. A file-scope `int x;` is a
  tentative definition (C11 6.9.2): a later `int x = 1;` defines it,
  and without one it is zero, in bss emitted at the end of the file.
- **Constant expressions** take `offsetof(T, m)` (`&((T *)0)->m`, as
  `<stddef.h>` defines it), so it can size an array.
- **Preprocessor:** `#include`, object-like and function-like
  `#define` (function-like exactly when `(` touches the name), variadic
  macros (`...`/`__VA_ARGS__`, GNU `name...` and `, ##__VA_ARGS__`),
  `#x` stringification, `##` pasting, `#if`/`#ifdef`/`#elif`/`#else`,
  `-D name=value` and `-D name` (=1), read as the body of a
  `#define` placed before the file, as gcc does: a string, a negative
  number or an expression too; directives inside a macro call's
  arguments (`F(a,` newline `#ifdef X` ... `)`), as gcc and clang take
  them,
  `__FILE__`, `__LINE__`, `__func__`. An integer literal made by `##`
  (`n ## ULL`) is read as one from the source, 64-bit values included.
  An `#if` line is macro-expanded like C's
  (`defined` first, names left over are 0) and takes C's operators,
  `?:` included, in 64-bit `intmax_t` and `uintmax_t` (a `U` suffix,
  or a literal beyond `intmax_t`, makes it unsigned), exact on every
  host (tools/trc/cppif.c on cval.c).
- **Constant tests:** the branch of an `if` whose test is a constant
  (`if (sizeof(long) == 8)`) is not compiled, so functions only it
  calls need not exist. It stays when a `case`, `default` or goto label
  inside it can be jumped to.
- **Calls:** arguments are converted to the prototype's parameter types.
- **Struct values:** structs can be passed, returned and assigned by
  value.
- **Bit-fields** are accepted, but each one takes a whole word.
- **Not supported:** hexadecimal float literals.
- **libm limits:** `frexp` and `ldexp` work in powers of 2, which are
  inexact in ternary; `scalbn` scales by `FLT_RADIX` = 3 exactly.
  Trigonometric argument reduction is accurate to about |x| = 10^7.

Bit operators keep binary two's-complement meaning, so existing C code
ports unchanged, on a 41-bit window (values within ±2⁴⁰). `~x` is
`-x-1`. With a constant operand trc inlines them as arithmetic: `x &
(2^k-1)` is a remainder, `x & 2^k`, `x | 2^k`, `x ^ 2^k` and `x &
~2^k` test and add or subtract one bit, `x >> k` is a floor division
and `x << k` a multiplication. With two variables they call helpers in
`libc` (`os/lib/arch/trivm/rt.c`) that work four bits per step through
a table.

The native ternary operations are builtins, one instruction each:

| builtin | instruction | meaning |
|---|---|---|
| `__tmin(a, b)` | TMIN | tritwise minimum (ternary AND) |
| `__tmax(a, b)` | TMAX | tritwise maximum (ternary OR) |
| `__tmul(a, b)` | TMUL | tritwise product |
| `__tsum(x)` | TSUM | the sum of x's 27 trits |
| `__tdot(a, b)` | TDOT | Σ aᵢ·bᵢ over the 27 trit pairs: 27 ternary multiply-adds |
| `__tshl(x, n)` | SHL / SHLI | shift by n trits, n < 0 shifts right (rounds, balanced) |
| `__text(x, pos, len)` | TEXT | the trit field pos..pos+len-1 of x, balanced |
| `__tins(x, v, pos, len)` | TINS | x with that field replaced by the low len trits of v |

`pos` and `len` of `__text`/`__tins` must be constants with
0 ≤ pos, 1 ≤ len, pos + len ≤ 27. `(char)x` is `__text(x, 0, 9)`.

Portable code writes them as `<tern.h>`'s `t_sum`, `t_dot`, `t_mul`,
`t_min`, `t_max`, `t_shl`, `t_ext` and `t_ins`: macros for the
builtins on trivm, exact C on other machines (docs/ARCH.md step C3).

### Calling convention

```
 caller: push arguments right to left (one word each, two for 64-bit
         values: lo at the lower address), CALL f, then pop them
 callee: PUSH lr; PUSH fp; MOV fp, sp; sp -= frame
         arguments from fp+6 upwards, locals below fp
 result: r1 (64-bit and double: r1 = lo, r2 = hi).
 Scratch: r1..r8, r15.   Preserved: sp, fp, r9..r14, r16..r23.
```

trc keeps hot word-sized locals and parameters in the preserved
registers (`tools/trc/regs.c`). A function saves the ones it uses below
its locals in the prologue and restores them in the epilogue, so the fp
chain and the argument offsets are unchanged. Hand-written assembly that
uses r9..r14 or r16..r23 must preserve them. `setjmp` saves and
`longjmp` restores them (`jmp_buf` is 17 words).

Arguments always sit at fixed offsets, so `<stdarg.h>` is just pointer
arithmetic.

### Front end and back end

trc is one pass: statements and declarations are parsed and their code
is asked of the back end as they go, through the `be_*` hooks declared
in tools/trc/trc.h (docs/TOOLCHAIN-TARGETS.md §2.4 has the design).

- **Front end** (the C language): lex.c, cpp.c and cppif.c (`#if`),
  parse.c, conv.c (the type rules: promotions, conversions, casts,
  folding), decl.c,
  types.c, init.c (initializers parsed into items and evaluated),
  stmt.c, regs.c (which locals get a register), out.c (the output
  buffer, labels and held-back jumps), peep.c (the peephole engine),
  main.c.
- **trivm back end:** tools/trc/trivm/expr.c (expressions into r1), tools/trc/trivm/ops.c
  (operators, the bit helpers, unsigned wrap, conversions),
  tools/trc/trivm/assign.c (assignments, ++/--, calls), tools/trc/trivm/wide.c (two-word
  values: long long and double), tools/trc/trivm/frame.c (prologue and epilogue,
  parameter homes, frame slots, register homes, return, switch, data,
  bss, strings), tools/trc/trivm/peep.c (the peephole's mnemonic table);
  trivm.h is their own header.
- **riscv64 back end** (docs/TOOLCHAIN-RV64.md §3, "As built"):
  tools/trc/rv64/types.c (LP64 types, layout, exact constants), tools/trc/rv64/ops.c
  (registers, spills, conversions, operators), tools/trc/rv64/expr.c
  (expressions into a0, compare-and-branch), tools/trc/rv64/call.c (psABI calls,
  assignments, ++/--), tools/trc/rv64/frame.c (prologue and epilogue, parameter
  homes, return, switch, data); rv64.h.
- **target.c** holds each target's facts (target.h: name, units, word
  and pointer size, predefined macros), its data model (the types, the
  array and struct layout rules), its constants (`tgt_fold`,
  `tgt_convert`, the type of a literal, string units, and the float
  format: `tgt_fconst` and friends, tfconv.c on trivm) and the dispatch
  of every `be_*` hook and the peephole table to the target's back end,
  a switch on the target, Plan 9 style.
- **cval.c** holds a target constant exactly, as the two 32-bit limbs
  of its 64-bit image, with only `+ - * / %` on longs below 2^40, so a
  trivm-hosted trc computes what a 64-bit host does. The lexer's limbs,
  `#if` and constant expressions go through it (tests/cc/cval.c checks
  it against `unsigned long long`, under the host cc and under trc). tfconv.c is the ternary float format.

### Code quality passes

trc computes every expression into r1. Two cheap passes cut the moves
that leaves behind:
- **Peephole** (`tools/trc/peep.c`, with trivm's mnemonic table in
  `tools/trc/trivm/peep.c`), over each function body before it is written: `OP r1, ...` followed by `MOV rX, r1` becomes `OP rX, ...`
  when r1 is not read afterwards on any path (labels, both sides of a
  branch, jumps; RET and the end of the body read r1, and so does
  anything the pass does not understand).
- **No-op casts and loads.** A cast that generates no code (word to
  word, pointer to pointer) no longer hides a register variable, and in
  `*p + expr` the load from a pointer register moves after `expr` when
  `expr` neither calls nor stores to memory (C leaves the order of the
  operands unspecified), so neither side goes through the stack.

Together they removed 18-25% of the instructions run by the crypto port
(SHA-256, ChaCha20, AES, X25519, Ed25519, DH), measured with
`cryptotest bench` against the compiler before them.

Three more passes came from the riscv64 back end (2026-12-08):
- **Registers by name in the peephole.** trivm/peep.c tells the engine
  which registers a line reads or only writes, so a move into a scratch
  register is folded into its reader and an ADDI computing an address
  into the load's displacement. trivm's MOV is an ADDI and sets nz; the
  passes delete only moves no branch reads the flag of.
- **Registers by liveness** (trivm/alloc.c, after rv64/alloc.c): over
  the finished body, the callee-saved homes and the word slots read only
  by LDW and written only by STW at their own offset get registers by
  liveness: a scratch register r8..r2 the body does not name when not
  live across a call, else a callee-saved one. A promoted access becomes
  a MOV, so a slot whose access a branch on an older flag follows stays
  in memory; parameters stay in their slots; functions with pair
  instructions are left alone. It is off by default for now:
  `TRC_ALLOC=1` turns it on (with it, Lua built for trivm misreads the
  first character of a script in the pkg suite, not yet explained).
  `TRC_NOLEAF=1` and `TRC_NOREGTAB=1` turn off the other two, to tell
  one pass's bug from another's.
- **Frameless leaves.** A function that calls nothing, saves nothing and
  reads fp only for its parameters at its top gets no frame: it reads
  them off sp and ends in RET. A fault in one shows its caller as the
  innermost frame of a backtrace.

Instructions run, before and after the three (the allocator on), for
tests/cc programs on trivm: cval 280.3M to 230.5M (-17.7%), int64 11.55M to 9.46M (-18%),
sqlitec 3.87M to 3.17M (-18%), bfconv 24.4M to 21.7M (-10.7%), tfconv
466.7M to 452.1M (-3.1%). Self-hosting stays byte-identical: every
decision depends only on the text and capped counts.

## Building inside trinix

`/usr/src` holds the sources of the toolchain, libc, the kernel and the
base programs, and a POSIX Makefile for them (generated by
`os/gensrcmk.sh` from the host Makefile's lists, run by pdpmake):

```
cd /usr/src
make                 tas, tld, trc, fsck into /usr/obj
make libc            /usr/obj/lib/libc.a and crt0.o
make kernel          /usr/obj/kernel/kernel
make installkernel   kinstall it into the other kernel slot (the next boot tries it)
make bin             the base programs
make world           all of these
make install         copy them into place (root)
```

`tests/self/run.sh` checks that the toolchain, libc and kernel made
this way are byte-identical to the host build.

How the two stay in step, so that moving a file needs no script edit:

- **/usr/src mirrors the repository** without the os/ level: os/install.sh
  copies os/{kernel,lib,bin,sbin,tests,boot} and tools/ as whole trees
  (os/lib/x.c is /usr/src/lib/x.c, tools/trc/ is /usr/src/tools/trc/),
  and os/include as /usr/include.
- **The lists come from the Makefile.** `LIBC_SRC`, `KERN_SRC`, `CRT0_SRC`,
  `SELF_C` (one-file tools), `TAS_SRC`, `TLD_SRC` and `TRC_SRC` are
  source paths in link order (the objects of tas, tld and trc go to
  /usr/obj/tas.d, tld.d and trc.d) (a name in
  `LIBC_C` or `KERN_C` is found as NAME.tas or NAME.c in the directories
  the Makefile lists). gensrcmk.sh gets them in the environment and
  writes one rule per source, with the `"quoted"` includes it reaches as
  prerequisites.
- **Objects are named by basename** (`/usr/obj/lib/x.o` wherever x.c
  lives), as tas names a module by its file name: a basename may appear
  only once per link, and gensrcmk.sh stops if it does not.

## cc: driver (inside trinix)

`cc [-c] [-S] [-v] [-o out] [-I dir] [-D x] files...` accepts `.c`,
`.tas`, `.o` and `.a` files. Unless `-nostdlib` is given it links
`/usr/lib/crt0.o` and `/usr/lib/libc.a`. Intermediate files go in
`/tmp`.

## tfs: disk images (host only)

```
 tfs mkfs   IMG NBLOCKS NINODES KERNEL.trx [old]
                                  the kernel in slot A (old: the first
                                  boot-block format, to test upgrade)
 tfs kernel IMG KERNEL.trx [MAP]  into the other kernel slot, on trial
                                  (docs/OS.md "Kernel slots A and B")
 tfs boot   IMG                   show the boot block and the slots
 tfs boot   IMG active A|B        make a slot the active one, as good
 tfs boot   IMG tries N           the trial boots before a fallback
 tfs upgrade IMG                  first format -> slots A and B, in place
 tfs grow   IMG NBLOCKS           a bigger disk, the files kept
 tfs mkdir  IMG /path
 tfs mknod  IMG /path MAJOR MINOR
 tfs put    IMG HOSTFILE /path    UTF-8 text -> codepoints, TRX -> words
 tfs cat    IMG /path
 tfs ls     IMG /path
 tfs fsck   IMG [-y|-p]           check the file system; -y or -p repairs
 tfs mkfs8  IMG NBLOCKS NINODES   a binary TFS (riscv64's disk, docs/OS.md)
```

On a binary TFS image (tools/tfs8.c) mkdir, mknod, put, putb, chmod,
chown, cat, getb, ls, fsck and grow work too.

`tfs fsck` checks inodes and block pointers (a block two inodes claim,
or one inode twice, stays with the first claim and every later one
gets a copy), the directory tree (`.`,
`..`, dead entries, cycles), the block bitmap and link counts, and
moves unreferenced inodes to /lost+found. Exit status: 0 clean, 1
repaired, 4 problems left. `make fsck` runs it on the disk image (and
refuses while a trivm has it open).

`os/mkdisk.sh` builds `out/disk-trivm.img`: the system, `/usr/include`,
`/usr/lib` and the sources in `/usr/src`.
