# TRC(1)

## NAME

trc - the C compiler

## SYNOPSIS

    trc [--target=NAME] [-I DIR]... [-D NAME[=VALUE]]... [-o FILE.tas] FILE.c

## DESCRIPTION

**trc** compiles one C source file into assembly for tas(1). It
writes FILE.tas, or standard output without -o. It is one pass: the
preprocessor, the parser and the code generator work as the text is
read, with a peephole pass over each function. cc(1) runs it, then
tas and tld; it is seldom run by hand.

The same program builds for every machine it knows; `--target` picks
one. Without it, trc builds for riscv64 when it is the native compiler
of trinix on riscv64, and for trivm everywhere else (on trivm, and on
the host it was built on).

trc predefines `__trinix__` and `__TRC__` (both 1), and the machine's
macros: `__trivm__` for trivm; for riscv64 `__riscv`,
`__riscv_xlen` (64), `__LP64__`, `_LP64`, `__CHAR_UNSIGNED__`,
`__SIZEOF_INT__`, `__SIZEOF_LONG__`, `__SIZEOF_POINTER__`,
`__BYTE_ORDER__` and the `__riscv_` macros of the F, D, M and A
extensions with `__riscv_float_abi_soft`. Code for the ternary
machine goes under `#ifdef __trivm__`, code for the OS under
`__trinix__`.

`#include "FILE"` looks in the including file's directory first;
then both forms search the -I directories in order, then
`/usr/include`.

Errors are printed as `FILE:LINE: error: message`; trc gives up after
20 of them. When there was an error, or the output could not be
written whole, the output file is removed.

### The language on trivm

trivm's unit of memory is the tryte (9 trits) and its word 27 trits.

| type | size (trytes) | values |
|---|---|---|
| `char` | 1 | −9841..9841 |
| `unsigned char` | 1 | 0..19682, wraps modulo 3^9 |
| `short`, `int`, `long`, `_Bool` | 3 | a word; 41 bits for the bit operators |
| `unsigned int`, `unsigned long`, `uint32_t` | 3 | wraps modulo 2^32 |
| `uint16_t` (`__uint16`), `uint8_t` (`__uint8`) | 3 | wrap modulo 2^16, 2^8 |
| `long long`, `int64_t`, `uint64_t` | 6 | exact 64-bit binary integers |
| `float` | 3 | ternary floating point, about 10 digits |
| `double`, `long double` | 6 | ternary floating point, about 21 digits |
| pointers | 3 | |

`sizeof` counts trytes: `sizeof(int)` is 3. A string literal's UTF-8 is
decoded into one Unicode code point per `char`; a code point above
19682 becomes `?`. `FLT_RADIX` is 3, and real constants are converted
exactly from their decimal digits and rounded once.

`& | ^ ~ << >>` keep their two's-complement meaning for values within
±2^40. With a constant operand they are inlined as arithmetic; with two
variables they call helpers in libc. Code that reinterprets memory as
integers of a given byte size does not port to trivm; code that builds
integers from bytes with shifts and masks does.

Arguments are pushed right to left, one word each (two for 64-bit
values and doubles), so `<stdarg.h>` is pointer arithmetic.

### The language on riscv64

LP64, as other riscv64 compilers have it: `char` is an unsigned byte,
`short` 2 bytes, `int` 4, `long`, `long long` and pointers 8, natural
alignment, little-endian. `float` and `double` are IEEE binary32 and
binary64; `long double` is `double`. Calls follow the RISC-V psABI's
integer convention with the lp64 floating-point ABI: floating-point
arguments travel in integer registers. Strings are UTF-8 bytes. The
ternary builtins are a compile-time error that points to `<tern.h>`.

### What trc compiles

- all of C's statements and expressions, structs and unions passed,
  returned and assigned by value, enums, typedefs, function pointers,
  initializers with addresses in them, tentative definitions,
  `offsetof` in constant expressions;
- a constant `if` condition drops the branch not taken, so functions
  only it calls need not exist;
- bit-fields, each taking a whole word on trivm;
- `const`, `volatile`, `register`, `inline`, `restrict` and
  `_Noreturn`, accepted and ignored, and `__attribute__((...))`,
  `__extension__` and `__asm__(...)`, skipped;
- the preprocessor: `#include`, object-like and function-like macros
  (function-like when `(` touches the name), variadic macros with
  `__VA_ARGS__` and the GNU forms `name...` and `, ##__VA_ARGS__`, `#`
  and `##`, `#if` with C's operators in 64-bit arithmetic, `#ifdef`,
  `#ifndef`, `#elif`, `#else`, `#undef`, `#error`, `#pragma`, and
  `__FILE__`, `__LINE__`, `__func__`. `#line` is read and ignored.

## OPTIONS

- **--target=***NAME*: build for NAME, `trivm` or `riscv64`.
- **-I** *DIR*, **-I***DIR*: search DIR for include files, after the
  including file's directory and before /usr/include. Up to 31 include
  directories may be specified.
- **-D** *NAME*[=*VALUE*], **-D***NAME*[=*VALUE*]: define NAME as if by
  `#define NAME VALUE` before the file (VALUE may be a string, a
  negative number or an expression); without VALUE, as 1.
- **-o** *FILE*: write the assembly to FILE.

## PRAGMAS

Two pragmas let code written for 8-bit bytes and 32-bit ints run on
trivm unchanged; each holds from its line to the end of the file. The
ports of zlib, bzip2 and sqlite use them. Other pragmas are ignored.

- `#pragma trc byte_char`: `unsigned char` is a byte, 0..255, and wraps
  modulo 2^8.
- `#pragma trc int32`: converting an unsigned 32-bit value to a signed
  `int` wraps it into −2^31..2^31−1, as with a 32-bit `int`.

## BUILTINS

On trivm the machine's ternary operations are one instruction each:

| builtin | gives |
|---|---|
| `__tmin(a, b)` | the tritwise minimum (ternary AND) |
| `__tmax(a, b)` | the tritwise maximum (ternary OR) |
| `__tmul(a, b)` | the tritwise product |
| `__tsum(x)` | the sum of x's 27 trits |
| `__tdot(a, b)` | the sum of the products of the 27 trit pairs |
| `__tshl(x, n)` | x shifted by n trits; n < 0 shifts right, rounding |
| `__text(x, pos, len)` | the trits pos..pos+len−1 of x, as a balanced number |
| `__tins(x, v, pos, len)` | x with those trits replaced by the low len trits of v |

`pos` and `len` must be constants, with pos + len at most 27.

On riscv64 `__builtin_va_first()` is the address of a variadic
function's first unnamed argument; `<stdarg.h>`'s `va_start` uses it
(the address of the last named parameter is no guide when it is a
struct of more than 16 bytes, passed by address and copied into the
frame).
Portable code uses `<tern.h>`'s `t_min`, `t_max`, `t_mul`, `t_sum`,
`t_dot`, `t_shl`, `t_ext` and `t_ins`: the builtins on trivm, plain C
elsewhere.

## EXIT STATUS

0 when the file compiled; 1 when there were errors or the output
could not be written; 2 for a wrong command line or an unknown target.

## ENVIRONMENT

- **TRC_NOPEEP**: when set, the peephole pass is skipped and every
  function is written as the code generator made it, to tell a fault in
  the pass from one in the code generator.
- **TRC_OLDBE**: when set, riscv64 code comes from the text back end
  instead of the SSA middle end (docs/TOOLCHAIN-RV64.md).
- **TRC_NOSSA**, **TRC_IROFF**=*letters*, **TRC_IRDUMP**: the middle
  end without its SSA passes, without single ones (c copies, k
  constants, g GVN, l loads, m code motion, d dead code), or with its
  IR printed after each stage, to find a fault in one.
- **TRC_NOALLOC**: when set, the text back end's register allocation by
  liveness is skipped and variables keep the homes the code generator
  gave them.

## FILES

- `/usr/include`: the headers, searched last.
- `/usr/share/doc/reference/TOOLCHAIN.md`,
  `/usr/share/doc/reference/TOOLCHAIN-RV64.md`: the full description
  of the language, the calling conventions and the code trc makes.

## EXAMPLES

    trc -o hello.tas hello.c && tas -o hello.o hello.tas
    trc -DNDEBUG -I ../include prog.c > prog.tas
    trc --target=riscv64 -o x.tas x.c

## STANDARDS

trc compiles most of C11's language without its optional parts. Left
out: `_Generic`, `_Static_assert`, `_Alignas`, `_Atomic`,
`_Thread_local`, complex numbers, wide characters, hexadecimal float
literals and variable-length arrays; `__STDC__`, `__STDC_VERSION__`,
`__DATE__` and `__TIME__` are not defined. Integer conversions follow
C11's rules with the sizes above. On trivm the sizes are not those of
any binary C: `CHAR_BIT` is 9 though a tryte holds 3^9 values, `int`
holds 27 trits, and floating point is ternary; programs that assume 8-bit bytes
need the pragmas or changes. On riscv64 trc follows the psABI except
that `long double` is `double`. There are no options for
optimization, warnings or debugging information.

## SEE ALSO

cc(1), tas(1), tld(1), tdb(1), tern(3), ternary(7)
