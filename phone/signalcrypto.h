/* signalcrypto.h
 * ChaCha20 and ChaCha20-Poly1305 (RFC 8439) in plain C89 for the Signal link.
 * Same code builds for the 9500 (EPOC GCC) and on the PC for the test vectors.
 */

#ifndef SIGNALCRYPTO_H
#define SIGNALCRYPTO_H

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned char sc_u8;
typedef unsigned int sc_u32;

/* One 64-byte ChaCha20 keystream block. */
void sc_chacha20_block(const sc_u8 key[32], sc_u32 counter,
                       const sc_u8 nonce[12], sc_u8 out[64]);

/* Encrypts len bytes from in to out (may be the same buffer) and writes the tag. */
void sc_aead_seal(const sc_u8 key[32], const sc_u8 nonce[12],
                  const sc_u8 *aad, unsigned aadlen,
                  const sc_u8 *in, unsigned len, sc_u8 *out, sc_u8 tag[16]);

/* Checks the tag, then decrypts. Returns 0 on success, -1 if the tag is wrong
 * (out is left untouched then). */
int sc_aead_open(const sc_u8 key[32], const sc_u8 nonce[12],
                 const sc_u8 *aad, unsigned aadlen,
                 const sc_u8 *in, unsigned len, const sc_u8 tag[16], sc_u8 *out);

#ifdef __cplusplus
}
#endif

#endif
