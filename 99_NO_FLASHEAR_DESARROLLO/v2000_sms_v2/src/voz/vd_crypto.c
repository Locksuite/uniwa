#include "vd_crypto.h"

/* ---------------- ChaCha20 ---------------- */
#define ROTL(v, c) (((v) << (c)) | ((v) >> (32 - (c))))
#define QR(a, b, c, d) \
    a += b; d ^= a; d = ROTL(d, 16); \
    c += d; b ^= c; b = ROTL(b, 12); \
    a += b; d ^= a; d = ROTL(d, 8);  \
    c += d; b ^= c; b = ROTL(b, 7)

static void chacha_rondas(uint32_t x[16]) {
    for (uint32_t i = 0u; i < 10u; i++) {
        QR(x[0], x[4], x[8],  x[12]);
        QR(x[1], x[5], x[9],  x[13]);
        QR(x[2], x[6], x[10], x[14]);
        QR(x[3], x[7], x[11], x[15]);
        QR(x[0], x[5], x[10], x[15]);
        QR(x[1], x[6], x[11], x[12]);
        QR(x[2], x[7], x[8],  x[13]);
        QR(x[3], x[4], x[9],  x[14]);
    }
}

static void chacha_clave(uint32_t s[16], const uint8_t clave[32]) {
    s[0] = 0x61707865u; s[1] = 0x3320646Eu; s[2] = 0x79622D32u; s[3] = 0x6B206574u;
    for (uint32_t i = 0u; i < 8u; i++) s[4u + i] = vd_rd32(clave + 4u * i);
}

void vd_chacha20_bloque(const uint8_t clave[32], uint32_t contador, const uint8_t nonce[12], uint8_t out[64]) {
    uint32_t s[16], x[16];
    chacha_clave(s, clave);
    s[12] = contador;
    s[13] = vd_rd32(nonce); s[14] = vd_rd32(nonce + 4); s[15] = vd_rd32(nonce + 8);
    for (uint32_t i = 0u; i < 16u; i++) x[i] = s[i];
    chacha_rondas(x);
    for (uint32_t i = 0u; i < 16u; i++) vd_wr32(out + 4u * i, x[i] + s[i]);
}

void vd_chacha20_xor(const uint8_t clave[32], uint32_t contador, const uint8_t nonce[12], uint8_t *buf, uint32_t n) {
    uint8_t ks[64];
    while (n > 0u) {
        uint32_t k = (n < 64u) ? n : 64u;
        vd_chacha20_bloque(clave, contador++, nonce, ks);
        for (uint32_t i = 0u; i < k; i++) buf[i] ^= ks[i];
        buf += k;
        n -= k;
    }
}

void vd_hchacha20(const uint8_t clave[32], const uint8_t entrada[16], uint8_t out[32]) {
    uint32_t x[16];
    chacha_clave(x, clave);
    for (uint32_t i = 0u; i < 4u; i++) x[12u + i] = vd_rd32(entrada + 4u * i);
    chacha_rondas(x);
    for (uint32_t i = 0u; i < 4u; i++) {
        vd_wr32(out + 4u * i, x[i]);
        vd_wr32(out + 16u + 4u * i, x[12u + i]);
    }
}

/* ---------------- Poly1305 (5 x 26 bits, producto 32x32->64) ---------------- */
typedef struct {
    uint32_t r[5], h[5], pad[4];
    uint8_t  buf[16];
    uint32_t nbuf;
} Poly;

static void poly_init(Poly *p, const uint8_t clave[32]) {
    p->r[0] = (vd_rd32(clave + 0)) & 0x3FFFFFFu;
    p->r[1] = (vd_rd32(clave + 3) >> 2) & 0x3FFFF03u;
    p->r[2] = (vd_rd32(clave + 6) >> 4) & 0x3FFC0FFu;
    p->r[3] = (vd_rd32(clave + 9) >> 6) & 0x3F03FFFu;
    p->r[4] = (vd_rd32(clave + 12) >> 8) & 0x00FFFFFu;
    for (uint32_t i = 0u; i < 5u; i++) p->h[i] = 0u;
    for (uint32_t i = 0u; i < 4u; i++) p->pad[i] = vd_rd32(clave + 16u + 4u * i);
    p->nbuf = 0u;
}

static void poly_bloque(Poly *p, const uint8_t *m, uint32_t alto) {
    const uint32_t r0 = p->r[0], r1 = p->r[1], r2 = p->r[2], r3 = p->r[3], r4 = p->r[4];
    const uint32_t s1 = r1 * 5u, s2 = r2 * 5u, s3 = r3 * 5u, s4 = r4 * 5u;
    uint32_t h0 = p->h[0] + (vd_rd32(m + 0) & 0x3FFFFFFu);
    uint32_t h1 = p->h[1] + ((vd_rd32(m + 3) >> 2) & 0x3FFFFFFu);
    uint32_t h2 = p->h[2] + ((vd_rd32(m + 6) >> 4) & 0x3FFFFFFu);
    uint32_t h3 = p->h[3] + ((vd_rd32(m + 9) >> 6) & 0x3FFFFFFu);
    uint32_t h4 = p->h[4] + ((vd_rd32(m + 12) >> 8) | alto);
    uint64_t d0 = (uint64_t)h0 * r0 + (uint64_t)h1 * s4 + (uint64_t)h2 * s3 + (uint64_t)h3 * s2 + (uint64_t)h4 * s1;
    uint64_t d1 = (uint64_t)h0 * r1 + (uint64_t)h1 * r0 + (uint64_t)h2 * s4 + (uint64_t)h3 * s3 + (uint64_t)h4 * s2;
    uint64_t d2 = (uint64_t)h0 * r2 + (uint64_t)h1 * r1 + (uint64_t)h2 * r0 + (uint64_t)h3 * s4 + (uint64_t)h4 * s3;
    uint64_t d3 = (uint64_t)h0 * r3 + (uint64_t)h1 * r2 + (uint64_t)h2 * r1 + (uint64_t)h3 * r0 + (uint64_t)h4 * s4;
    uint64_t d4 = (uint64_t)h0 * r4 + (uint64_t)h1 * r3 + (uint64_t)h2 * r2 + (uint64_t)h3 * r1 + (uint64_t)h4 * r0;
    uint32_t c;
    c = (uint32_t)(d0 >> 26); h0 = (uint32_t)d0 & 0x3FFFFFFu; d1 += c;
    c = (uint32_t)(d1 >> 26); h1 = (uint32_t)d1 & 0x3FFFFFFu; d2 += c;
    c = (uint32_t)(d2 >> 26); h2 = (uint32_t)d2 & 0x3FFFFFFu; d3 += c;
    c = (uint32_t)(d3 >> 26); h3 = (uint32_t)d3 & 0x3FFFFFFu; d4 += c;
    c = (uint32_t)(d4 >> 26); h4 = (uint32_t)d4 & 0x3FFFFFFu; h0 += c * 5u;
    c = h0 >> 26; h0 &= 0x3FFFFFFu; h1 += c;
    p->h[0] = h0; p->h[1] = h1; p->h[2] = h2; p->h[3] = h3; p->h[4] = h4;
}

static void poly_mas(Poly *p, const uint8_t *m, uint32_t n) {
    if (p->nbuf > 0u) {
        while (n > 0u && p->nbuf < 16u) { p->buf[p->nbuf++] = *m++; n--; }
        if (p->nbuf < 16u) return;
        poly_bloque(p, p->buf, 1u << 24);
        p->nbuf = 0u;
    }
    while (n >= 16u) { poly_bloque(p, m, 1u << 24); m += 16; n -= 16u; }
    while (n > 0u) { p->buf[p->nbuf++] = *m++; n--; }
}

static void poly_rellenar(Poly *p) { /* ceros hasta multiplo de 16 (RFC 8439 2.8) */
    if (p->nbuf == 0u) return;
    while (p->nbuf < 16u) p->buf[p->nbuf++] = 0u;
    poly_bloque(p, p->buf, 1u << 24);
    p->nbuf = 0u;
}

static void poly_fin(Poly *p, uint8_t tag[16]) {
    if (p->nbuf > 0u) {
        p->buf[p->nbuf++] = 1u;
        while (p->nbuf < 16u) p->buf[p->nbuf++] = 0u;
        poly_bloque(p, p->buf, 0u);
    }
    uint32_t h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4], c;
    c = h1 >> 26; h1 &= 0x3FFFFFFu; h2 += c;
    c = h2 >> 26; h2 &= 0x3FFFFFFu; h3 += c;
    c = h3 >> 26; h3 &= 0x3FFFFFFu; h4 += c;
    c = h4 >> 26; h4 &= 0x3FFFFFFu; h0 += c * 5u;
    c = h0 >> 26; h0 &= 0x3FFFFFFu; h1 += c;
    /* h - p, y elegir sin ramas */
    uint32_t g0 = h0 + 5u; c = g0 >> 26; g0 &= 0x3FFFFFFu;
    uint32_t g1 = h1 + c;  c = g1 >> 26; g1 &= 0x3FFFFFFu;
    uint32_t g2 = h2 + c;  c = g2 >> 26; g2 &= 0x3FFFFFFu;
    uint32_t g3 = h3 + c;  c = g3 >> 26; g3 &= 0x3FFFFFFu;
    uint32_t g4 = h4 + c - (1u << 26);
    uint32_t mk = (g4 >> 31) - 1u; /* todo unos si h >= p */
    h0 = (h0 & ~mk) | (g0 & mk);
    h1 = (h1 & ~mk) | (g1 & mk);
    h2 = (h2 & ~mk) | (g2 & mk);
    h3 = (h3 & ~mk) | (g3 & mk);
    h4 = (h4 & ~mk) | (g4 & mk);
    uint32_t w0 = h0 | (h1 << 26);
    uint32_t w1 = (h1 >> 6) | (h2 << 20);
    uint32_t w2 = (h2 >> 12) | (h3 << 14);
    uint32_t w3 = (h3 >> 18) | (h4 << 8);
    uint64_t f;
    f = (uint64_t)w0 + p->pad[0];              vd_wr32(tag + 0, (uint32_t)f);
    f = (uint64_t)w1 + p->pad[1] + (f >> 32);  vd_wr32(tag + 4, (uint32_t)f);
    f = (uint64_t)w2 + p->pad[2] + (f >> 32);  vd_wr32(tag + 8, (uint32_t)f);
    f = (uint64_t)w3 + p->pad[3] + (f >> 32);  vd_wr32(tag + 12, (uint32_t)f);
}

void vd_poly1305_mac(const uint8_t clave[32], const uint8_t *m, uint32_t n, uint8_t tag[16]) {
    Poly p;
    poly_init(&p, clave);
    poly_mas(&p, m, n);
    poly_fin(&p, tag);
}

void vd_poly1305(const uint8_t clave[32], const uint8_t *aad, uint32_t aad_n, const uint8_t *ct, uint32_t ct_n, uint8_t tag[16]) {
    Poly p;
    uint8_t largo[16];
    poly_init(&p, clave);
    poly_mas(&p, aad, aad_n);
    poly_rellenar(&p);
    poly_mas(&p, ct, ct_n);
    poly_rellenar(&p);
    vd_cero(largo, 16u);
    vd_wr32(largo, aad_n);
    vd_wr32(largo + 8, ct_n);
    poly_mas(&p, largo, 16u);
    poly_fin(&p, tag);
}

/* ---------------- AEAD ---------------- */
void vd_aead_cifrar(const uint8_t clave[32], const uint8_t nonce[12], const uint8_t *aad, uint32_t aad_n,
                    uint8_t *buf, uint32_t n, uint8_t tag[16]) {
    uint8_t otk[64];
    vd_chacha20_bloque(clave, 0u, nonce, otk);
    vd_chacha20_xor(clave, 1u, nonce, buf, n);
    vd_poly1305(otk, aad, aad_n, buf, n, tag);
}

uint8_t vd_aead_descifrar(const uint8_t clave[32], const uint8_t nonce[12], const uint8_t *aad, uint32_t aad_n,
                          uint8_t *buf, uint32_t n, const uint8_t tag[16]) {
    uint8_t otk[64], esperado[16];
    vd_chacha20_bloque(clave, 0u, nonce, otk);
    vd_poly1305(otk, aad, aad_n, buf, n, esperado);
    uint32_t dif = 0u;
    for (uint32_t i = 0u; i < 16u; i++) dif |= (uint32_t)(esperado[i] ^ tag[i]);
    if (dif != 0u) return 0u;
    vd_chacha20_xor(clave, 1u, nonce, buf, n);
    return 1u;
}
