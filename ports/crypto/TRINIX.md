# crypto on trinix

The cryptography dropbear (an SSH server and client) needs, ported ahead
of dropbear itself: the libtomcrypt 1.18.2 and libtommath 1.2.0 that
dropbear bundles, configured as a default dropbear build, plus
dropbear's own curve25519.c (TweetNaCl's X25519 and Ed25519),
dh_groups.c and ltc_prng.c. From dropbear-2026.94.tar.bz2,
sha256 e098034a843699200c8c977a991fff73159735bf795d5f72ef672c41a6b1ae81,
the value listed in SHA256SUM.asc in
https://matt.ucc.asn.au/dropbear/releases/ (the PGP signature of that
file was not checked). Licenses: libtomcrypt/LICENSE (public domain or
WTFPL), libtommath/LICENSE (Unlicense), dropbear/LICENSE (MIT-style;
curve25519.c is public domain TweetNaCl).

The build makes `libport.a` (the dropbear port will link it) and
`cryptotest`, which checks the algorithms against published vectors and
the host (tests/os/crypto.sh) and measures them.

## Layout and build

- `libtomcrypt/src/...` and `libtommath/` keep upstream's paths; only
  the files a default dropbear build compiles are here (found by
  compiling every file with dropbear's options on the host and keeping
  those that define something), less self tests and file helpers, plus
  sha1.c, the ChaCha20 PRNG and rng_get_bytes.
- `dropbear/`: default_options.h, sysoptions.h and options.h from
  dropbear; default_options_guard.h made from default_options.h by
  dropbear's ifndef_wrapper.sh; config.h and localoptions.h for trinix,
  shared with the dropbear port (ports/dropbear/TRINIX.md says what they
  turn off). genrandom.c is trinix's (Randomness, below).
- Makefile.trinix adds the three header directories to trc's -I for
  this port only (a pattern-specific `TRC +=`), compiles libtomcrypt's
  sources with -DLTC_SOURCE as dropbear's makefile does, and makes every
  object depend on libtomcrypt's headers (PORTHDRS reaches only two
  levels down).

Built: SHA-1, SHA-256, SHA-384, SHA-512, HMAC, AES (128/256, CTR),
ChaCha20 and Poly1305 (dropbear builds chacha20-poly1305@openssh.com
from them), the libtommath bignums for RSA (dropbear's rsa.c) and
diffie-hellman group 14, ECC on P-256/384/521 (ECDH, and the ECDSA of
dropbear's ecdsa.c), X25519 and Ed25519 (curve25519.c), base64, and a
ChaCha20 PRNG. Not yet: sntrup761 and mlkem768 (dropbear's
post-quantum hybrid key exchanges, its own code outside libtomcrypt).

## Changes, all marked

`__trivm__` marks the ternary machine's code paths. `__trinix__` marks
what any trinix build of this port wants: the port is built standalone,
without the rest of dropbear (libc's allocator instead of dbmalloc, the
ChaCha20 PRNG and SHA-1 in tomcrypt_dropbear.h, curve25519.c and
ltc_prng.c without dropbear's includes, zeromem without m_burn).
`__TRC__` marks trc's limits (no anonymous unions in tomcrypt_prng.h;
the MP_HAS stubs in tommath_private.h).

Upstream code stays in the `#else`.

- tomcrypt.h, tommath.h: `#pragma trc byte_char`, so unsigned char is a
  byte (0..255) and wraps as libtomcrypt expects.
- tomcrypt_cfg.h: no byte order (LTC_NO_ASM): a word is three trytes.
- tomcrypt_custom.h, tommath_class.h, zeromem.c: libc's allocator and
  memset instead of dropbear's dbmalloc/dbhelpers.
- tomcrypt_prng.h: trc has no anonymous unions; prng_state holds the one
  PRNG built as a plain member.
- tomcrypt_dropbear.h: also SHA-1 (dropbear compiles it only for the
  SHA-1 algorithms its defaults leave off), the ChaCha20 PRNG,
  rng_get_bytes over /dev/urandom.
- options.h is upstream's. Until trc's `#if` expanded macros inside
  macros it restated the options sysoptions.h derives as numbers; to
  check that trc and a C preprocessor agree after a change, compile a
  file of `#if DROPBEAR_X` lines with both (the dropbear port did, 75
  options on in both).
- tomcrypt_hash.h: a hash's process function takes each input tryte
  modulo 256 (dropbear hashes the raw memory of words), since the
  trit-based compress functions index tables by byte.
- sha512.c, sha384.c: trc reads no integer literal of 2^63 and above;
  the constants are 32-bit halves.
- tommath_private.h: trc keeps the calls behind a false `MP_HAS()` (a
  `sizeof` of a string), so the Toom-Cook functions dropbear leaves
  out are macros for MP_VAL. (Karatsuba's are in the tree now, "Speed"
  below: bn_s_mp_karatsuba_mul.c and _sqr.c, unmodified from the same
  verified tarball, kept by tommath_class.h under `__trinix__`.)
- bn_mp_from_ubin.c, bn_mp_to_ubin.c (under `__trinix__`): one-pass
  packing between bytes and digits in place of upstream's quadratic
  shift-per-byte (6.5M instructions for one 2048-bit read before, 43k
  after; "Speed" below says where that sits in an RSA verify).
- rng_get_bytes.c: /dev/urandom gives trytes (-9841..9841), each folded
  to a byte.
- tomcrypt_hash.h: a hash's bit count is a machine word (to 2^41 bits)
  instead of a 64-bit integer; SHA-512's state is 32-bit halves.

The rest are the speed changes below.

## libtommath: 16-bit digits in signed words

`mp_digit` and `mp_word` are both `long`, one 27-trit word (|x| <
3.8e12, a bit under 2^41.8, and C's bit operators see a 41-bit two's
complement window), and a digit is 16 bits (`MP_DIGIT_BIT` 16):

- trc's `unsigned int` wraps modulo 2^32 after every operation and
  multiplies through a helper (rt.c `__umul32`), and `long long` is two
  words of software (rt64.c: a shift takes a loop step per bit, a
  division or remainder thousands of instructions), so upstream's 28-bit
  digits with a 64-bit `mp_word`
  would make every digit product a helper call. A signed word makes it
  one MUL.
- A product of two 16-bit digits is below 2^32, so a comba column of up
  to 512 products still fits the 41-bit window (`MP_MAXFAST` 512).
  That covers moduli up to 8192 bits in the fast comba and Montgomery
  code (`MP_WARRAY` 1024 columns); larger ones take upstream's slower
  paths, which stay correct.
- Wider digits do not pay: with 20-bit digits a product is 2^40 and a
  column cannot hold even four, so every product would carry at once.
  17 bits would allow comba only up to 221 digits (3757 bits), not for
  4096-bit RSA, to save about 12% of the products.
- Digits are signed: a subtraction's borrow is the sign of the
  difference (s_mp_sub, mp_sub_d), and montgomery_setup reduces modulo
  2^16 between its steps. `long` mixed with an unsigned constant
  (`2u - b*x`) is unsigned 32-bit arithmetic in trc; the hot code avoids
  such constants.

The comba multiply, comba square and Montgomery reduction take their
inner loop four products a round through register locals
(MP_TRIVM_DOT): trc loads and multiplies a pair in six instructions
that way, fourteen through upstream's `*tmpx++ * *tmpy--`. The
reduction is written in product-scanning form, so a column is summed
in one register and nothing is stored per product. mp_div_2, mp_mul_2
and the exponent window use + where upstream ORs bits that cannot
overlap (C's | is a helper call).

## curve25519.c: field elements in words

GF(2^255-19) keeps TweetNaCl's 16 limbs of 16 bits, but as `long`
instead of `long long` (curve25519_trivm.h). Limbs are signed and
carried by truncating division, so after a product each is below
2^16 + 2^12 in magnitude, a sum of two below 2^17.1, a sum of three
(ed25519's `A(d, d, d)` and friends) below 2^17.6, and F in the
doubling below 2^18.1. The largest product is below 2^35.7, so a column
of 16 stays below 2^39.7, inside a word's 41.8 bits. Folding 2^256 = 38 onto the low
columns would multiply a column by 38 and pass 2^41.8, so M() works by
product scanning and makes the high columns 16..30 first, carrying them
as it goes; 38 times a carried limb is small. Squaring computes each
cross product once. The ladder's multiply by 121665 is one product per
limb, and the conditional swaps are arithmetic (`b * (q - p)`) instead
of masks. Ed25519's ladder doubles with dbl-2008-hwcd (four squarings,
four products) where TweetNaCl adds the point to itself (nine
products). The scalar arithmetic modulo L (modL) is upstream's with
`long` for `i64`.

## Bits as trits

C's `& | ^` and shifts by a variable call rt.c, some fifty instructions
an operator. Like the gzip and bzip2 CRCs, the hashes and ciphers keep
the bits of a word as trits (tomcrypt_trivm.h): bit 0 is the trit +1
and bit 1 the trit -1, sixteen bits to a machine word, so a 32-bit word
is two words (lo = bits 0..15, hi = 16..31). Then

    a ^ b = TMUL    a & b = TMAX    a | b = TMIN    ~a = -a

and a rotation by r < 16 is, for each half, a trit shift and a TINS of
the other half's low trits; by 16 + r it swaps the halves first.
Additions need the binary value. For a trit vector t let
L(t) = sum t_i 2^i; then the word is (2^32 - 1 - L(t)) / 2, and L is
linear in the trits: for two words x and y the trits u_i = (x_i + y_i) / 2
(one TMUL, TMAX with 0, TMUL) give x + y = 2^32 - 1 - L(u), so two words
are added with one conversion. L is read from a table eight trits at a
time (`ltc_trivm_l8`, 6561 entries); the other way, a 16-bit value is
one entry of `ltc_trivm_t16` (65536 words). The tables are made on first
use, about half a million instructions.

- SHA-256: a, b, c and e, f, g are only combined bitwise and are kept as
  trits, d and h binary; Sigma1(e) + Ch(e,f,g) and Sigma0(a) + Maj(a,b,c)
  each take one conversion, and the new a and e are made binary, then
  trits. The schedule likewise. SHA-1 the same way, with the rol30 forms
  kept beside each word.
- SHA-512 (Ed25519, ECDSA P-521, SHA-384 for P-384): a 64-bit word is
  four 16-trit words, a rotation by 16k + m renames the words by k and
  shifts by m; the binary side is two 32-bit halves. The round code was
  written out by a small script (each rotation picks its words by
  number); the C is what to read and edit.
- AES: XOR and table reads only, so the state stays in trits from the
  first round key to the last. A byte of the state is an 8-trit field,
  and TEXT of it indexes the T-tables directly (as trits, 256 used
  entries of 6561); the round keys are converted at key setup. The last
  round reads the S-box eight trits to eight trits and makes the bytes;
  in CTR mode it XORs the plaintext on trits on the way.
- ChaCha20: additions want binary and XORs trits, so every state word is
  kept both ways and each step converts the word it has just made (two
  table reads after an addition, four after an XOR). A rotation by 16 is
  a swap of the halves. The keystream comes out as 8-trit fields and
  XORs the input on trits.
- Poly1305: ten 13-bit limbs in words (13 divides 130, so 2^130 = 5
  folds one column onto another); a column of the product is ten
  products of 2^14 by 5 * 2^13, under 2^33. Upstream's 26-bit limbs
  need 64-bit products, and under trc its version failed the RFC 8439
  vectors: trc converts an unsigned long long above the word's range
  wrongly to 32 bits (`(ulong32)d0` with d0 near 2^53 is not the low 32
  bits of d0), which dropbear's own code will meet too.

On x86-64 the CPU's own instructions do the work where it has them,
behind libc's <cpuid.h> probe (the assembly is in os/lib/arch/x86_64,
tomcrypt_x86.h): SHA-256's block on SHA256RNDS2/SHA256MSG1/MSG2
(SHA-NI and SSSE3), AES on the AESENC/AESDEC rounds with the
schedule also kept as round-key bytes in the key struct (AES-NI),
and libtommath at 60-bit digits on MUL's 128-bit product and ADC on
every x86-64 - trc has no 128-bit type for upstream's double digit,
so it travels as a (hi, lo) pair through the helpers of
tommath_x86.h, under MP_TRINIX_X86 in every file that computes with
mp_word. The C code is the fallback on a bare qemu64 and the only
code on the other machines. cryptotest kat passes in an x86-64
guest on -cpu max and qemu64 alike, with the same binaries.

The results are the same as upstream's: cryptotest checks the published
vectors, and tests/os/crypto.sh fresh random inputs against the host.

## Randomness

genrandom() (dropbear/genrandom.c, which dropbear replaces with its own
dbrandom.c) is libtomcrypt's ChaCha20 PRNG, seeded with 32 bytes from
/dev/urandom (rng_get_bytes) plus the time, the process id and the
machine's instruction counter, reseeded every 64 KB. libtommath's
mp_rand can use it (`mp_rand_source(trinix_mp_rand_source)`).

trinix's /dev/random and /dev/urandom are a ChaCha20 generator in the
kernel (os/kernel/random.c) that mixes 256 bits from the host's
getentropy() (the emulator's ENTROPY register, docs/ISA.md) into its
key on every read.

## Testing

`cryptotest kat` (part of tests/os/crypto.sh): FIPS 180-4 examples for
SHA-1/256/384/512, RFC 4231 HMAC-SHA-256/512 cases 1, 2, 3, 6, 7 and RFC
2202 HMAC-SHA-1, FIPS 197 C.1 and C.3, SP 800-38A F.5.1 and F.5.5
(AES-CTR, also fed in uneven pieces), RFC 8439 2.3.2, 2.4.2, 2.5.2,
2.6.2, 2.8.2, A.1 and the Poly1305 edge cases of A.3 #4-#11 (ChaCha20,
Poly1305, the AEAD), RFC 7748 5.2 (also one iteration of the iterated
test; `cryptotest x25519iter 1000` gives the RFC's value too, in about 7
billion instructions) and 6.1 (X25519), RFC 8032 7.1 tests 1-3 (Ed25519
sign, verify, a damaged signature), RFC 5903 8.1 (ECDH P-256), a prime
and the group 14 modulus for the bignums, ECDSA sign/verify on P-256,
and the PRNG.

`cryptotest hw [N]` checks crypto(4), where the machine has an engine
(the VisionFive 2), against this port's AES: the GCM vector, then N
random operations (ECB, CBC, CTR, GCM; 128, 192 and 256-bit keys;
lengths from 1 byte to 64 KB, AAD up to 40 bytes), each decrypted back
and, for GCM, refused with a changed tag; `cryptotest hwbench MODE KB`
times it. On the board (2026-12-11) 300 random operations agreed and
AES-128-GCM ran at 50 MB/s in 16 KB calls.

tests/os/crypto.sh then makes random inputs on the host and compares:
hashes of lengths around the block boundaries and HMAC with keys up to
131 bytes (python3), AES-128/256-CTR with an IV that carries across
counter words, and ChaCha20 over 3 KB in both the RFC 8439 form and the
8-byte-nonce form SSH uses (openssl enc), Poly1305 and bignum
mul/sqr/div/add/sub/exptmod/mulmod/invmod with all-ones and zero-digit
patterns, 510 and 511 all-ones digits at the comba limits, both
Montgomery paths, and primes found as dropbear's genrsa.c finds them
(python3), group 14 key agreement (python3 pow), a fresh RSA-2048 key:
dropbear's blinded PKCS#1 v1.5 signature must equal openssl's byte for
byte and openssl's must verify, X25519 and Ed25519 (openssl: nine
deterministic signatures, verification both ways, and the public key of a
trinix-made key), ECDH and ECDSA on P-256/384/521 (openssl verifies
trinix's signatures and the other way). It needs python3 and openssl;
with macOS's LibreSSL 3.3 (`OPENSSL=/usr/bin/openssl`) the ChaCha20,
X25519 and Ed25519 host checks are skipped and said so, the vectors
still run.

## Speed

`cryptotest bench ALG N` reads the machine's user-mode instruction
counter (/proc/cpuinfo) around N units of work. Instructions, before
(the straight port, commit f51a45b) and after:

| per MB | before | after | |
|---|---:|---:|---:|
| SHA-1 | 3.99G | 325M | 12x |
| SHA-256 | 6.75G | 447M | 15x |
| SHA-512 | 61.71G | 620M | 99x |
| HMAC-SHA-256, 1 KB packets | 8.30G | 648M | 13x |
| AES-128-CTR | 5.19G | 257M | 20x |
| AES-256-CTR | 6.83G | 339M | 20x |
| ChaCha20 | 4.06G | 525M | 7.7x |
| Poly1305 | 1.84G | 79M | 23x |

| one operation | before | after | |
|---|---:|---:|---:|
| X25519 scalar multiplication | 1272.9M | 6.9M | 184x |
| Ed25519 signature | 2203.6M | 13.4M | 165x |
| Ed25519 verification | 4359.6M | 25.0M | 174x |
| RSA-2048 signature (blinded, no CRT) | 1683.1M | 634.1M | 2.7x |
| RSA-2048 verification | 30.7M | 21.4M | 1.4x |
| DH group 14, 2048-bit exponent | 1487.5M | 562.4M | 2.6x |
| ECDH P-256 | 231.5M | 141.6M | 1.6x |
| ECDSA P-256 signature | 235.3M | 142.9M | 1.6x |
| ECDSA P-256 verification | 80.2M | 50.0M | 1.6x |
| ECDH P-384 | | 349M | |
| ECDH P-521 | | 735M | |

The hashes and ciphers also make their tables once a process, about
half a million instructions (not in the figures). The emulator runs
about 150 million instructions a second on the machine this was
measured on, so an SSH key exchange with curve25519 and an ed25519 host
key takes some 30 million instructions of cryptography (a fifth of a
second), an RSA-2048 host key signature four seconds, and a megabyte of
chacha20-poly1305 or aes128-ctr with hmac-sha2-256 600 to 700 million.

The bignum code (RSA, DH, the NIST curves) gains least: its inner loop
was already native multiplication, and trc spends six instructions on
each digit product (two loads, each through r1 and a MOV, the MUL and
the add). Since then (cryptotest bench, user instructions, trivm):
dropbear's RSA signs by CRT (ports/dropbear/TRINIX.md) - one RSA-2048
signature 468M to about 190M, RSA-4096 about 4900M to 1000M; and
mp_from_ubin/mp_to_ubin are one pass, which took a full RSA-2048
verify (cryptotest's, conversion included) from 17.7M to 6.4M, most
of the old figure being byte conversion, not the s^e. Karatsuba
(tommath_cutoffs.h, 200 digits from a bench sweep on all three
machines) leaves every size up to 2048 bits on trivm (4096 on the
binary machines) to the comba, as before, and wins above that
(4096-bit exptmod 4.81G to 3.50G on trivm); at upstream's cutoff of
80 digits it lost everywhere these sizes, its allocations and adds
costing more than the digit products they save. In all the code here, every
operation goes through r1 and then a MOV to its register, and a store
to a computed address takes four or five instructions: a peephole in trc
that writes the destination register directly would remove about a
quarter of the instructions of these loops (24% of the ChaCha20 block,
27% of the field multiplication, 33% of an AES round, counted in the
generated code).
