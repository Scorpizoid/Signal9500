/* crypto_test.c - RFC 8439 vectors for signalcrypto.c, plus a cross-check file.
 * Build on the PC: gcc -std=c89 -Wall -I../phone crypto_test.c ../phone/signalcrypto.c
 * Usage: crypto_test            run the RFC vectors
 *        crypto_test <out.bin>  also write sealed test frames for crypto_test.py
 */

#include <stdio.h>
#include <string.h>
#include "signalcrypto.h"

static int fails = 0;

static void hex(const char *s, sc_u8 *out)
{
    unsigned v;
    while (*s)
        {
        if (*s == ' ' || *s == ':') { s++; continue; }
        sscanf(s, "%2x", &v);
        *out++ = (sc_u8)v;
        s += 2;
        }
}

static void check(const char *name, const sc_u8 *got, const char *wanthex, unsigned n)
{
    sc_u8 want[128];
    hex(wanthex, want);
    if (memcmp(got, want, n) != 0)
        {
        fails++;
        printf("FAIL %s\n", name);
        }
    else
        printf("ok   %s\n", name);
}

int main(int argc, char **argv)
{
    sc_u8 key[32], nonce[12], block[64], aad[12], tag[16], ct[200], pt[200];
    const char *sun = "Ladies and Gentlemen of the class of '99: If I could offer you "
                      "only one tip for the future, sunscreen would be it.";
    unsigned len = (unsigned)strlen(sun), i;

    /* 2.3.2 block function */
    for (i = 0; i < 32; i++) key[i] = (sc_u8)i;
    hex("000000090000004a00000000", nonce);
    sc_chacha20_block(key, 1, nonce, block);
    check("chacha20 block", block, "10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e", 32);

    /* 2.8.2 AEAD */
    for (i = 0; i < 32; i++) key[i] = (sc_u8)(0x80 + i);
    hex("070000004041424344454647", nonce);
    hex("50515253c0c1c2c3c4c5c6c7", aad);
    sc_aead_seal(key, nonce, aad, 12, (const sc_u8 *)sun, len, ct, tag);
    check("aead ciphertext", ct, "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6", 32);
    check("aead tag", tag, "1ae10b594f09e26a7e902ecbd0600691", 16);
    if (sc_aead_open(key, nonce, aad, 12, ct, len, tag, pt) != 0 || memcmp(pt, sun, len) != 0)
        { fails++; printf("FAIL aead open\n"); }
    else
        printf("ok   aead open\n");
    ct[5] ^= 1;
    if (sc_aead_open(key, nonce, aad, 12, ct, len, tag, pt) == 0)
        { fails++; printf("FAIL aead rejects tampering\n"); }
    else
        printf("ok   aead rejects tampering\n");

    /* Frames of every length 0..80 for the Python side to open */
    if (argc > 1)
        {
        FILE *f = fopen(argv[1], "wb");
        for (i = 0; i < 32; i++) key[i] = (sc_u8)(i * 7 + 3);
        for (i = 0; i < 200; i++) pt[i] = (sc_u8)(i * 13 + 1);
        for (len = 0; len <= 80; len++)
            {
            memset(nonce, 0, 12);
            nonce[11] = (sc_u8)len;
            sc_aead_seal(key, nonce, 0, 0, pt, len, ct, tag);
            fwrite(ct, 1, len, f);
            fwrite(tag, 1, 16, f);
            }
        fclose(f);
        }

    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
