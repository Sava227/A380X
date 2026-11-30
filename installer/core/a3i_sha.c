/* SPDX-License-Identifier: GPL-3.0-or-later
 * SHA-1 (FIPS 180-4, for git blob ids) and SHA-256 (Git LFS object ids).
 */
#include "a3i.h"
#include <stdio.h>
#include <string.h>

#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static unsigned int be32(const unsigned char *p)
{
    return (unsigned int)p[0] << 24 | (unsigned int)p[1] << 16 | (unsigned int)p[2] << 8 | p[3];
}

/* ---- SHA-1 ---- */
static void sha1_block(A3iSha1 *s, const unsigned char *p)
{
    unsigned int w[80], a, b, c, d, e, t;
    int i;
    for (i = 0; i < 16; ++i) w[i] = be32(p + 4 * i);
    for (; i < 80; ++i) w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4];
    for (i = 0; i < 80; ++i) {
        unsigned int f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
        t = ROL(a, 5) + f + e + k + w[i];
        e = d; d = c; c = ROL(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
void a3i_sha1_init(A3iSha1 *s)
{
    static const unsigned int h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    memcpy(s->h, h, sizeof(h));
    s->n = 0; s->used = 0;
}
void a3i_sha1_update(A3iSha1 *s, const void *data, size_t size)
{
    const unsigned char *p = data;
    s->n += size;
    while (size) {
        size_t take = 64 - s->used < size ? 64 - s->used : size;
        memcpy(s->b + s->used, p, take);
        s->used += take; p += take; size -= take;
        if (s->used == 64) { sha1_block(s, s->b); s->used = 0; }
    }
}
void a3i_sha1_hex(A3iSha1 *s, char out[41])
{
    unsigned long long bits = s->n * 8;
    unsigned char pad = 0x80, len[8];
    int i;
    for (i = 0; i < 8; ++i) len[i] = (unsigned char)(bits >> (56 - 8 * i));
    a3i_sha1_update(s, &pad, 1);
    pad = 0;
    while (s->used != 56) a3i_sha1_update(s, &pad, 1);
    a3i_sha1_update(s, len, 8);
    for (i = 0; i < 5; ++i) sprintf(out + 8 * i, "%08x", s->h[i]);
}

/* ---- SHA-256 ---- */
static const unsigned int K256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};
static void sha256_block(A3iSha256 *s, const unsigned char *p)
{
    unsigned int w[64], a, b, c, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; ++i) w[i] = be32(p + 4 * i);
    for (; i < 64; ++i) {
        unsigned int s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        unsigned int s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; ++i) {
        unsigned int S1 = ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25), ch = (e & f) ^ (~e & g);
        unsigned int t1 = h + S1 + ch + K256[i] + w[i];
        unsigned int S0 = ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22), maj = (a & b) ^ (a & c) ^ (b & c);
        unsigned int t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
void a3i_sha256_init(A3iSha256 *s)
{
    static const unsigned int h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    memcpy(s->h, h, sizeof(h));
    s->n = 0; s->used = 0;
}
void a3i_sha256_update(A3iSha256 *s, const void *data, size_t size)
{
    const unsigned char *p = data;
    s->n += size;
    while (size) {
        size_t take = 64 - s->used < size ? 64 - s->used : size;
        memcpy(s->b + s->used, p, take);
        s->used += take; p += take; size -= take;
        if (s->used == 64) { sha256_block(s, s->b); s->used = 0; }
    }
}
void a3i_sha256_hex(A3iSha256 *s, char out[65])
{
    unsigned long long bits = s->n * 8;
    unsigned char pad = 0x80, len[8];
    int i;
    for (i = 0; i < 8; ++i) len[i] = (unsigned char)(bits >> (56 - 8 * i));
    a3i_sha256_update(s, &pad, 1);
    pad = 0;
    while (s->used != 56) a3i_sha256_update(s, &pad, 1);
    a3i_sha256_update(s, len, 8);
    for (i = 0; i < 8; ++i) sprintf(out + 8 * i, "%08x", s->h[i]);
}
