# TOOLCHAIN-RV64.md: the riscv64 back end, and notes for AArch64

Part of the multi-target toolchain design. docs/TOOLCHAIN-TARGETS.md
has the overview, trc as it is, and the interface (sections 0-2). This
file is sections 3 and 4. docs/TOOLCHAIN-TARGETS-PLAN.md has testing,
stages and open questions.

The psABI facts here come from the RISC-V ELF psABI's calling-convention
chapter (riscv-non-isa/riscv-elf-psabi-doc, riscv-cc.adoc).

## 3. riscv64

### 3.1 The instruction set

**RV64G:** I, M, A, F and D, plus Zicsr and Zifencei. trivm's RV64
core implements exactly these (TOOLCHAIN-TARGETS-PLAN.md §5.8).

- **M** covers `*`, `/` and `%`.
- **A** is for the kernel's and libc's compare-and-swap (`lr.d`/`sc.d`)
  and fences.
- **F and D** are float and double (§3.4).
- **Zicsr and Zifencei** are for the kernel and the module loader.

**Not at first: the C (compressed) extension.** It saves about a quarter
of the code size, but it changes instruction sizes. Every size decision
would then have to be made in tas's relaxation loop (§3.6). It can come
later as a tas option, off by default (TOOLCHAIN-TARGETS-PLAN.md §7,
Q8).

### 3.2 The ABI

**Data model:** LP64 as in TOOLCHAIN-TARGETS.md §2.2:

- `char` unsigned, `short` 2, `int` 4, `long` and pointers 8;
- natural alignment, little-endian;
- `long double` is `double`. This is the one deviation from the psABI,
  which makes it binary128.

**Calling convention: the standard psABI integer convention with the
`lp64` floating-point ABI.**

- **Arguments:** a0..a7, then the stack in 8-byte slots. `sp` is
  16-aligned at every call.
- **Results:** a0, or a0:a1.
- **Preserved:** s0..s11 and sp. Everything else is scratch: ra,
  t0..t6, a0..a7, and every f register. Under the integer-only
  convention the psABI says the fs registers "can always be considered
  temporaries".
- **Floating point under `lp64`:** float and double arguments and
  results travel in *integer* registers, as bit patterns. The F/D
  instructions still do the arithmetic; only the calls avoid the FP
  registers.
- **Variadic arguments** are passed like named ones. The callee stores
  a0..a7 into a *varargs save area* "immediately below the entry sp".
  The register arguments and the stack arguments are then contiguous,
  and `va_list` "has the same representation as `void*`".
  - So `<stdarg.h>` stays pointer arithmetic, as on trivm, with 8-byte
    slots: `#define __va_size(t) ((sizeof(t) + 7) / 8 * 8)`.
  - The psABI's exception, aligned register pairs for 16-byte-aligned
    variadic values, does not arise: there is no 16-byte scalar, since
    `long double` is `double`.
  - regs.c already keeps every parameter in memory when one has its
    address taken, as `va_start` does.
- **Structs:**
  - up to 8 bytes are passed in one register, up to 16 in two;
  - larger ones by reference, to a copy the caller makes;
  - returns of up to 16 bytes come back in a0:a1;
  - larger returns go through an address the caller passes as an
    implicit first argument.

  Inside trc a struct value is its address, as on trivm. The call and
  return hooks do the conversion.

**Why the standard convention (decided), when nothing but trinix's own
code runs on the machine:**

1. **The cost is the same.** A private convention would still need
   register arguments to be fast. Putting all arguments on the stack
   keeps trivm's model, but doubles the memory traffic of every call.
2. **The rules are written down by someone else.** The psABI document
   (CC-BY-4.0) is the specification the ABI tests are written from
   (TOOLCHAIN-TARGETS-PLAN.md §5.5), instead of rules we would invent
   and test against ourselves.
3. **Debuggers and disassemblers understand the frames**, and code
   built by another compiler could still be linked in one day (through
   its assembly, translated, or a TOB8 converter); nothing in this
   design depends on that.

**Why `lp64` and not `lp64d` (doubles in fa0..fa7):**

- **trc is an accumulator machine.** With `lp64` a double is a 64-bit
  value in the accumulator like any other, and only the arithmetic moves
  it into ft0/ft1 (`fmv.d.x`) and back (`fmv.x.d`). One register class
  is visible to calls, returns, spills and struct copies.
- `lp64d` would need a second accumulator and FP argument assignment,
  for speed that trinix does not need: its numeric work is the ternary
  integer code.
- Q2 in TOOLCHAIN-TARGETS-PLAN.md keeps `lp64d` open for later.

**Frame layout.** A function that has a frame keeps s0 as its frame
pointer. A function that calls nothing and addresses nothing off s0
or sp (every value in registers, see "Registers by liveness" below)
has no frame: no prologue, its body and `ret`. Nothing on riscv64
walks the s0 chain (tdb and the emulator's crash backtrace are
trivm's).

```
 higher   stack arguments 9, 10, ...           <- entry sp = s0
          varargs save area a0..a7 (variadic functions only, 64 bytes)
          ra, old s0
          saved s1..s11 (the ones the function uses)
          locals, compiler temporaries, spill slots
 lower    outgoing stack arguments              <- sp (16-aligned, fixed after the prologue)
```

**`sp` never moves after the prologue.**

- A value that must survive a subexpression goes into a spill slot
  chosen by nesting depth (`sd a0, -N(s0)`), not a push.
- Outgoing stack arguments are stored at `0(sp)`, `8(sp)` and so on;
  the frame reserves the most any call in the body needs.

As on trivm, the prologue is written after the body (out.c), when the
frame size, the spill depth and the saved registers are known.

**Parameters:**

- A parameter that regs.c gives a register home is moved there from
  its argument register, narrowed as its type's load would leave it
  (`addiw` for an int, a mask or a shift pair for chars and shorts).
  Its slot is not stored unless the body names it.
- Otherwise its home is a frame slot (the save area when the function
  is variadic) and the prologue stores it there, as wide as the type
  (all eight registers, whole, in a variadic function).
- These moves and stores, and the copies of structs passed by
  address, are put in front of the body before the peephole pass, so
  they are optimised with it.

**Registers by liveness (tools/trc/rv64/alloc.c).** After the
peephole, the finished function is read back as a control-flow graph
and its candidates get registers again by liveness, the way QBE's
allocator works on its IL (owner, 2026-12-07: QBE's ideas, trc's own
code). Candidates are the s-registers the body names and every scalar
frame slot (local, parameter slot, spill or temporary) loaded and
stored only at its own offset, with one width, and never addressed
(`addi x, s0, N`). One that is not live across a call goes to a
caller-saved register the body never names (a2..a7, t0..t6), the
others to s1..s11; the most used, weighted by loop depth, choose
first; a slot that finds nothing, or is not worth a new callee-saved
register, stays in memory. A caller-saved register that the body
names only in moves with one variable (a parameter arriving in a3, a
value handed to a call in a2, a parameter narrowed in place) becomes
that variable's home, and the moves go. A promoted store becomes a move narrowed
for its loads, a load a move. Anything the pass does not understand
leaves the function as it was; the peephole runs once more after it.
`TRC_NOALLOC` turns the pass off.

The peephole also folds an address computed by an add into the
displacement of the load or store that uses it, when the add's result
is read nowhere else: `ADDI t, i, 1; ADD a0, p, t; LBU a1, 0(a0)`
(p[i + 1]) becomes `ADD a0, p, i; LBU a1, 1(a0)`.

**System calls (libc's sys.tas, not the compiler):**

- `ecall` with a7 = trinix's call number, arguments in a0..a5, the
  result in a0; negative means an error, as now.
- The numbers stay trinix's (ARCH.md Q10).

**The SSA middle end (tools/trc/ir/; owner, 2026-12-07).** The
default way through the back end since it passed the full run; it
replaces everything above from the expression trees on, and
`TRC_OLDBE` selects the text back end above instead. It now
serves both byte machines: what is machine in it (registers and
classes, calling convention, caller/callee-saved sets, frame,
immediate range, emission) sits behind a per-target table
(ir/mach.c), riscv64's output unchanged (proven byte for byte
over the kernel and world when the table landed); x86-64's
emission and measurements are in docs/PORT-X86-64.md §2:

- `lower.c` turns the trees into IR: blocks of instructions on virtual
  registers, riscv64's integer operations in a uniform form (`bin`,
  `bini`, `set`, `ext`, `load`, `store`, `call`, `br`, ...), with the
  value rules of the old back end (int sign-extended, unsigned char
  zero-extended, a float's bits in an integer register). stmt.c's
  labels, jumps and dropped branches reach it through out.c's hooks.
  regs.c gives every eligible variable a home; the frame is laid out
  as before (frame.c).
- `cfg.c`: successors, predecessors, reverse postorder, dominators,
  loop depth. `ssa.c`: pruned SSA in, parallel copies out (critical
  edges split, a temporary only for a cycle).
- `opt.c`, twice: copy propagation, constant folding with riscv64's
  semantics and immediate forms, GVN down the dominator tree, load
  forwarding within a block (not in a function that mentions
  volatile), loop-invariant code motion into a preheader, dead code
  (loads stay).
- `ra.c`: graph colouring (Chaitin and Briggs) with the calling
  convention's registers precoloured, a call defining every
  caller-saved one, conservative coalescing (Briggs, George), moves
  biasing the colour, spills into frame slots and another round; t6
  is kept for large offsets.
- `emit_rv.c` (and `emit_x86.c` for x86-64): the old frame, blocks
  in order (unreached ones left out), a leaf with nothing in memory
  gets no frame.

`TRC_NOSSA` skips the SSA passes, `TRC_IROFF=letters` single ones (c
copies, k constants, g GVN, l loads, m code motion, d dead code),
`TRC_IRDUMP` prints the IR after each stage. Measured with `trivm -m
rv64 -v` on tests/cc: 12-25% fewer instructions executed than the
text back end above; the kernel's text 315 KB against 382 KB.

### 3.3 Instruction selection

**Register roles, against trivm:**

| role | trivm | riscv64 |
|---|---|---|
| accumulator | r1 | a0 |
| second operand | r2 | a1 |
| scratch | r3..r8, r15 | t0..t6, a2..a7 |
| register homes (regs.c) | r9..r14, r16..r23 (14) | s1..s11 (11) |
| frame pointer / return address / zero | fp / lr / r0 | s0 / ra / zero |
| keep a value across a subexpression | PUSH / POP | spill slot by depth |
| FP work registers | the integer ones (ternary FPU) | ft0..ft2, never live across a call |

**C operators.** `int` and `unsigned int` live in 64-bit registers
*sign-extended*, both of them, as the psABI requires.

| C | `long`, pointers | `int`, `unsigned int` |
|---|---|---|
| `+ - *` | add sub mul (addi) | addw subw mulw (addiw) |
| `/ %` signed | div rem | divw remw |
| `/ %` unsigned | divu remu | divuw remuw |
| `<<` | sll slli | sllw slliw |
| `>>` signed / unsigned | sra srai / srl srli | sraw / srlw |
| `& \| ^` | and or xor (andi ori xori) | the same: sign-extended in, sign-extended out |
| `~x`, `-x`, `!x` | xori -1, sub from zero, seqz | xori -1, subw, seqz |
| `a < b` (value) | slt / sltu | slt / sltu |
| `a == b` (value) | xor + seqz | xor + seqz |
| branch on `a op b` | beq bne blt bge bltu bgeu (operands swapped for > and <=) | the same |

**Why this works:**

- Comparing the sign-extended images of two `unsigned int` values with
  `bltu` gives their 32-bit unsigned order, because sign extension
  preserves that order. No zero extension is needed before a compare.
- Bit operators on sign-extended inputs give sign-extended results.

**Loads, stores and conversions:**

- **Loads** pick lb/lbu/lh/lhu/lw/lwu/ld by type. Since `char` is
  unsigned, `lbu` is the common case.
- **Stores** (sb/sh/sw/sd) truncate by themselves.
- **Conversions:**
  - `int` → `long`: nothing.
  - `unsigned int` → a 64-bit type: `slli 32` then `srli 32`.
  - A 64-bit value → `int`: `addiw rd, rs, 0` (sext.w).
  - To `char`: `andi 255`.
  - To `signed char` or `short`: a pair of shifts.
- **trivm's bit helpers, `bit_const` and `wrap_r1` have no counterpart
  here.** C's operators are native.
- **There is no `long long` machinery:** it is `long`. trivm's gen64.c
  and rt64.c have no riscv64 counterpart.

**Addresses and constants:**

- **Globals** are reached PC-relatively: `auipc` plus `addi`, `ld` or
  `sd` (`lla`, and `ld rd, sym`). Code works at any address: the kernel
  at 0x80200000, programs at 0x10000.
- **Constants:** `li` in tas expands to `addi`, to `lui`+`addiw`, or to
  a longer sequence for 64-bit values, by a fixed algorithm documented
  in tas/rv64.c.
- **Immediates** are 12 bits (±2048). Larger frame offsets go through
  t0, as trivm's `LI r15` does for its 12-trit field.

**Calls:**

1. Arguments are evaluated right to left into the accumulator and
   spilled to slots, as trivm pushes them.
2. Then the stack ones are copied to the outgoing area and a0..a7 are
   loaded.
3. `call sym` (auipc+jalr) or `jalr ra, 0(t1)` for a function pointer.

This is chibicc's push-then-pop marshalling without the moving `sp`.

**Floating point:**

- **Operations:** the left operand's bits go into ft0 and the right
  one's into ft1 (`fmv.d.x`), then `fadd.d ft0, ft0, ft1` (or `fsub.d`,
  `fmul.d`, `fdiv.d`), then `fmv.x.d a0, ft0`. float uses the `.s` forms, with `fmv.w.x` and
  `fmv.x.w`.
- **Comparisons:** `feq.d`, `flt.d` and `fle.d` write 0 or 1 into an
  integer register, and are false on NaN, as C wants.
- **Casts** use the `rtz` rounding mode for float to integer:
  `fcvt.w.d`, `fcvt.l.d`, `fcvt.lu.d`, and the reverse `fcvt.d.*`.
- **Constants** are the bit pattern from bfconv.c, put in with `li`.
- **sqrt** is `fsqrt.d` in libc's assembly, as trivm's fpu.tas is.

**Other statements:**

- `switch` is a compare chain, as on trivm. A jump table of
  label-difference words can come later.
- Bit-fields keep trc's meaning (one unit each) until stage 3 adds the
  psABI's packing (Q10).

**Peephole.** peep.c's engine is target-free: it walks paths, labels and
branches, and asks whether the accumulator is still read. Only its
knowledge of mnemonics is trivm's.

- Split: `peep.c` (the engine) plus a table per target of which
  mnemonics write their first operand, which read everything, and which
  are branches.
- The riscv64 table turns `addw a0, s1, s2` followed by `mv s3, a0` into
  `addw s3, s1, s2` when a0 is dead, as trivm's does.

**Predefined macros:**

- `__riscv`, `__riscv_xlen=64`, `__riscv_float_abi_soft`,
  `__riscv_mul`, `__riscv_atomic`, `__riscv_flen=64`;
- `__LP64__`, `_LP64`, `__CHAR_UNSIGNED__`, `__SIZEOF_LONG__=8`,
  `__SIZEOF_POINTER__=8`, `__BYTE_ORDER__=__ORDER_LITTLE_ENDIAN__`;
- `__trinix__` and `__TRC__`.

`make archcheck` should then pass `-march=rv64g -mabi=lp64` to clang, so that it sees
the same `__riscv_float_abi_soft`.

### 3.4 Large functions and branch range

- **Conditional branches reach ±4 KiB** and `jal` ±1 MiB. trc jumps
  anywhere inside a function (loop tests at the bottom, `break`, the
  `switch` dispatch after the body). Some of trinix's functions (sh's
  parser, vi, the TLS code) are longer than 4 KiB.
- **trc does not know instruction sizes.** It writes text.
- **tas relaxes branches (§3.6).** trc always writes the short form,
  `bne a0, zero, .L12`, and tas widens it to `beq a0, zero, 1f; j .L12`
  when the target is out of reach.
- **The alternative, always writing the long form,** costs an
  instruction on every branch (about 10% of code) and still fails
  beyond 1 MiB.

### 3.5 What the back end does not do (yet)

- **Leaf-function shortcuts.** Every function has the full frame; a
  later peephole can drop ra and s0 saves in leaves.
- **Jump tables.**
- **Floating-point registers across statements.**
- **Linker relaxation (call → jal).** tas and tld never shrink code, so
  sizes are fixed once tas is done. That also keeps cross builds
  identical.

**As built (stage 2, tools/trc/rv64/*.c), integer C:**

- **Data model** as in §3.2: `char` and `unsigned char` are one object;
  `long` and `long long` are two (ranks 5 and 6) of 8 bytes; `_Bool`
  is 1 byte. Structs and unions take their largest member's alignment
  (`struct type.align`), arrays their element's. Bit-fields keep trc's
  meaning, one member of the declared type each.
- **Constants** fold in cvals modulo the type's width (tools/trc/rv64/types.c);
  a value beyond a 27-trit word stays in an `N_NUM`'s limbs (`big`),
  so a trivm-hosted trc folds the same. A literal's type follows C's
  list for its suffix and base (the lexer now records a single `L`).
  `sizeof` is `unsigned long`, a pointer difference `long`, and an index
  is converted to `long` before it is scaled.
- **Strings** are UTF-8; a `\x` or octal escape above 127 is that byte
  (the lexer marks it `RAW_BYTE` + the byte on binary targets).
- **Frame:** every register argument has its home in the save area
  below s0, one 8-byte slot each (all eight a0..a7 in a variadic
  function), stack arguments above s0, so a two-slot struct split
  between a7 and the stack is contiguous; a struct over 16 bytes,
  passed by address, is copied into a frame slot by the prologue. The
  prologue moves sp in two steps (the 16 + save-area bytes, then the
  rest) and saves ra, s0 and the s-registers the finished body uses
  (s1..s11, after alloc.c); offsets beyond 12 bits go through t6. A
  leaf with nothing in memory has no frame.
- **Expressions** into a0; spills to frame slots by depth; calls
  evaluate every argument into a spill slot right to left, then load
  a0..a7 and the stack area (the frame reserves the most any call
  needs). Struct arguments of up to 16 bytes go through an aligned copy
  and are loaded as words.
- **Not yet:** the peephole table (the engine is given none and
  changes nothing), jump tables, leaf shortcuts. The ternary builtins
  are a compile error that names `<tern.h>`.

**As built (stage 3, 2026-11-28), floating point
(tools/trc/rv64/float.c, tools/trc/bfconv.c):**

- **Values:** `float` and `double` are IEEE binary32 and binary64,
  `long double` is `double`. A value is its bit pattern in an integer
  register, so calls, returns, spills, struct copies, varargs (8-byte
  slots; a float argument to `...` is promoted to double) and register
  homes (regs.c may give a float local an s-register) need nothing of
  their own. A double uses all 64 bits; a float its 32 bits,
  sign-extended (as LW and FMV.X.W leave them); memory takes 4 or 8
  bytes (LW/SW, LD/SD).
- **Operations** as designed above: `FMV.D.X ft0, a0`, `FMV.D.X ft1,
  a1`, `FADD.D ft0, ft0, ft1` (FSUB, FMUL, FDIV), `FMV.X.D a0, ft0`;
  the `.S` forms with FMV.W.X/FMV.X.W for float. Only ft0 and ft1, and
  never across anything else; every rounding instruction uses `dyn`
  (frm, round to nearest unless a program changes it).
- **Comparisons:** FEQ, FLT, FLE into a0 (a > b is FLT with the
  operands swapped; != is FEQ then XORI 1), false on NaN; a branch on
  one compares a0 with zero. A value's truth (`if (x)`, `!x`, `&&`,
  `?:`, conversion to `_Bool`) is "not FEQ with 0.0": -0.0 is false,
  NaN true. Negation is FNEG (FSGNJN), not 0 - x.
- **Conversions:** to an integer FCVT with `rtz`, the W, WU, L or LU
  form by the target type (char and short through W); from one FCVT.S
  or .D with W, WU (an `unsigned int`'s low 32 bits), L or LU (char,
  short and _Bool are already extended); FCVT.S.D and FCVT.D.S between
  the two. Out of range or NaN to an integer is undefined in C;
  riscv64 saturates (NaN gives the largest value) and trc folds
  constants the same way.
- **++, --, op=:** ++ and -- add ±1.0 (FCVT from ±1); `a op= b` is
  rewritten by the front end as `a = a op b` (the lvalue's address
  taken once).
- **Constants** are folded exactly by bfconv.c, in integers that stay
  below 2^40 (the same bits whether trc runs on the host, on trivm or
  on riscv64; tests/cc/bfconv.c checks the trivm-hosted build):
  decimal to binary through a 66-bit quotient of big integers and a
  sticky bit, `+ - * /` correctly rounded with IEEE's special cases,
  conversions to and from 64-bit integers, comparisons (an
  initializer may compare constants). A NaN result is the canonical
  quiet NaN, as RISC-V's. A constant is loaded with LI of its bits;
  static data gets its bytes.
- **Predefined:** `__riscv_flen` 64, `__riscv_fdiv`, `__riscv_fsqrt`;
  `__riscv_float_abi_soft` stays (the ABI is lp64).
- **tas** (tools/tas/rv64f.c) has every F and D instruction of RV64G,
  f registers by number or ABI name, the optional rounding mode
  operand (`rne rtz rdn rup rmm dyn`), and FMV.S/D, FNEG.S/D, FABS.S/D,
  FMV.X.S, FMV.S.X and the FCSR pseudos (FRCSR, FSCSR, FRFLAGS,
  FSFLAGS, FRRM, FSRM); rv64enc checks them against rv_f, rv64_f,
  rv_d and rv64_d.
- **Tests:** rv64cc runs tests/cc/float.c, tests/rv64/cc/fpops.c (every
  operator and conversion over edge values, folded against run time,
  calls with arguments on the stack, varargs, structs), fpsat.c
  (riscv64's own answers for NaN and out-of-range conversions), and,
  linked with libc under tests/rv64/cc/libcrt.tas, fpio.c (printf,
  strtod, sscanf; exact ties beyond 800 digits) and libm.c (within 1
  ulp of the host, the exact functions bit for bit; ulpcmp.py).

**libc's side** (os/lib/arch/riscv64): fpconv.c gives fpconv.h's
digits and strtod through bfconv.c, `%a` (rounded to nearest, ties to
even, on the whole value; macOS rounds a dropped 8 down on that one
digit) and the `0x1.8p3` input form; fpu.tas is sqrt, sqrtf and fma
(FSQRT, FMADD); math.c, mathexp.c and mathtrig.c are the rest of
libm, in C: correctly rounded on a high-precision reference for exp,
log, pow and their kin, sin/cos/tan within 0.53 ulp with argument
reduction good for any finite double, the host's libm within 1 ulp
except where the host itself is off (tan up to 3 ulp, acosh and atanh
2: ulpcmp.py says so); mathgen.py computes every constant.

### 3.6 The assembler (tas --target=riscv64)

**Syntax: tas's own, as on trivm (decided).** No GNU syntax and no
`clang -S` input. The instruction *names* are the RISC-V ISA manual's,
so the manual is the reference for what each one does.

**Lexical rules (the same as trivm's):**

- one statement per line; `;` starts a comment; labels `name:`; local
  labels `.Lnnn`;
- mnemonics in any case; trc writes upper case (`ADDW`, `LD`,
  `FADD.D`, `FCVT.L.D`);
- registers as ABI names (`zero ra sp gp tp t0..t6 s0..s11 a0..a7`,
  `fp` = `s0`, `ft0..ft11 fs0..fs11 fa0..fa7`) or `x0..x31`, `f0..f31`;
- a rounding mode is a last operand where the manual has one:
  `FCVT.W.D a0, ft0, rtz` (default `dyn`).

**Directives:** tas's set, with sizes in bytes on riscv64:

- sections `.text .data .bss`; symbols `.global`, `.extern`, `.equ`;
- data: `.byte` (1), `.half` (2), `.word` (4), `.dword` (8). The sizes
  follow the ISA manual's names (LW/SW move a word of 32 bits); on
  trivm `.word` is its 27-trit word. `.dword` takes a symbol (an ABS64
  relocation), `.word` a symbol that must fit 32 bits (ABS32);
- `.zero n`, `.asciz "..."` (UTF-8 bytes, as written);
- `.align n`: pad to a multiple of n bytes (n a power of two). On
  trivm every statement starts on a word, so trivm needs no `.align`.

Nothing is "accepted and ignored": an unknown directive is an error, as
on trivm.

**Operands:** `imm(reg)`; numbers in decimal, `0x` hex or `'c'`;
`sym`, `sym+n`, `sym-n`. There are no `%hi`/`%lo`/`%pcrel_*`
operators: a PC-relative pair only comes from a pseudo-instruction, so
tas always knows the anchor of each LO12 relocation and writes it into
the TOB8 record (§3.7).

**Pseudo-instructions:**

- `NOP LI LA MV NOT NEG NEGW SEXT.W SEQZ SNEZ SLTZ SGTZ`;
- `BEQZ BNEZ BLEZ BGEZ BLTZ BGTZ BGT BLE BGTU BLEU`;
- `J JR RET CALL TAIL`;
- `FMV.S FMV.D FNEG.D FABS.D`, `FENCE` without operands;
- `CSRR CSRW CSRS CSRC CSRWI`;
- `LD`/`LW`/`LBU`/... `rd, sym` and `SD`/`SW`/... `rs, sym, rt`
  (an AUIPC pair, rt is the scratch register for the address);
- `LA` is AUIPC + ADDI: there is no GOT.

**Encoding uses arithmetic only.** An instruction word is below 2^32, so
fields go in as `value * 2^shift` sums of non-negative parts. The trc
subset needs no bit operators for that. 64-bit data and `li` constants
go through cval (TOOLCHAIN-TARGETS.md §2.3).

**Branch relaxation (the only span-dependent step):**

- The first pass runs repeatedly, with a per-statement "long form" flag:
  a conditional branch to a local label out of B-type reach becomes the
  inverted branch over `jal zero`, 8 bytes.
- Sizes only grow, so the loop ends, and the result does not depend on
  the host.
- The second pass emits. The flags are indexed by statement number, so
  re-reading the file, as tas does today, keeps working.

Plan 9's loaders resolve branch lengths with the same kind of
multi-pass loop. tas is the place for it here, because our linker
patches but never resizes.

**tas's core stays shared:** line splitting, symbols, sections, `.equ`,
expressions, the passes, relocation records, the module name from the
basename, and object writing. tas/trivm.c and tas/rv64.c hold the
opcode tables, operand parsers and encoders. The section buffer holds
units (trytes or bytes), and `align` comes from the target.

**As built (stage 2, tools/tas/rv64.c, tas/rv64d.c, rv64enc.h):**

- RV64IMA, Zicsr, Zifencei, and ECALL, EBREAK, MRET, SRET, WFI and
  SFENCE.VMA; the pseudo-instructions above; F and D in tas/rv64f.c
  (§3.5, stage 3). AMOs are written `AMOADD.W rd, rs2, (rs1)`, with `.AQ`,
  `.RL` or `.AQRL` appended; LR is `LR.D rd, (rs1)`; JALR is
  `JALR rd, imm(rs1)` or `JALR rs1` (rd = ra); FENCE takes two sets of
  `iorw` letters or none (`iorw, iorw`); CSRs by number or by their
  manual name (`mstatus`, `mepc`, `cycle`, ...).
- `.ascii` besides `.asciz`; `.align` raises the section's alignment,
  which TOB8 records. Instructions are only allowed in `.text`, which
  is aligned to 4 before every instruction and label.
- `LI`'s sequences (tas/rv64d.c): ADDI for -2048..2047; LUI, then ADDIW
  when the low 12 bits are not zero, for a signed 32-bit value;
  otherwise, recursively, LI of `(v - lo12) >> 12` with its trailing
  zeros dropped, SLLI by 12 plus their number, and ADDI lo12.
- A reference to a symbol of the same section (a branch, JAL, CALL, LA,
  a load or store of a symbol) is resolved by tas; any other gets a
  relocation. Branch relaxation runs pass 1 again until no branch
  changes its form; a label that is still unknown in the first round
  makes it run once more.
- rv64enc.h keeps the immediate layouts of the formats and the
  relocation kinds; tld/rv64.c patches with the same functions.
- Checked by suite `rv64enc` (tests/rv64/enc/run.sh, opcodes.py) against
  riscv-opcodes at a pinned commit: every instruction above and the
  table's pseudo-instructions that tas has, with boundary registers
  and immediates; LI's expansions evaluated for edge values;
  relaxation at the 4 KiB boundary in both directions; out-of-range
  operands refused.

### 3.7 Object and library formats: TOB8 and TLIB8

**Recommended: our own object format.** It is TOB3's structure in bytes.

```
 "TOB8"                                   4 bytes
 target id, module name                   1 = riscv64, 2 = aarch64
 size and alignment of text, data, bss    bytes
 nsym,  per symbol:     name, section, offset, global
 next,  per external:   name
 nrel,  per relocation: section, offset, kind, target section,
                        [target name when the section is -1], addend,
                        [anchor: for a LO12 kind, the offset of its auipc]
 text bytes, data bytes
```

**Encoding:**

- Integers are signed LEB128: written and read with `% 128` and
  `/ 128`, and no wider than a 27-trit word (TOOLCHAIN-TARGETS.md
  §2.3).
- A name is its length, then its bytes.
- TLIB8 is TLIB's index and members, in the same encoding.

**riscv64 relocation kinds** (S = symbol, A = addend, P = the place):

| kind | patches | value |
|---|---|---|
| 1 ABS64 | 8 data bytes | S + A |
| 2 ABS32 | 4 data bytes | S + A, must fit |
| 3 CALL | auipc + jalr at the offset | S + A − P, within ±2 GiB |
| 4 PCREL_HI20 | auipc | hi20 of S + A − P |
| 5 PCREL_LO12_I | I-type immediate | lo12 of S + A − (address of the anchor auipc) |
| 6 PCREL_LO12_S | S-type immediate | the same |
| 7 BRANCH | B-type | S + A − P, within ±4 KiB |
| 8 JAL | J-type | S + A − P, within ±1 MiB |

Here hi20 = floor((v + 2048) / 4096) and lo12 = v − hi20·4096. Branches
to labels in the same section are resolved by tas and need no record.

**Why not ELF relocatable objects:**

- **The case for ELF** would be other tools reading or linking our
  objects. The decision of 2026-11-27 drops them (no llvm), and reading
  other compilers' ELF objects would mean the long tail they emit
  (R_RISCV_RELAX, ALIGN, paired-label LO12s, .eh_frame, comdat, section
  groups), far more work than the 8 kinds above.
- **ELF's PCREL_LO12 points at the *label* of its auipc**, so tld would
  have to find that auipc's HI20 record. TOB8 stores the anchor
  directly.
- **TOB8 keeps one code path in tld** for trivm and the binary targets:
  the same reader and the same symbol rules. Only the field encoders
  differ.

Decided: TOB8 and TLIB8.

### 3.8 Executables and the kernel: ELF64

**Recommended: tld writes static ELF64 executables** (ET_EXEC,
EM_RISCV).

- **PT_LOAD segments:**
  - text, readable and executable, at 0x10000, so the pages below catch
    null pointers;
  - data, readable and writable, at the next 4096-byte page;
  - bss through `p_memsz > p_filesz`.
- **Entry `_start`.**
- **Section headers with `.symtab` and `.strtab`** unless `-s`.
- **No dynamic section, interpreter or relocations.**

**Why ELF here and not a TRX-like format of our own:**

- **The kernel's binfmt for riscv64** (ARCH-PORT.md) is an ELF64 static
  loader of about 350 lines.
- **A loader reads it at its own addresses:** trivm's RV64 machine (or
  trinix's riscv64 BIOS) loads the kernel's PT_LOAD segments, and
  any other RISC-V machine or firmware could too.
- **Standard tools read ELF** (readelf, gdb, objdump, where someone has
  them), so a crash address maps to a symbol without ours.
- **The writer is small:** about 200 lines, with every field written as
  little-endian bytes through cval.

**The kernel:**

- It is linked as ELF at the kernel base of trivm's RV64 machine. That
  machine (its memory map, devices, the firmware or BIOS that starts the
  kernel and in which mode) is not decided yet:
  TOOLCHAIN-TARGETS-PLAN.md §7, Q15. The earlier draft's 0x80200000 and
  OpenSBI were QEMU virt's.
- tld's `-r` flat output stays available, for a loader of our own like
  trivm's BIOS (ARCH.md "Boot information").
- `-M` maps and `-K` module links work as on trivm. A module is a TOB8
  relocatable link, which insmod relocates in user space; nothing in it
  is riscv64-specific beyond the relocation kinds.

**Addresses fit a host `long` on every host** (TOOLCHAIN-TARGETS.md
§2.3). The user half of Sv39 is below
2^38, and kernel addresses in the upper half are negative as signed
numbers, above −2^38. So tld computes layout in plain longs, and only
the 8-byte fields go through cval.

### 3.9 What the linker does, in short

1. Read TOB8 objects and TLIB8 libraries (only the members needed).
2. Resolve globals, with duplicate and undefined checks, as today.
3. Lay out text, data and bss, *with alignment*. This is new: TOB3 only
   aligns to words. Define `_text _etext _data _edata _bss _end`.
4. Patch the eight relocation kinds, with range checks and a message
   naming the symbol and the object.
5. Write ELF64, a flat image (`-r`) or a map (`-M`). Accept `-K` for
   modules, and `-A` to build TLIB8.

**As built (stage 2, tools/tld/rv64.c):**

- TOB8 starts with the bytes `TOB8` and TLIB8 with `TLB8`, each followed
  by the target as a number (1 = riscv64); everything else is as in
  §3.7 and TLIB's layout, with positions and sizes in bytes.
- The default base is 0x80000000, where trivm's RV64 core has its RAM
  (the earlier 0x10000 waits for a kernel with paging); `-b` takes a
  decimal address.
- The ELF64 file: header, two program headers (text R+X; data and bss
  R+W, `p_memsz` covering bss), the text at file offset 4096 plus the
  base's offset in its page, the data after it at the same distance as
  in memory, then `.symtab`, `.strtab`, `.shstrtab` and seven section
  headers (none with `-s`). Symbols are local (`module$name`, compiler
  labels left out) then global, FUNC in text and OBJECT elsewhere.
  `e_flags` is 0: no C extension, the soft-float ABI.
- `-r` writes the bytes from the base to the end, bss as zeros.

### 3.10 libc and runtime pieces the toolchain implies

Most of the libc split is ARCH.md step C. This list is only what the
compiler expects:

- **crt0.tas:** argc, argv and envp from the stack, as the kernel's
  exec builds them for riscv64 (ARCH.md `arch_exec_stack`), then `main`,
  then `exit`.
- **sys.tas:** about 70 stubs (`ecall`), `__sigtramp`, and
  setjmp/longjmp. setjmp saves sp, s0, ra and s1..s11, so `jmp_buf` is
  14 longs.
- **No trc runtime:** no rt64.c or fp.c (rt.c holds only the 64-bit
  printf and strtoll digits). Every C operator is an instruction.
- **`<stdarg.h>`, `<stdint.h>`, `<limits.h>` and `<float.h>`** for
  riscv64 under include/arch/riscv64/ (ARCH.md step C2). `float.h` gets
  IEEE's values and `FLT_RADIX` 2; `<math.h>` makes signbit,
  fpclassify and isnormal IEEE's (sign of -0.0 and NaN, subnormals)
  off trivm.

## 4. AArch64: what differs

The second binary target. **Nothing in §2.4's interface may assume
RISC-V.** The differences that test that:

| topic | riscv64 | aarch64 | consequence for the interface |
|---|---|---|---|
| compare and branch | fused (`blt a0, a1, L`), no flags | flags: `cmp` then `b.lt`; also `cbz`/`tbz` | the hook is "branch if `a op b`" (and "set to `a op b`"), never "compare" then "branch". trivm's one-flag CMP+B is the same shape as AArch64's |
| zero register | x0 is always zero | encoding 31 is `xzr` *or* `sp`, depending on the instruction | the back end owns its register names; the front end never says "r0" |
| stack pointer | an ordinary register | must be 16-aligned whenever it is used as a base | a "keep this value" hook, not PUSH/POP. The spill-slot scheme of §3.2 serves both |
| immediates | 12-bit signed for arithmetic and memory | 12-bit unsigned (optionally `<< 12`) for add/sub; bitmask immediates for logic; load/store offsets scaled by the access size (or 9-bit unscaled with `ldur`); constants built with `movz`/`movk` 16 bits at a time | immediate ranges and constant building are entirely the back end's |
| addressing | `auipc` ±2 GiB, PC-relative | `adrp` (4 KiB pages, ±4 GiB) + `add`/`ldr` with `:lo12:`, the low part scaled by access size | relocation kinds are per target, with per-kind encoders in tld; the "anchor" idea is not needed (the lo12 is page-relative) |
| calls | `call` = auipc+jalr, ±2 GiB | `bl` ±128 MiB, x30 is the link register | CALL relocation per target |
| branch ranges | B ±4 KiB, jal ±1 MiB | B.cond and cbz ±1 MiB, tbz ±32 KiB, B and BL ±128 MiB | relaxation lives in tas, driven by the target's ranges |
| argument registers | a0..a7 | x0..x7; **x8 holds the struct-result address** | the target decides where each argument goes, including the result pointer |
| varargs | `va_list` = `void *` (save area) | AAPCS64 (Linux): `va_list` is a struct (gr_top, vr_top, offsets). Apple's arm64 ABI puts variadic arguments on the stack, so `va_list` is a pointer | for trinix: Apple's rule (variadic arguments on the stack, 8-byte slots), so `<stdarg.h>` stays pointer arithmetic (Q12) |
| floating point in calls | `lp64`: in integer registers | AAPCS64 requires v0..v7; there is no soft-float variant of the standard | integer registers for trinix (as on riscv64), or v-registers to mix with clang; the interface lets the back end classify each argument |
| frame record | ra and s0 saved by the prologue | `stp x29, x30, [sp, #-N]!`, x29 the frame pointer | prologue and epilogue belong to the back end |
| instruction size | 4 (2 with C) | always 4 | no assumption in tas's core |
| `char` | unsigned | unsigned (AAPCS64) | the same data model: a check that the table is not riscv64's by accident |
| test host calls | trivm's RV64 core: an `ECALL` from M mode with a call number (proposed: TOOLCHAIN-TARGETS-PLAN.md §5.4) | whatever runs AArch64 programs then (a core in trivm as for RV64, or a VM; decided at stage 6) | the test harness has one tiny asm stub per target |
| boot | trivm's RV64 machine (Q15) | decided at stage 6 | the kernel link address is the target's |

**AArch64's encoder** is the larger one. Logical immediates need the
N:immr:imms bitmask encoding (about 100 lines, by arithmetic), and
there are many addressing forms. Expect tas_a64.c to be about 1.5 times
tas/rv64.c (TOOLCHAIN-TARGETS-PLAN.md §6).

**x86_64** (ARCH-PORT.md, later) would add two-operand instructions and
a variable-length encoding. trc's accumulator model suits two-operand
code well (`add rax, rcx`). Nothing above assumes three-operand
instructions, because every instruction choice is the back end's.
