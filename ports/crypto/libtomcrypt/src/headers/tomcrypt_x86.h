/* tomcrypt_x86.h - trinix: the x86-64 instructions behind the
 * CPUID probe. The assembly lives in libc (os/lib/arch/x86_64/:
 * aesni.tas, sha256ni.tas) and is linked only when referenced;
 * every caller tests cpuid_features() first and keeps the C code
 * as the fallback, so the same binary runs on a baseline CPU.
 * Nothing here is defined off x86-64. */
#ifndef TOMCRYPT_X86_H_
#define TOMCRYPT_X86_H_

#include <cpuid.h>

/* AES (aes.c): rk is nr + 1 round keys of 16 bytes in key order;
 * the decrypt schedule aesni_imc makes from them */
void aesni_encrypt(const unsigned char *pt, unsigned char *ct, const unsigned char *rk, long nr);
void aesni_decrypt(const unsigned char *ct, unsigned char *pt, const unsigned char *drk, long nr);
void aesni_imc(const unsigned char *rk, long nr, unsigned char *drk);

/* SHA-256 (sha2/sha256.c): one 64-byte block into the 8-word state */
void sha256ni_block(unsigned *state, const unsigned char *p);

#endif
