# TOOLCHAIN-TARGETS.md: one toolchain, several machines

**Status: accepted (2026-11-27), with
the changes listed in §0. Stage 1, the refactor, is done
(TOOLCHAIN-TARGETS-PLAN.md §6.1 has what it built and what stage 2
needs); §1 describes trc before it.** It describes
how trc, tas and tld grow from a trivm-only toolchain into one toolchain
with several back ends (trivm, then riscv64, then aarch64), selected by
`--target`.

The design is split over three files:

- **this file:** the decisions it starts from, trc as it is today, the
  proposed split and the target interface (sections 1-2);
- **docs/TOOLCHAIN-RV64.md:** the riscv64 back end, assembler, object
  and executable formats, and notes on AArch64 (sections 3-4);
- **docs/TOOLCHAIN-TARGETS-PLAN.md:** testing, the staged plan with
  sizes, and open questions (sections 5-7).

## 0. Starting point

**Decided (2026-11-27):**

- RV64 is the first binary machine, AArch64 the second.
- The port is built, and later self-hosted, with our own toolchain
  retargeted. clang stays a syntax and reference check
  (`make archcheck`).
- One toolchain with several back ends, selected by `--target` (as Go
  and Zig do), so any machine builds for any other.
- A cross-built result equals a native one byte for byte. Packages rely
  on it: the target machine and the toolchain version enter the recipe
  hash, the build host does not.
- Text on binary machines is UTF-8 (`char` is a byte). The data model is
  read from a header. libm and float printing for binary machines are
  our own code.

**Decided on this design (2026-11-27):**

- RV64 calls follow the standard RISC-V psABI (its specification is
  CC-BY-4.0).
- Our own object and library formats (TOB8, TLIB8); ELF64 only for
  executables and the kernel, where a loader needs it.
- tas keeps its own syntax on RV64: no GNU syntax, no `clang -S` input.
- No QEMU and no llvm. The trivm emulator gets an RV64 core of its own
  (trinix for RV64 runs in trivm), checked by the official riscv-tests
  (BSD-3-Clause), which a test fetches at a pinned revision; they are
  not kept in this repository.

The earlier draft assumed GNU syntax, llvm-mc as the encoding oracle,
clang `-S` output as tas input and QEMU with semihosting as the
machine. Those parts are rewritten here and in the two other files.

**What this supersedes.** Some older text describes a clang-built port:

- docs/ARCH-PORT.md, the "toolchain" row (clang, ld.lld, llvm-objcopy,
  "no self-hosting");
- ARCH-PORT.md's "Self-hosting stays a trivm property" and "cc ... on
  riscv there is no compiler inside";
- docs/ARCH.md §1, obstacle 5 ("a binary port is cross-built").
- ARCH-PORT.md's machine (QEMU virt, OpenSBI, virtio): trinix for RV64
  runs in trivm's RV64 core, whose machine is still open
  (TOOLCHAIN-TARGETS-PLAN.md §7, Q15).

ARCH.md §5 decision 3 already records the change. Those lines should be
updated when this design is accepted. This document does not edit them.

**The recommendations in one list** (reasons in the sections named):

1. Keep trc a one-pass compiler that writes assembly text. Split it into
   a shared front end and per-target back ends behind a small interface
   of code-generation hooks and a data-model table. No IR for now (§2.5).
2. Represent every target constant exactly, as 32-bit limbs, never in a
   host `long` beyond a 27-trit word. Fold constants with the target's
   arithmetic, never the host's (§2.3).
3. riscv64: RV64G (IMAFD, Zicsr, Zifencei), no C extension at first. The
   standard psABI integer calling convention with the `lp64` float ABI:
   floating-point values travel in integer registers, but F/D
   instructions do the arithmetic (TOOLCHAIN-RV64.md §3.2).
4. The data model follows the psABI (LP64, `char` unsigned) except
   `long double`, which is `double` (§2.2).
5. The assembler keeps tas's own syntax on every target (upper-case
   mnemonics, `;` comments, tas's directives), with the ISA manual's
   instruction names (TOOLCHAIN-RV64.md §3.6). Decided.
6. Our own byte object format (TOB8) and library format (TLIB8).
   Executables and the kernel are ELF64, static (TOOLCHAIN-RV64.md
   §3.7-3.8). Decided.
7. Testing needs no RISC-V compiler, no QEMU and no llvm: behaviour
   against the host `cc`; programs run on trivm's own RV64 core; the
   core is checked by the official riscv-tests, and tas's encodings by
   the official riscv-opcodes table (both BSD-3-Clause, fetched at a
   pinned revision by the test that needs them; TOOLCHAIN-TARGETS-PLAN.md
   §5). Decided (the core and riscv-tests); the encoding table is
   recommended.
8. Stage 1 is a refactor whose trivm output is byte-identical. Every
   later stage is testable on its own (TOOLCHAIN-TARGETS-PLAN.md §6).

## 1. trc today

### 1.1 Pipeline

trc reads C and writes tas assembly in one pass. **There is no tree for
statements, only for expressions:**

- lex.c and cpp.c produce tokens;
- parse.c builds a typed tree per expression;
- decl.c, stmt.c and init.c parse declarations and statements, and
  *emit code as they go*.

Around that pass:

- **regs.c** reads each function body ahead (`slurp_block`) to choose
  register homes.
- **out.c** buffers a function's text, so the prologue can be written
  last, once the frame size and the saved registers are known.
- **peep.c** rewrites that text before it is written.

**Consequence for the design.** The interface between the front end and
a back end has to be a set of hooks called *during* parsing (emit this
expression, this branch, this label, this return, this data object). It
cannot be a tree handed over at the end. §2.5 argues that this is
acceptable.

### 1.2 Where the ternary machine is baked in

**Data model (types.c, main.c, decl.c, init.c):**

- Sizes are in trytes. `char` is 1; `short`, `int` and `long` are all one
  word (3), and so are pointers; `long long` and `double` are 6.
- `long` and `short` are not separate types: `declspec` returns `ty_int`
  for both.
- Structs are padded to 3; a struct of chars only keeps its exact size.
  Arrays of non-char elements are padded to 3.
- Frame slots and parameter offsets are `(size + 2) / 3 * 3`. The first
  argument is at `fp+6`, or `fp+9` when a struct result pointer comes
  first.

**Unsigned types are a modulus, not a width (`struct type.umod`):**

| type | modulus |
|---|---|
| `unsigned char` | 19683 (a whole tryte) |
| `__uint8` | 256 |
| `unsigned short`, `__uint16` | 65536 |
| `unsigned int`, `unsigned long` | 2^32 |

A value is held as a non-negative number in a word. Every operation is a
signed one followed by a wrap (`wrap_r1`). Comparisons are therefore
signed CMPs, and the tree does not record whether a comparison is
unsigned.

`arith_type` is "C's usual arithmetic conversions, reduced to what trivm
has". With `long` the same as `int`, an `unsigned int` operand wins
against `long`.

**Two-word types (gen64.c):**

- `long long` and `double` are "wide".
- An expression of such a type leaves the *address* of its value in r1
  (a frame temporary), as structs do.
- 64-bit integer arithmetic calls rt64.c through `(dst, a, b)` pointers.

**Constants (parse.c, lex.c, cpp.c, init.c):**

- `fold`, `wrap_const`, `eval_const` and `cpp.c`'s `cx_*` (`#if`)
  compute in the host's `long`.
- The lexer marks a literal "big" when it exceeds a 27-trit word (the
  `887`/`3162750941` test) and then carries exact 32-bit limbs
  (`w_lo`, `w_hi`).
- `wrap_const` knows 19683/9841 for `char`.
- `emit_static` builds the data image in a `long img[]`, one entry per
  tryte.

**Characters and strings (lex.c, gen.c):**

- The lexer decodes UTF-8 source into code points.
- A string literal is an array of code points, emitted one per tryte
  (`.tryte`).
- `sizeof "é"` is 2.

**Floating point (lex.c, parse.c, tfconv.c):**

- A real literal is converted to the ternary format *in the lexer*
  (`__tf_from_dec`).
- Constant expressions fold with `__tf_arith`, and conversions with
  `__tf_convert` and `__tf_to_long`.
- `float` is one word and `double` two.
- tfconv.c (635 lines) is integer-only, so it gives the same bits on
  every host. libc's printf and strtod use it too.

**Ternary extensions:**

- The builtins `__tmin __tmax __tmul __tsum __tdot __tshl __text
  __tins` become node ops 100-107. `__text`/`__tins` check `pos + len
  <= 27` in parse.c.
- `#pragma trc byte_char`: `unsigned char` is `__uint8`.
- `#pragma trc int32`: conversion of an unsigned 32-bit value to `int`
  wraps.
- The keywords `__uint8` and `__uint16`.
- The predefine `__trivm__`.

**Code generation (gen.c, gen64.c, stmt.c, init.c, peep.c):**

- An accumulator design: every expression into r1, scratch r2..r8, PUSH
  and POP for values that must survive.
- One flag (`nz`), with CMP followed by `B cond`.
- Immediates of 12 trits (±265720) and 17 trits.
- LDWX/STWX scale an index by 3.
- The C bit operators go through helpers in rt.c (a 41-bit window), or
  inline arithmetic when one operand is a constant (`bit_const`).
- Register homes are r9..r14 and r16..r23 (regs.c `regnum`).
- `switch` is a compare chain; prologue and epilogue are in
  `function_body`.
- peep.c parses trivm mnemonics.

### 1.3 Measured

`tools/trc` has 6424 lines at 366a5ef. **A rule anyone can re-run**
classifies every function body:

- **back end** if it calls an emitter (`emit`, `outf`, `label`,
  `emit_jump`, `fprintf(out`, or a helper built on them: `li`,
  `wrap_r1`, `normmod`, `call_helper`, `gen_copy`, ...);
- else **target facts** if it mentions a ternary constant or rule
  (19683, 9841, 265720, 3812798742493, 887, 27, `__tf_*`, `umod`,
  `UMOD32`, `/ 3 * 3`, `+ 2) / 3`, `size == 3`);
- else **generic**.

(A body runs from a column-0 line with `(` to the next column-0 `}`.)

| file | generic | target facts | back end |
|---|---|---|---|
| cpp.c | 25 fn / 528 | 1 / 28 (`#if` arithmetic) | |
| lex.c | 18 / 168 | 2 / 254 (`lex_raw`: numbers, real literals) | |
| parse.c | 23 / 372 | 12 / 430 | |
| decl.c | 9 / 251 | 1 / 48 (`local_decl` frame slots) | |
| types.c | 18 / 145 | 3 / 52 (sizes, layout) | |
| init.c | 11 / 226 | 2 / 37 | 4 / 128 (data image, local stores) |
| stmt.c | 2 / 17 | | 3 / 309 (`stmt`, `function_body`) |
| regs.c | 8 / 162 | 1 / 6 (`reg_type`) | |
| out.c | 6 / 60 | | 4 / 29 |
| main.c | | | 1 / 71 |
| gen.c | 13 / 137 | 1 / 9 | 29 / 902 |
| gen64.c | 1 / 7 | 2 / 17 | 11 / 296 |
| peep.c | 8 / 166 | | |
| tfconv.c | 16 / 193 | 13 / 363 | |
| **total** | **158 / 2432** | **38 / 1244** | **52 / 1735** |

**Corrected by hand:**

- **peep.c (211 lines) is trivm back end.** It parses trivm mnemonics;
  the regex misses it because it emits nothing.
- **gen.c's 137 "generic" lines are back-end helpers** (`cond_name`,
  `is_aggr`, `regof`, ...).
- **tfconv.c (635) is the trivm float format.** It is a target library,
  not front end.
- **stmt.c's `stmt()` is mostly parsing.** Only about 90 of its 260
  lines emit (the `switch` dispatch, `return`, `goto`); the prologue and
  epilogue in `function_body` are about 30 more.
- **out.c is generic:** its "emit" functions are the buffer itself.
  main.c is generic once the predefines and the final `.extern` lines
  come from the target.

**The result:**

| part | lines today | after the split |
|---|---|---|
| front end, unchanged | ~2300 | cpp, lex (but numbers), decl, out, regs' scan, parse's tree building |
| front end with target facts | ~1300 | parse.c's folding, conversions and sizes; types.c; init.c's parsing; lex's numbers; cpp's `#if`; stmt.c's parsing |
| trivm back end | ~2200 | gen.c, gen64.c, peep.c, stmt.c's emission (~120), init.c's emission (~130) |
| trivm target library | 635 | tfconv.c |

**Two thirds of trc's front-end lines carry no target knowledge.** The
other third (~1300 lines in ~40 functions) is where the work is. Much
of it is not "move behind a hook": it is new front-end work for the
LP64 type model (§2.2).

### 1.4 tas and tld today

**tas.c (745 lines):**

- **Generic (~450):** line splitting, labels, the symbol table,
  sections, `.global`/`.extern`/`.equ`, expressions, the two passes,
  relocation records, and writing the object.
- **trivm (~300):** the opcode table, the R/I/U/B/X encoders,
  `balmod`, the pseudo-instructions (PUSH, POP, LI, CALL, RET),
  `.word`/`.tryte`, word alignment, the four relocation kinds, and the
  host UTF-8 decoding in `.asciz`.

**tld.c + tldar.h (693 lines):**

- **Generic (~550):** reading objects and indexed libraries, symbol
  resolution, member selection, the layout of text, data and bss, the
  linker symbols, `-M` maps, `-K` kernel maps, and `-A` archives.
- **trivm (~140):** `patch` (balanced fields, word offsets for
  branches), the PAGE of 2187, and the TRX writer.

**wio.h** is the only code that knows a host word (8 bytes of BCT) from a
trinix word (3 trytes).

## 2. The proposed split

### 2.1 Principles

1. **One binary per tool, `--target=NAME`.**
   - Names are the ARCH.md directory names: `trivm`, `riscv64`,
     `aarch64`.
   - A built-in default exists only for compatibility: `trivm` until a
     riscv64 trinix exists. After that the default is the machine the
     tool was compiled for, from its predefine.
   - Makefiles, cc and the package builder always pass the target
     explicitly, so no result depends on a default.
2. **The front end knows C, not the machine.** Every size, alignment,
   signedness, constant operation, string encoding and float format
   comes from the target.
3. **The back end knows the machine, not C's syntax.** It gets typed
   expression trees and statement-level calls (branch, label, return,
   switch, data object) and writes assembly text.
4. **Two schemes in the toolchain's own code** (owner, 2026-12-07).
   The shared parts of trc (front end, cval, the peephole engine) and
   the trivm back end stay in the trc subset: no unsigned arithmetic,
   no bit operators, no floating point, no struct values (trc.h). They
   must give the same output on a 64-bit host, on trivm (27-trit
   `long`) and on riscv64 (§2.3). The binary back ends
   (tools/trc/rv64/ and those after it) are plain C: a trc built for
   trivm leaves them out (tools/trc/nobin/stubs.c) and compiles for
   trivm only; one built on a binary machine compiles for every
   target.
5. **trivm's output does not change.** Stage 1 is gated on byte
   identity (TOOLCHAIN-TARGETS-PLAN.md §6).

### 2.2 The data model and the C type model

The target supplies one table:

| item | trivm | riscv64 | aarch64 |
|---|---|---|---|
| address unit | tryte | byte | byte |
| `char` | 1, signed | 1, unsigned | 1, unsigned |
| `short` | 3 (= `int`) | 2 | 2 |
| `int` | 3 | 4 | 4 |
| `long` | 3 (= `int`) | 8 | 8 |
| `long long` | 6 | 8 | 8 |
| pointer, `size_t` | 3 (`size_t` signed) | 8 | 8 |
| `float` / `double` | 3 / 6, ternary | 4 / 8, IEEE | 4 / 8, IEEE |
| `long double` | = `double` | = `double` (psABI: 16, binary128) | = `double` (AAPCS64: 16) |
| alignment | words 3; chars 1 | natural (size), max 16 | natural, max 16 |
| byte order | n/a | little | little |
| bit-fields | one word each | psABI packing (stage 3) | AAPCS64 packing |
| `FLT_RADIX` | 3 | 2 | 2 |

**`long double` is `double` on every target:** one binary format for
libm and printf, as trc already does and as Apple's arm64 ABI does. Only
a structure holding one differs from clang's layout.

**Signed `char` on trivm, unsigned on the binary targets** (both psABIs
say unsigned). ARCH.md B8's `u8` cleanup keeps the kernel correct
either way.

**The C type model needs real work, not just a table.** Today `short`,
`int` and `long` are one type, and unsigned is a modulus. LP64 needs:

- distinct C integer types with ranks (`_Bool` < `char` < `short` <
  `int` < `long` < `long long`) and signedness;
- the integer promotions and C11 6.3.1.8's usual arithmetic
  conversions, decided by rank and by "can the signed type represent
  every value of the unsigned one";
- sub-word loads with zero or sign extension, and truncation on store;
- comparisons and division that know whether they are unsigned (the
  tree must carry it; today it does not need to).

**How trivm stays identical.** The target maps each C type name to a
*machine integer type*: size, signedness, and, on trivm, the modulus.
trivm's mapping makes `short` and `long` aliases of `int`, the same type
object as today. The generic conversion rules then produce exactly
today's types:

- `long` vs `unsigned int` stays `unsigned int` on trivm, because
  `long` *is* `int` there;
- on riscv64 the same rule gives `long`, as C requires.

`unsigned short` stays a word with modulus 65536 on trivm, and is a
2-byte type on riscv64.

### 2.3 Constants: exact, host-independent, in the target's arithmetic

**The constraint.** The compiler runs on three kinds of host: a 64-bit
binary one, trivm (`long` is 27 trits, about ±2^41.8, and `& | ^` work
in a 41-bit window) and riscv64. It must write the same text on all of
them, and a riscv64 constant needs 64 bits.

**The rule for the toolchain's own code:**

- A host `long` may hold only values that fit a 27-trit word
  (±3812798742493, about ±2^41.8): sizes, offsets, counts, small
  constants. Bit operators on them stay within ±2^40, trivm's window.
- Anything that is a target value goes through `struct cval { long lo,
  hi; }`, two 32-bit limbs holding the 64-bit two's-complement image.
  These are today's `w_lo`/`w_hi`, generalized.
- The same holds for assembler immediates, relocation addends, link
  addresses and data images on 64-bit targets.

**cval.c (new, about 350 lines, in the trc subset), shared by trc, tas
and tld:**

- add, sub and mul, limb by limb with 16-bit partial products, so no
  intermediate exceeds 2^40;
- signed and unsigned div and mod (long division in 16-bit steps);
- shifts as multiplications and divisions by powers of two;
- and, or and xor done 8 bits at a time, by arithmetic;
- compare;
- wrap to a width, signed or unsigned;
- decimal and hexadecimal to and from text;
- encode a field (bits p..p+n of a value).

**What uses it:**

- **The lexer** always fills the limbs. Its "big" test stays as it is
  (does not fit a 27-trit word), because that is what a trivm-hosted
  `long` holds. `INT_MAX` in trivm's limits.h is exactly that word, so
  the bound must not move.
- **A literal's C type** is a separate rule, decided by the target from
  the exact value:
  - trivm keeps today's (`int`, or `long long` when big or `LL`);
  - the binary targets use C's list (`int`, then `long`, ...).
- **`fold`, `wrap_const` and `eval_const`** call `tgt_fold(op, a, b,
  type, &r)`. The trivm implementation is today's code on `val`
  (byte-identical). riscv64 and aarch64 use cval, modulo 2^width, with
  C's division rules.
- **cpp.c's `#if`** evaluates in `intmax_t` of the target: a cval with
  the unsigned flag C gives `#if`. trivm keeps today's evaluation if
  the new one changes any result: sameimage decides.
- **case labels, enum values and array sizes** stay host longs within
  the 27-trit word. A case label beyond it becomes an error on every
  target. Whether any source has one, the stage-1 build will show.
- **`emit_static`'s data image** becomes a list of (offset, size, cval)
  items instead of `long img[]` per tryte. The back end writes them
  (`.tryte`/`.word` on trivm; `.byte`/`.half`/`.word`/`.dword` on
  riscv64).

**Floating constants work the same way:**

- The lexer keeps a real literal's decimal digits and exponent; it does
  not convert them.
- The target converts at parse time (`tgt_fconst`):
  - **trivm** calls tfconv.c as today.
  - **riscv64 and aarch64** call **bfconv.c** (new, about 550 lines,
    integer-only): exact decimal to IEEE binary32/binary64 conversion,
    rounded half to even, with the same bignum approach as tfconv.c.
    It also does the arithmetic for folding, conversions to and from
    integers, and the digits for printf.

    As with tfconv.c, libc's strtod and printf share it. That gives
    decision 6's "our own float printing", exact by construction.
- A folded float is a cval holding its bits.

**Characters and strings.** The lexer keeps code points:

- **trivm** emits one per tryte.
- **The binary targets** encode UTF-8 when the literal's type is
  formed, so `sizeof "é"` is 3 there and `char` arrays are bytes.
- **A character constant** above 127 on a binary target has type `int`
  with its code point as value. C leaves a multi-byte character
  constant implementation-defined and clang gives it another value, so
  tests avoid it. Code that compares a `char` with `'é'` is trivm-only,
  as ARCH.md D2 says.

### 2.4 The target interface

Two parts: a table of facts, and code-generation hooks. **Both are
plain C in the trc subset.** The hooks are functions in target.c that
dispatch on the target id with a `switch` (Plan 9 and Go style, one
binary), rather than a struct of function pointers. That is easier to
read in a crash report and costs trc nothing.

```c
/* target.h: facts */
struct target {
    char *name;               /* "trivm", "riscv64", "aarch64" */
    int id;
    int unit_trytes;          /* 1: sizes count trytes, 0: bytes */
    long sz[NCTYPES], al[NCTYPES];  /* per C type, from the table in 2.2 */
    long word;                /* register width in units: 3 / 8 */
    long stack_align;         /* 3 / 16 */
    int char_unsigned, bitfield_pack, flt_radix;
    char **predef;            /* "__riscv=1", "__riscv_xlen=64", ... */
};
extern struct target *T;

/* constants (2.3) */
int  tgt_fold(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r);
void tgt_wrap(struct cval *v, struct type *t);
int  tgt_fconst(char *digits, int nd, long dexp, struct type *t, struct cval *r);
int  tgt_farith(int op, struct cval *a, struct cval *b, struct type *t, struct cval *r);
int  tgt_fconv(struct cval *v, struct type *from, struct type *to, struct cval *r);
int  tgt_str_units(long *cp, int n, long *out);   /* code points -> units */
```

**Code-generation hooks.** They are named by what the front end means,
not by an instruction. **AArch64 is the test:** none of these names
assume RISC-V or trivm.

| hook | called by | trivm today | riscv64 |
|---|---|---|---|
| `be_func_begin(fn, params)` / `be_func_end()` | stmt.c `function_body` | prologue after the body (out.c) | the same: frame, s-register saves, varargs save area |
| `be_expr(n)` / `be_void(n)` | stmt, decl, init | `gen_expr` / `gen_void` | `rv_expr` |
| `be_branch(n, label, jump_if)` | if/while/for/do | `gen_cond`: CMP + B | compare-and-branch (`blt`, `bltu`, ...) |
| `be_jump(l)`, `be_label(l)` | everywhere | out.c's held-back J | `j`, label |
| `be_return(n, type)` | `return` | r1 / r1:r2 / sret copy | a0 / a0:a1 / sret copy |
| `be_switch(slot, cases, n, deflabel)` | `switch` | CMPI chain | compare chain; a jump table later |
| `be_local_init(off, type, items)` | init.c | zero, then stores | the same |
| `be_data(sym, items, size)` / `be_bss(sym, size)` | init.c, decl.c | `.word`/`.tryte` | `.dword`/`.word`/`.half`/`.byte`, `.balign` |
| `be_strings()`, `be_file_end()` | main.c | `.tryte` lines, `.extern` | `.byte` lines, nothing |
| `be_frame_slot(size, align)` | decl, parse's `hidden_local` | `(size+2)/3*3` | aligned bytes |
| `be_param_home(param, i)` | `function_body` | `fp+6+3i` | the varargs save area or a frame slot |
| `be_reg_ok(type)`, `be_nregs` | regs.c | word types, 14 registers | 8-byte and smaller integers and pointers, 11 (s1-s11) |

**Inside a back end, the expression generator owns its conventions:**

- the accumulator register;
- how a value that must survive is kept (PUSH on trivm; a frame slot by
  depth on riscv64 and aarch64, so `sp` never moves after the prologue
  and stays 16-aligned);
- whether two-word values travel by address (trivm's `long long` and
  `double`) or in a register (both are one register on riscv64);
- immediate ranges and how to build a large constant;
- calls and argument registers.

**None of that is in the front end.** gen64.c's "address in r1"
convention is trivm's.

**Ternary builtins** on a binary target are a compile error ("__tdot:
ternary builtin; use <tern.h>"). Code reaches them only under
`#ifdef __trivm__` anyway. The two pragmas are accepted and do nothing
there (`char` is already a byte, `int` already 32 bits).

**As built in stage 1,** the hooks differ from this table in a few
details: TOOLCHAIN-TARGETS-PLAN.md §6.1 lists them.

**Files after the split.** Basenames stay unique: tas names modules by
basename, and /usr/obj is flat (TOOLCHAIN.md). All stay under 600
lines.

```
tools/trc/   cpp.c lex.c parse.c conv.c decl.c types.c init.c stmt.c regs.c out.c main.c
             peep.c (the engine; a mnemonic table per target)
             cval.c target.c target.h trc.h
             tools/trc/trivm/expr.c tools/trc/trivm/ops.c tools/trc/trivm/wide.c tools/trc/trivm/frame.c tools/trc/trivm/peep.c tfconv.c
             tools/trc/rv64/expr.c tools/trc/rv64/ops.c tools/trc/rv64/call.c tools/trc/rv64/frame.c tools/trc/rv64/alloc.c rv64_peep.c bfconv.c
tools/       tas.c tas/trivm.c tas/rv64.c  tld.c tld/trivm.c tld/rv64.c tldar.h wio.h
```

`conv.c` takes the type rules (arith_type, promotions, `mk_cast`) out
of parse.c, which is already 866 lines. gen.c (1173 lines) breaks the
600-line rule today, so stage 1 splits it anyway.

### 2.5 Assembly text or an IR?

**Recommended: keep writing assembly text, per target, from the
expression trees and the statement hooks.**

Reasons:

- **It is what trc is.** One pass, hooks during parsing. An IR would
  first need a statement tree, which trc does not have (§1.1).
- **trivm stays byte-identical**, which an IR lowering would almost
  certainly break.
- **Text is debuggable and diffable.** selfhost and sameimage compare
  `.tas` files today, and peep.c works on text.
- **tas already exists**, and a text format lets a test feed tas
  instruction forms generated from the riscv-opcodes table
  (TOOLCHAIN-TARGETS-PLAN.md §5.2).
- **The size is small.** A back end of this shape is 1500-2500 lines
  (§6).

What we give up:

- **Optimization across statements.** There is no register allocator
  beyond regs.c's homes. Each back end gets its own peephole pass over
  text, as trivm has.
- If a real optimizer is wanted one day, the place for it is a
  per-function IR built from these same hooks (QBE's design shows the
  shape). That is a later, separate decision. (Taken since for the
  byte machines: the SSA middle end of tools/trc/ir/, one per-target
  table behind it; docs/TOOLCHAIN-RV64.md and docs/PORT-X86-64.md.)

### 2.6 How other small compilers do it

We take ideas, not code. Every compiler below is studied from its
documentation or source, and nothing is copied (CONTRIBUTING.md rule 10 is
about ports; trc stays our own code). The licenses were checked in each
project's license file.

| compiler | license | shape | what we take |
|---|---|---|---|
| Plan 9 kencc (8c, vc, 5c, ...) | MIT (Plan 9 Foundation release) | Shared front end in /sys/src/cmd/cc, one directory per machine. The compiler does instruction selection and writes "binary forms of assembly language"; the loader (8l, vl) does the "second half of the assembler": span-dependent branches, branch inversion, MIPS delay slots, data addressing. | The split itself (shared front end, per-machine back end, per-machine assembler and linker sharing a format family); recursive-descent code generation as trc does; branch-length resolution by a multi-pass loop, which we put in tas (§3.6). |
| Go (cmd/compile, cmd/asm, cmd/link) | BSD-3-Clause | Plan 9's descendant: one binary per tool, GOARCH picks the back end, any host builds for any target, reproducible builds. | `--target` in one binary; cross builds that equal native ones; the build host never in the output. |
| LCC (Fraser and Hanson) | Own license, not open source (no sale of derived products) | A documented front-end/back-end interface: a table of size/alignment metrics per type, flags (little_endian, unsigned_char, ...) and a dozen callbacks (defconst, defaddress, defstring, function, emit, ...). | The shape of §2.4: a metrics table plus a small set of callbacks named by meaning. The book only, no code. |
| chibicc | MIT | One-file AST code generator for x86-64 (and RISC-V forks), with a push/pop stack machine. Arguments are evaluated and pushed, then popped into argument registers, with a depth counter to keep `sp` aligned at calls. | Marshalling arguments into psABI registers from an accumulator design (§3.3). |
| 8cc | MIT | chibicc's predecessor, the same stack-machine code generator. | Nothing beyond chibicc. |
| cproc + QBE | cproc: ISC-style (one file MIT, the tests Unlicense); QBE: MIT | A C11 front end writing QBE's SSA text; QBE has amd64, arm64 and rv64 back ends with a real register allocator. | The proof that a small text IR can serve rv64 and arm64; the model if §2.5's "later IR" ever happens. |
| lacc | MIT | A C89 compiler with its own IR and an x86-64 ELF writer. | That a small compiler can write ELF objects directly; we choose not to (§3.7). |
| tcc | LGPL-2.1 | Very fast one-pass compiler with integrated assembler and linker, several targets (i386, x86-64, arm, arm64, riscv64). | One pass plus integrated tools works for many targets. Nothing else: LGPL code must not be copied into trc. |
| Zig | MIT | Every target from one binary, `-target`. | The user-facing model only. |

### 2.7 What "byte for byte" means across hosts

**A binary target's output file is a sequence of byte values 0..255:**

- On a byte host, one per byte.
- Inside trinix (a tryte machine), one per tryte, written with `putc`
  of 0..255 and read with `fread`. These are the existing `tfs putb`
  and `tfs getb` conventions.

**Two builds are equal when these sequences are equal:**

- after `tfs getb` for a file made in trinix;
- or inside trinix, after `tfs putb` of the host's file.

**trivm's files keep today's rule:** the same words, BCT on the host and
three trytes inside trinix.

**The rules that make equality hold:**

1. The compiler's arithmetic follows §2.3.
2. The output order never depends on a host address or a hash of one.
   regs.c hashes name pointers, but only to find entries, never to
   order output; tas writes its symbols in hash-of-name order, which is
   host-independent. Keep it so.
3. No host floating point.
4. No paths in objects: the module name is the basename, as today. The
   `; generated by trc from PATH` comment stays in the `.tas` only.
5. No time stamps and no host names.

**The check is the selfhost suite, extended.** Inside trinix, the
trivm-built trc, tas and tld also build a set of riscv64 objects and
programs, compared with the host-built ones. **That runs from stage 2
on, long before a riscv64 machine boots.** It is the cheapest proof of
"any machine builds for any other".
