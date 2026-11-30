/* signalcrypto.c
 * ChaCha20 and ChaCha20-Poly1305 (RFC 8439). Poly1305 follows poly1305-donna-32
 * (26-bit limbs, 32x32->64 multiplies).
 */

#include "signalcrypto.h"

#ifdef _MSC_VER
typedef unsigned __int64 sc_u64;        /* WINS builds use MSVC6 */
#else
typedef unsigned long long sc_u64;
#endif

static sc_u32 ld32(const sc_u8 *p)
{
    return (sc_u32)p[0] | ((sc_u32)p[1] << 8) | ((sc_u32)p[2] << 16) | ((sc_u32)p[3] << 24);
}

static void st32(sc_u8 *p, sc_u32 v)
{
    p[0] = (sc_u8)v; p[1] = (sc_u8)(v >> 8); p[2] = (sc_u8)(v >> 16); p[3] = (sc_u8)(v >> 24);
}

#define ROTL(v, n) (((v) << (n)) | ((v) >> (32 - (n))))
#define QR(a, b, c, d) \
    a += b; d ^= a; d = ROTL(d, 16); \
    c += d; b ^= c; b = ROTL(b, 12); \
    a += b; d ^= a; d = ROTL(d, 8);  \
    c += d; b ^= c; b = ROTL(b, 7);

void sc_chacha20_block(const sc_u8 key[32], sc_u32 counter,
                       const sc_u8 nonce[12], sc_u8 out[64])
{
    sc_u32 s[16], x[16];
    int i;
    s[0] = 0x61707865; s[1] = 0x3320646e; s[2] = 0x79622d32; s[3] = 0x6b206574;
    for (i = 0; i < 8; i++)
        s[4 + i] = ld32(key + 4 * i);
    s[12] = counter;
    s[13] = ld32(nonce); s[14] = ld32(nonce + 4); s[15] = ld32(nonce + 8);
    for (i = 0; i < 16; i++)
        x[i] = s[i];
    for (i = 0; i < 10; i++)
        {
        QR(x[0], x[4], x[8],  x[12])
        QR(x[1], x[5], x[9],  x[13])
        QR(x[2], x[6], x[10], x[14])
        QR(x[3], x[7], x[11], x[15])
        QR(x[0], x[5], x[10], x[15])
        QR(x[1], x[6], x[11], x[12])
        QR(x[2], x[7], x[8],  x[13])
        QR(x[3], x[4], x[9],  x[14])
        }
    for (i = 0; i < 16; i++)
        st32(out + 4 * i, x[i] + s[i]);
}

/* XORs len bytes with the keystream, starting from block counter 1. */
static void chacha20_xor(const sc_u8 key[32], const sc_u8 nonce[12],
                         const sc_u8 *in, unsigned len, sc_u8 *out)
{
    sc_u8 ks[64];
    sc_u32 counter = 1;
    unsigned i, n;
    while (len > 0)
        {
        sc_chacha20_block(key, counter++, nonce, ks);
        n = len < 64 ? len : 64;
        for (i = 0; i < n; i++)
            out[i] = in[i] ^ ks[i];
        in += n; out += n; len -= n;
        }
}

/* ---- Poly1305 -------------------------------------------------------- */

typedef struct
{
    sc_u32 r[5], h[5], pad[4];
} poly1305;

static void poly_init(poly1305 *st, const sc_u8 key[32])
{
    st->r[0] = (ld32(key + 0)) & 0x3ffffff;
    st->r[1] = (ld32(key + 3) >> 2) & 0x3ffff03;
    st->r[2] = (ld32(key + 6) >> 4) & 0x3ffc0ff;
    st->r[3] = (ld32(key + 9) >> 6) & 0x3f03fff;
    st->r[4] = (ld32(key + 12) >> 8) & 0x00fffff;
    st->h[0] = st->h[1] = st->h[2] = st->h[3] = st->h[4] = 0;
    st->pad[0] = ld32(key + 16); st->pad[1] = ld32(key + 20);
    st->pad[2] = ld32(key + 24); st->pad[3] = ld32(key + 28);
}

/* One full 16-byte block (AEAD input is always padded to whole blocks). */
static void poly_block(poly1305 *st, const sc_u8 m[16])
{
    const sc_u32 r0 = st->r[0], r1 = st->r[1], r2 = st->r[2], r3 = st->r[3], r4 = st->r[4];
    const sc_u32 s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    sc_u32 h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
    sc_u64 d0, d1, d2, d3, d4;
    sc_u32 c;

    h0 += (ld32(m + 0)) & 0x3ffffff;
    h1 += (ld32(m + 3) >> 2) & 0x3ffffff;
    h2 += (ld32(m + 6) >> 4) & 0x3ffffff;
    h3 += (ld32(m + 9) >> 6) & 0x3ffffff;
    h4 += (ld32(m + 12) >> 8) | (1UL << 24);

    d0 = (sc_u64)h0 * r0 + (sc_u64)h1 * s4 + (sc_u64)h2 * s3 + (sc_u64)h3 * s2 + (sc_u64)h4 * s1;
    d1 = (sc_u64)h0 * r1 + (sc_u64)h1 * r0 + (sc_u64)h2 * s4 + (sc_u64)h3 * s3 + (sc_u64)h4 * s2;
    d2 = (sc_u64)h0 * r2 + (sc_u64)h1 * r1 + (sc_u64)h2 * r0 + (sc_u64)h3 * s4 + (sc_u64)h4 * s3;
    d3 = (sc_u64)h0 * r3 + (sc_u64)h1 * r2 + (sc_u64)h2 * r1 + (sc_u64)h3 * r0 + (sc_u64)h4 * s4;
    d4 = (sc_u64)h0 * r4 + (sc_u64)h1 * r3 + (sc_u64)h2 * r2 + (sc_u64)h3 * r1 + (sc_u64)h4 * r0;

    c = (sc_u32)(d0 >> 26); h0 = (sc_u32)d0 & 0x3ffffff;
    d1 += c; c = (sc_u32)(d1 >> 26); h1 = (sc_u32)d1 & 0x3ffffff;
    d2 += c; c = (sc_u32)(d2 >> 26); h2 = (sc_u32)d2 & 0x3ffffff;
    d3 += c; c = (sc_u32)(d3 >> 26); h3 = (sc_u32)d3 & 0x3ffffff;
    d4 += c; c = (sc_u32)(d4 >> 26); h4 = (sc_u32)d4 & 0x3ffffff;
    h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
    h1 += c;

    st->h[0] = h0; st->h[1] = h1; st->h[2] = h2; st->h[3] = h3; st->h[4] = h4;
}

/* Feeds data padded with zeros to a multiple of 16 bytes. */
static void poly_padded(poly1305 *st, const sc_u8 *m, unsigned len)
{
    sc_u8 buf[16];
    unsigned i;
    while (len >= 16)
        {
        poly_block(st, m);
        m += 16; len -= 16;
        }
    if (len > 0)
        {
        for (i = 0; i < 16; i++)
            buf[i] = i < len ? m[i] : 0;
        poly_block(st, buf);
        }
}

static void poly_finish(poly1305 *st, sc_u8 tag[16])
{
    sc_u32 h0 = st->h[0], h1 = st->h[1], h2 = st->h[2], h3 = st->h[3], h4 = st->h[4];
    sc_u32 g0, g1, g2, g3, g4, c, mask;
    sc_u64 f;

    c = h1 >> 26; h1 &= 0x3ffffff;
    h2 += c; c = h2 >> 26; h2 &= 0x3ffffff;
    h3 += c; c = h3 >> 26; h3 &= 0x3ffffff;
    h4 += c; c = h4 >> 26; h4 &= 0x3ffffff;
    h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
    h1 += c;

    /* g = h - p; pick g if it didn't go negative */
    g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    g4 = h4 + c - (1UL << 26);

    mask = (g4 >> 31) - 1;
    g0 &= mask; g1 &= mask; g2 &= mask; g3 &= mask; g4 &= mask;
    mask = ~mask;
    h0 = (h0 & mask) | g0; h1 = (h1 & mask) | g1; h2 = (h2 & mask) | g2;
    h3 = (h3 & mask) | g3; h4 = (h4 & mask) | g4;

    h0 = h0 | (h1 << 26);
    h1 = (h1 >> 6) | (h2 << 20);
    h2 = (h2 >> 12) | (h3 << 14);
    h3 = (h3 >> 18) | (h4 << 8);

    f = (sc_u64)h0 + st->pad[0];             h0 = (sc_u32)f;
    f = (sc_u64)h1 + st->pad[1] + (f >> 32); h1 = (sc_u32)f;
    f = (sc_u64)h2 + st->pad[2] + (f >> 32); h2 = (sc_u32)f;
    f = (sc_u64)h3 + st->pad[3] + (f >> 32); h3 = (sc_u32)f;

    st32(tag, h0); st32(tag + 4, h1); st32(tag + 8, h2); st32(tag + 12, h3);
}

/* ---- AEAD ------------------------------------------------------------ */

static void aead_tag(const sc_u8 key[32], const sc_u8 nonce[12],
                     const sc_u8 *aad, unsigned aadlen,
                     const sc_u8 *ct, unsigned len, sc_u8 tag[16])
{
    sc_u8 block[64], lens[16];
    poly1305 st;
    sc_chacha20_block(key, 0, nonce, block);
    poly_init(&st, block);
    poly_padded(&st, aad, aadlen);
    poly_padded(&st, ct, len);
    st32(lens, aadlen); st32(lens + 4, 0);
    st32(lens + 8, len); st32(lens + 12, 0);
    poly_block(&st, lens);
    poly_finish(&st, tag);
}

void sc_aead_seal(const sc_u8 key[32], const sc_u8 nonce[12],
                  const sc_u8 *aad, unsigned aadlen,
                  const sc_u8 *in, unsigned len, sc_u8 *out, sc_u8 tag[16])
{
    chacha20_xor(key, nonce, in, len, out);
    aead_tag(key, nonce, aad, aadlen, out, len, tag);
}

int sc_aead_open(const sc_u8 key[32], const sc_u8 nonce[12],
                 const sc_u8 *aad, unsigned aadlen,
                 const sc_u8 *in, unsigned len, const sc_u8 tag[16], sc_u8 *out)
{
    sc_u8 calc[16];
    unsigned i, diff = 0;
    aead_tag(key, nonce, aad, aadlen, in, len, calc);
    for (i = 0; i < 16; i++)
        diff |= calc[i] ^ tag[i];
    if (diff != 0)
        return -1;
    chacha20_xor(key, nonce, in, len, out);
    return 0;
}
