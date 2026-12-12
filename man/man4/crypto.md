# CRYPTO(4)

## NAME

crypto - a machine's crypto engine

## SYNOPSIS

    #include <sys/crypto.h>

    /dev/crypto      (major 19; the VisionFive 2 only)

## DESCRIPTION

`/dev/crypto` does AES and SHA-2 in the JH7110's crypto engine, which
its own DMA controller (a PL080) feeds: AES in ECB, CBC, CTR and GCM
with 128-, 192- and 256-bit keys, some 50 MB/s from a program against
some 5 MB/s for AES-GCM in software on the same board; SHA-224, 256,
384 and 512 at some 53 MB/s (SHA-256 in software: 9.4). Every user may use it,
in a jail too. Where there is no engine the node is not there, and
programs do the work themselves: the TLS port (wget(1), Tryton's
`ssl`) uses it when it opens and offers AES-128-GCM first then.

One call is one whole operation:

    struct crypto_aes {
        long op, mode, keylen, key, iv, aad, aadlen, src, dst, len, tag, verified;
    };

- `op`: `CRYPTO_ENCRYPT` or `CRYPTO_DECRYPT`; `mode`: `CRYPTO_ECB`,
  `CRYPTO_CBC`, `CRYPTO_CTR` or `CRYPTO_GCM`; `keylen` 16, 24 or 32
  bytes at `key`.
- `iv`: CBC and CTR 16 bytes in, and out the ones that go on with
  the stream (the last ciphertext block, the next counter); GCM the
  12-byte nonce; ECB none.
- `src`, `dst`, `len`: up to `CRYPTO_MAX` (65536) bytes, which may be
  the same buffer. ECB and CBC take whole 16-byte blocks. CTR and GCM
  any length; a CTR stream that ends inside a block goes on at the
  next block.
- GCM: `aad`, `aadlen` the additional data (`CRYPTO_AAD_MAX`, 4096
  bytes, at most) and `tag` 16 bytes, written when encrypting and read
  when decrypting. Decrypting sets `verified` to 1 when the tag
  matched; when it did not, `verified` is 0 and `dst` is not written.

A hash goes in steps on one open file:

    struct crypto_hash { long op, alg, data, len, out, outlen; };

`CRYPTO_HASH` with `op` `CRYPTO_HASH_INIT` and `alg` `CRYPTO_SHA224`,
`CRYPTO_SHA256`, `CRYPTO_SHA384` or `CRYPTO_SHA512`; then
`CRYPTO_HASH_UPDATE` with `data` and `len` (up to `CRYPTO_MAX` bytes a
call, as many calls as needed); then `CRYPTO_HASH_FINAL`, which writes
the digest to `out` and its length to `outlen`. The engine holds one
hash at a time, for the file that started it until its FINAL or its
close: INIT on another file gets EBUSY while that hash is in use, and
takes the engine over from one idle for a second (whose next step then
gets EIO). A program that gets EBUSY or EIO hashes on its own.

The key, the data and the engine's state are cleared after each call;
calls from all programs take turns. A self-test (a GCM vector of NIST
SP 800-38D) runs at the first use and after any failure; an engine
that fails it is left alone and the node goes away.

## ERRORS

- `EINVAL`: a bad `op`, `mode`, `keylen` or length.
- `EFAULT`: an address that is not the caller's.
- `EIO`: the engine failed this call (it was cleared and tested again),
  or a hash step after the hash was taken over.
- `EBUSY`: another file's hash holds the engine (`CRYPTO_HASH_INIT`).
- `ENXIO`: the engine failed its self-test.

## SEE ALSO

random(4), wget(1)
