# TAS(1)

## NAME

tas - the assembler

## SYNOPSIS

    tas [--target=NAME] [-o FILE.o] FILE.tas

## DESCRIPTION

**tas** turns one assembly file, as trc(1) writes it or by hand, into
a relocatable object for tld(1). Without -o the object is `MODULE.o`
in the current directory. MODULE, the object's module name, is the
file's name without its directory and without anything from its first
dot; tld uses it to tell apart the local symbols of different objects
(`module$name`).

Without `--target`, tas assembles for riscv64 when it runs in trinix
on riscv64, and for trivm everywhere else.

It makes two passes over the file. On riscv64 the first one repeats
while a conditional branch out of reach has to grow into an inverted
branch over a jump; sizes only grow, so this ends, and the result is
the same on every host.

### Syntax

One statement per line; `;` starts a comment. Mnemonics may be in any
case (trc writes them in capitals).

    label:                 a symbol, local to this object unless .global
    .text  .data  .bss     switch to a section
    .global A, B           export symbols (also .globl, .export)
    .extern C              import a symbol; any other undefined name is an error
    .equ NAME, VALUE       a constant (also .set); define it before an
                           instruction whose size depends on it
    OP OPERANDS            an instruction, a pseudo-instruction or a
                           data directive of the target

Operands are registers, memory references `OFFSET(REG)`, numbers
(decimal or `0x` hexadecimal), characters `'c'`, `.equ` names and
`SYMBOL`, `SYMBOL+N` or `SYMBOL-N`. A reference that tas cannot
resolve itself becomes a relocation for tld.

### trivm

The instructions are those of trivm's ISA. Registers are `r0` to
`r26`, also named `zero` (r0), `sp`, `fp` and `lr`. Every statement
starts on a word boundary, and data directives pad to a whole word.

- `.word E, ...`: words, numbers or `SYMBOL[+-N]`;
- `.tryte N, ...`: trytes, −9841..19682;
- `.asciz "TEXT"`: one tryte per character and a zero;
- `.zero N` (also `.space`): N zero trytes.

The pseudo-instructions:

| pseudo | is |
|---|---|
| `PUSH r` | `ADDI sp,sp,-3` then `STW r,0(sp)` |
| `POP r` | `LDW r,0(sp)` then `ADDI sp,sp,3` |
| `MOV d, s` | `ADDI d, s, 0` |
| `NEG d, s` | `SUB d, r0, s` |
| `LI d, v` | `MOVI` (17 trits) or `LUI` and `ADDI` (any word) |
| `CALL x`, `J x`, `RET` | `B call, x`; `B jmp, x`; `JALR r0, lr, 0` |

### riscv64

The instructions of RV64G (I, M, A, F, D, Zicsr, Zifencei) and
`ECALL`, `EBREAK`, `MRET`, `SRET`, `WFI` and `SFENCE.VMA`, with their
names from the RISC-V manual. Registers go by their ABI names
(`zero`, `ra`, `sp`, `gp`, `tp`, `t0`..`t6`, `s0`..`s11`, `a0`..`a7`,
`fp` for s0, `ft0`..`ft11`, `fs0`..`fs11`, `fa0`..`fa7`) or as
`x0`..`x31` and `f0`..`f31`. A rounding mode (`rne`, `rtz`, `rdn`,
`rup`, `rmm`, `dyn`) may be the last operand; the default is `dyn`. CSRs
are named by number or by their manual name. Instructions are allowed
only in `.text`.

- `.byte`, `.half`, `.word`, `.dword`: 1, 2, 4 and 8 bytes; `.word`
  and `.dword` may hold a symbol;
- `.ascii`, `.asciz`: the UTF-8 bytes of a string, the second with a
  zero;
- `.zero N` (also `.space`): N zero bytes;
- `.align N`: pad to a multiple of N bytes (a power of two).

The pseudo-instructions are the manual's: NOP, LI, LA, MV, NOT, NEG,
NEGW, SEXT.W, SEQZ, SNEZ, SLTZ, SGTZ, the branches against zero and the swapped
ones (BEQZ, BGT, BLEU, ...), J, JR, RET, CALL, TAIL, FMV, FNEG, FABS, the
CSR forms, and loads and stores of a symbol through an AUIPC pair.
There are no `%hi` or `%lo` operators. An unknown directive is an
error on both targets.

### Objects

On trivm the object is TOB3, a stream of words: on the host a word is
8 bytes, in trinix 3 trytes. On riscv64 it is TOB8, the same layout in
bytes, starting with the characters `TOB8`. Either holds the module
name, the sizes of text, data and bss, the symbols, the external
names, the relocations and the contents of text and data.
/usr/share/doc/reference/TOOLCHAIN.md and TOOLCHAIN-RV64.md describe
them field by field.

## OPTIONS

- **--target=***NAME*: assemble for NAME, `trivm` or `riscv64`.
- **-o** *FILE*: write the object to FILE.

## EXIT STATUS

0 on success; 1 at the first error, which is reported as
`tas: FILE:LINE: message`; 2 for a wrong command line or an unknown
target.

## FILES

- `/usr/share/doc/reference/ISA.md`, `ISA-RV64.md`: the instruction
  sets.
- `/usr/share/doc/reference/TOOLCHAIN.md`, `TOOLCHAIN-RV64.md`: the
  assembly language and the object formats.

## EXAMPLES

    tas -o hello.o hello.tas
    tas fib.tas                    # writes fib.o
    tas --target=riscv64 -o start.o start.tas

## STANDARDS

Not in POSIX, which has no assembler. The syntax is tas's own on both
targets, with `;` for comments: neither GNU as's directives nor its
`%hi`/`%lo` operators are accepted. tas writes trinix's own object
formats, not ELF, and makes no debugging information.

## SEE ALSO

trc(1), tld(1), cc(1), tdb(1), ternary(7)
