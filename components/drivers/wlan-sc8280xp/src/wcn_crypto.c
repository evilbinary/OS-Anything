/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal self-contained WPA2 crypto primitives for the WCN6855 station.
 */

#include "wcn_crypto.h"

#include <string.h>

/* ---- SHA-1 --------------------------------------------------------------- */

static uint32_t rol32(uint32_t v, unsigned n) {
    return (v << n) | (v >> (32 - n));
}

static uint32_t load_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void store_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void sha1_init(wcn_sha1_ctx *c) {
    c->h[0] = 0x67452301u;
    c->h[1] = 0xefcdab89u;
    c->h[2] = 0x98badcfeu;
    c->h[3] = 0x10325476u;
    c->h[4] = 0xc3d2e1f0u;
    c->total = 0;
    c->buf_len = 0;
}

static void sha1_block(wcn_sha1_ctx *c, const uint8_t block[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) {
        w[i] = load_be32(block + i * 4);
    }
    for (int i = 16; i < 80; i++) {
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    uint32_t a = c->h[0], b = c->h[1], d = c->h[2], e = c->h[3], f = c->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t k, t;
        if (i < 20) {
            t = (b & d) | ((~b) & e);
            k = 0x5a827999u;
        } else if (i < 40) {
            t = b ^ d ^ e;
            k = 0x6ed9eba1u;
        } else if (i < 60) {
            t = (b & d) | (b & e) | (d & e);
            k = 0x8f1bbcdcu;
        } else {
            t = b ^ d ^ e;
            k = 0xca62c1d6u;
        }
        uint32_t temp = rol32(a, 5) + t + f + k + w[i];
        f = e;
        e = d;
        d = rol32(b, 30);
        b = a;
        a = temp;
    }
    c->h[0] += a;
    c->h[1] += b;
    c->h[2] += d;
    c->h[3] += e;
    c->h[4] += f;
}

static void sha1_update(wcn_sha1_ctx *c, const uint8_t *data, unsigned len) {
    c->total += (uint64_t)len * 8u;
    while (len > 0) {
        unsigned room = 64u - c->buf_len;
        unsigned n = len < room ? len : room;
        memcpy(c->buf + c->buf_len, data, n);
        c->buf_len += n;
        data += n;
        len -= n;
        if (c->buf_len == 64u) {
            sha1_block(c, c->buf);
            c->buf_len = 0;
        }
    }
}

static void sha1_final(wcn_sha1_ctx *c, uint8_t out[20]) {
    uint64_t bits = c->total;
    uint8_t pad[64];
    memset(pad, 0, sizeof(pad));
    pad[0] = 0x80;
    unsigned pad_len = (c->buf_len < 56u) ? (56u - c->buf_len)
                                          : (120u - c->buf_len);
    uint8_t lenbuf[8];
    for (int i = 0; i < 8; i++) {
        lenbuf[7 - i] = (uint8_t)(bits >> (8 * i));
    }
    sha1_update(c, pad, pad_len);
    c->total = bits; /* length bytes are fed below without changing count */
    sha1_update(c, lenbuf, 8);
    for (int i = 0; i < 5; i++) {
        store_be32(out + i * 4, c->h[i]);
    }
}

static void hmac_sha1(const uint8_t *key, unsigned key_len, const uint8_t *data,
                      unsigned data_len, uint8_t out[20]) {
    uint8_t kb[64];
    memset(kb, 0, sizeof(kb));
    if (key_len > 64u) {
        wcn_sha1_ctx c;
        sha1_init(&c);
        sha1_update(&c, key, key_len);
        uint8_t digest[20];
        sha1_final(&c, digest);
        memcpy(kb, digest, 20);
    } else if (key_len) {
        memcpy(kb, key, key_len);
    }
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(kb[i] ^ 0x36);
        opad[i] = (uint8_t)(kb[i] ^ 0x5c);
    }
    wcn_sha1_ctx inner, outer;
    sha1_init(&inner);
    sha1_update(&inner, ipad, 64);
    sha1_update(&inner, data, data_len);
    uint8_t digest[20];
    sha1_final(&inner, digest);
    sha1_init(&outer);
    sha1_update(&outer, opad, 64);
    sha1_update(&outer, digest, 20);
    sha1_final(&outer, out);
    memset(kb, 0, sizeof(kb));
    memset(ipad, 0, sizeof(ipad));
    memset(opad, 0, sizeof(opad));
    memset(digest, 0, sizeof(digest));
}

int wc_HmacInit(Hmac *h, void *heap, int dev_id) {
    (void)heap;
    (void)dev_id;
    if (!h) {
        return -1;
    }
    memset(h, 0, sizeof(*h));
    h->active = 0;
    return 0;
}

int wc_HmacSetKey(Hmac *h, int type, const uint8_t *key, unsigned length) {
    if (!h || type != WC_SHA || !key) {
        return -1;
    }
    uint8_t kb[64];
    memset(kb, 0, sizeof(kb));
    if (length > 64u) {
        wcn_sha1_ctx c;
        sha1_init(&c);
        sha1_update(&c, key, length);
        uint8_t digest[20];
        sha1_final(&c, digest);
        memcpy(kb, digest, 20);
    } else if (length) {
        memcpy(kb, key, length);
    }
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(kb[i] ^ 0x36);
        opad[i] = (uint8_t)(kb[i] ^ 0x5c);
    }
    sha1_init(&h->inner);
    sha1_update(&h->inner, ipad, 64);
    sha1_init(&h->outer);
    sha1_update(&h->outer, opad, 64);
    h->active = 1;
    memset(kb, 0, sizeof(kb));
    memset(ipad, 0, sizeof(ipad));
    memset(opad, 0, sizeof(opad));
    return 0;
}

int wc_HmacUpdate(Hmac *h, const uint8_t *data, unsigned length) {
    if (!h || !h->active || !data) {
        return -1;
    }
    sha1_update(&h->inner, data, length);
    return 0;
}

int wc_HmacFinal(Hmac *h, uint8_t out[20]) {
    if (!h || !h->active || !out) {
        return -1;
    }
    uint8_t digest[20];
    sha1_final(&h->inner, digest);
    wcn_sha1_ctx outer = h->outer;
    sha1_update(&outer, digest, 20);
    sha1_final(&outer, out);
    memset(digest, 0, sizeof(digest));
    return 0;
}

void wc_HmacFree(Hmac *h) {
    if (h) {
        memset(h, 0, sizeof(*h));
    }
}

int wc_PBKDF2(uint8_t *out, const uint8_t *password, int password_length,
              const uint8_t *salt, int salt_length, int iterations,
              int output_length, int hash_type) {
    if (!out || !password || !salt || password_length < 0 ||
        salt_length < 0 || salt_length > 32 || iterations < 1 ||
        output_length < 0 || hash_type != WC_SHA) {
        return -1;
    }
    uint8_t input[36], u[20], block[20];
    memcpy(input, salt, (unsigned)salt_length);
    int offset = 0;
    unsigned index = 1;
    while (offset < output_length) {
        input[salt_length] = (uint8_t)(index >> 24);
        input[salt_length + 1] = (uint8_t)(index >> 16);
        input[salt_length + 2] = (uint8_t)(index >> 8);
        input[salt_length + 3] = (uint8_t)index;
        hmac_sha1(password, (unsigned)password_length, input,
                  (unsigned)salt_length + 4u, u);
        memcpy(block, u, sizeof(block));
        for (int round = 1; round < iterations; round++) {
            hmac_sha1(password, (unsigned)password_length, u, sizeof(u), u);
            for (unsigned i = 0; i < sizeof(block); i++) {
                block[i] ^= u[i];
            }
        }
        int n = output_length - offset;
        if (n > (int)sizeof(block)) {
            n = (int)sizeof(block);
        }
        memcpy(out + offset, block, (unsigned)n);
        offset += n;
        index++;
    }
    memset(input, 0, sizeof(input));
    memset(u, 0, sizeof(u));
    memset(block, 0, sizeof(block));
    return 0;
}

/* ---- AES-128 (decrypt-only, CBC wrapper) --------------------------------- */

static uint8_t g_sbox[256];
static uint8_t g_inv_sbox[256];
static int g_aes_ready;

static uint8_t gf_mul(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1u) {
            p ^= a;
        }
        uint8_t hi = (uint8_t)(a & 0x80u);
        a <<= 1;
        if (hi) {
            a ^= 0x1bu;
        }
        b >>= 1;
    }
    return p;
}

static uint8_t gf_inv(uint8_t a) {
    if (a == 0) {
        return 0;
    }
    uint8_t result = 1;
    uint8_t base = a;
    int exp = 254;
    while (exp > 0) {
        if (exp & 1) {
            result = gf_mul(result, base);
        }
        base = gf_mul(base, base);
        exp >>= 1;
    }
    return result;
}

static uint8_t rotl8(uint8_t x, unsigned n) {
    return (uint8_t)((x << n) | (x >> (8 - n)));
}

static void aes_init_tables(void) {
    if (g_aes_ready) {
        return;
    }
    for (int i = 0; i < 256; i++) {
        uint8_t x = gf_inv((uint8_t)i);
        uint8_t s = x ^ rotl8(x, 1) ^ rotl8(x, 2) ^ rotl8(x, 3) ^
                    rotl8(x, 4) ^ 0x63u;
        g_sbox[i] = s;
        g_inv_sbox[s] = (uint8_t)i;
    }
    g_aes_ready = 1;
}

static uint32_t sub_word(uint32_t w) {
    return ((uint32_t)g_sbox[(w >> 24) & 0xffu] << 24) |
           ((uint32_t)g_sbox[(w >> 16) & 0xffu] << 16) |
           ((uint32_t)g_sbox[(w >> 8) & 0xffu] << 8) |
           (uint32_t)g_sbox[w & 0xffu];
}

static uint32_t rot_word(uint32_t w) {
    return (w << 8) | (w >> 24);
}

static uint8_t xtime(uint8_t x) {
    return (uint8_t)((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0));
}

static uint8_t mul(uint8_t a, uint8_t b) {
    /* fast multiplication for AES fixed coefficients */
    if (b == 1) {
        return a;
    }
    if (b == 2) {
        return xtime(a);
    }
    if (b == 3) {
        return xtime(a) ^ a;
    }
    return gf_mul(a, b);
}

static void aes_add_round_key(uint8_t s[4][4], const uint32_t rk[44],
                              int round) {
    for (int c = 0; c < 4; c++) {
        uint32_t w = rk[round * 4 + c];
        s[0][c] ^= (uint8_t)(w >> 24);
        s[1][c] ^= (uint8_t)(w >> 16);
        s[2][c] ^= (uint8_t)(w >> 8);
        s[3][c] ^= (uint8_t)w;
    }
}

static void aes_inv_shift_rows(uint8_t s[4][4]) {
    uint8_t t;
    /* row 1 rotate right by 1 */
    t = s[1][3];
    s[1][3] = s[1][2];
    s[1][2] = s[1][1];
    s[1][1] = s[1][0];
    s[1][0] = t;
    /* row 2 rotate right by 2 */
    t = s[2][0];
    s[2][0] = s[2][2];
    s[2][2] = t;
    t = s[2][1];
    s[2][1] = s[2][3];
    s[2][3] = t;
    /* row 3 rotate right by 3 == left by 1 */
    t = s[3][0];
    s[3][0] = s[3][1];
    s[3][1] = s[3][2];
    s[3][2] = s[3][3];
    s[3][3] = t;
}

static void aes_inv_sub_bytes(uint8_t s[4][4]) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            s[r][c] = g_inv_sbox[s[r][c]];
        }
    }
}

static void aes_inv_mix_columns(uint8_t s[4][4]) {
    for (int c = 0; c < 4; c++) {
        uint8_t a0 = s[0][c], a1 = s[1][c], a2 = s[2][c], a3 = s[3][c];
        s[0][c] = mul(a0, 0x0e) ^ mul(a1, 0x0b) ^ mul(a2, 0x0d) ^
                  mul(a3, 0x09);
        s[1][c] = mul(a0, 0x09) ^ mul(a1, 0x0e) ^ mul(a2, 0x0b) ^
                  mul(a3, 0x0d);
        s[2][c] = mul(a0, 0x0d) ^ mul(a1, 0x09) ^ mul(a2, 0x0e) ^
                  mul(a3, 0x0b);
        s[3][c] = mul(a0, 0x0b) ^ mul(a1, 0x0d) ^ mul(a2, 0x09) ^
                  mul(a3, 0x0e);
    }
}

static void aes_decrypt_block(const Aes *aes, const uint8_t in[16],
                              uint8_t out[16]) {
    uint8_t s[4][4];
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            s[r][c] = in[c * 4 + r];
        }
    }
    aes_add_round_key(s, aes->rk, 10);
    for (int round = 9; round > 0; round--) {
        aes_inv_shift_rows(s);
        aes_inv_sub_bytes(s);
        aes_add_round_key(s, aes->rk, round);
        aes_inv_mix_columns(s);
    }
    aes_inv_shift_rows(s);
    aes_inv_sub_bytes(s);
    aes_add_round_key(s, aes->rk, 0);
    for (int c = 0; c < 4; c++) {
        for (int r = 0; r < 4; r++) {
            out[c * 4 + r] = s[r][c];
        }
    }
}

int wc_AesInit(Aes *aes, void *heap, int dev_id) {
    (void)heap;
    (void)dev_id;
    if (!aes) {
        return -1;
    }
    memset(aes, 0, sizeof(*aes));
    aes->active = 0;
    return 0;
}

int wc_AesSetKey(Aes *aes, const uint8_t *key, unsigned length,
                 const uint8_t iv[16], int direction) {
    if (!aes || !key || !iv || direction != AES_DECRYPTION || length != 16u) {
        return -1;
    }
    aes_init_tables();
    memcpy(aes->iv, iv, 16);
    uint8_t rcon = 1;
    for (int i = 0; i < 4; i++) {
        aes->rk[i] = ((uint32_t)key[4 * i] << 24) |
                     ((uint32_t)key[4 * i + 1] << 16) |
                     ((uint32_t)key[4 * i + 2] << 8) |
                     (uint32_t)key[4 * i + 3];
    }
    for (int i = 4; i < 44; i++) {
        uint32_t temp = aes->rk[i - 1];
        if ((i & 3) == 0) {
            temp = sub_word(rot_word(temp)) ^ ((uint32_t)rcon << 24);
            rcon = xtime(rcon);
        }
        aes->rk[i] = aes->rk[i - 4] ^ temp;
    }
    aes->active = 1;
    return 0;
}

int wc_AesSetIV(Aes *aes, const uint8_t iv[16]) {
    if (!aes || !iv) {
        return -1;
    }
    memcpy(aes->iv, iv, 16);
    return 0;
}

int wc_AesCbcDecrypt(Aes *aes, uint8_t *out, const uint8_t *in,
                     unsigned length) {
    if (!aes || !aes->active || !out || !in || (length & 15u)) {
        return -1;
    }
    while (length > 0) {
        uint8_t cipher[16], plain[16];
        memcpy(cipher, in, 16);
        aes_decrypt_block(aes, cipher, plain);
        for (int i = 0; i < 16; i++) {
            out[i] = (uint8_t)(plain[i] ^ aes->iv[i]);
        }
        memcpy(aes->iv, cipher, 16);
        out += 16;
        in += 16;
        length -= 16;
    }
    return 0;
}

void wc_AesFree(Aes *aes) {
    if (aes) {
        memset(aes, 0, sizeof(*aes));
    }
}
