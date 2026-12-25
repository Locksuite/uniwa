#include "vd_conf.h"
#include "vd_crypto.h"

uint32_t vd_crc32(uint32_t crc, const uint8_t *p, uint32_t n) {
    while (n--) {
        crc ^= *p++;
        for (uint32_t i = 0u; i < 8u; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return crc;
}

static uint8_t blanco(uint16_t c) { return (c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == 0x00A0u) ? 1u : 0u; }

static uint32_t tras_marca(const uint16_t *t, uint32_t n) { /* 0 = no es */
    static const char m[] = VD_CONF_MARCA;
    uint32_t i = 0u, k = 0u;
    while (i < n && blanco(t[i])) i++;
    while (m[k]) {
        if (i >= n) return 0u;
        uint16_t c = t[i++];
        if (c >= 'a' && c <= 'z') c = (uint16_t)(c - 32u);
        if (c != (uint8_t)m[k++]) return 0u;
    }
    return (i < n && blanco(t[i])) ? i : 0u;
}

uint8_t vd_conf_es(const uint16_t *t, uint32_t n) { return (t && tras_marca(t, n)) ? 1u : 0u; }

static uint8_t letra_host(uint16_t c) {
    return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-') ? 1u : 0u;
}

static uint8_t leer(const uint16_t *t, uint32_t n, VdConf *o) {
    uint32_t i = tras_marca(t, n);
    if (i == 0u) return 0u;
    while (i < n && blanco(t[i])) i++;
    uint32_t crc = 0xFFFFFFFFu;
    uint8_t b;
    for (;;) {
        if (o->n >= VD_CONF_HOSTS) return 0u;
        char *h = o->host[o->n];
        uint32_t k = 0u;
        while (i < n && letra_host(t[i])) {
            if (k + 1u >= VD_CONF_HOST) return 0u;
            b = (uint8_t)t[i++];
            h[k++] = (char)b;
            crc = vd_crc32(crc, &b, 1u);
        }
        h[k] = '\0';
        if (k == 0u || i >= n || t[i] != ':') return 0u;
        b = ':';
        crc = vd_crc32(crc, &b, 1u);
        i++;
        uint32_t p = 0u, d = 0u;
        while (i < n && t[i] >= '0' && t[i] <= '9' && d < 6u) {
            b = (uint8_t)t[i++];
            crc = vd_crc32(crc, &b, 1u);
            p = p * 10u + (uint32_t)(b - '0');
            d++;
        }
        if (d == 0u || p == 0u || p > 65535u) return 0u;
        o->puerto[o->n++] = (uint16_t)p;
        if (i < n && t[i] == ',') { b = ','; crc = vd_crc32(crc, &b, 1u); i++; continue; }
        break;
    }
    if (i >= n || !blanco(t[i])) return 0u;
    while (i < n && blanco(t[i])) i++;

    uint8_t k20[20];
    uint32_t acc = 0u, bits = 0u, j = 0u;
    for (uint32_t c = 0u; c < 32u; c++, i++) {
        if (i >= n) return 0u;
        uint16_t x = t[i];
        uint32_t v;
        if (x >= 'A' && x <= 'Z') v = (uint32_t)(x - 'A');
        else if (x >= 'a' && x <= 'z') v = (uint32_t)(x - 'a');
        else if (x >= '2' && x <= '7') v = (uint32_t)(x - '2') + 26u;
        else return 0u;
        acc = (acc << 5) | v;
        bits += 5u;
        if (bits >= 8u) { bits -= 8u; k20[j++] = (uint8_t)(acc >> bits); }
    }
    while (i < n) { if (!blanco(t[i++])) return 0u; }
    crc = ~vd_crc32(crc, k20, 16u);
    if (crc != vd_rd32(k20 + 16)) return 0u;
    vd_copiar(o->secreto, k20, 16u);
    vd_cero(k20, 20u);
    return 1u;
}

uint8_t vd_conf_leer(const uint16_t *t, uint32_t n, VdConf *o) {
    vd_cero((uint8_t *)o, (uint32_t)sizeof(*o));
    if (t && n > 0u && leer(t, n, o)) return 1u;
    vd_cero((uint8_t *)o, (uint32_t)sizeof(*o));
    return 0u;
}

void vd_conf_claves(const VdConf *c, uint8_t id[8], uint8_t psk[32]) {
    uint8_t k[32], e[16], h[32];
    vd_copiar(k, c->secreto, 16u);
    vd_copiar(k + 16, c->secreto, 16u);
    vd_cero(e, 16u);
    e[0] = 'V'; e[1] = 'D'; e[2] = '1'; e[4] = 'i'; e[5] = 'd';
    vd_hchacha20(k, e, h);
    vd_copiar(id, h, 8u);
    e[4] = 'k'; e[5] = 0u;
    vd_hchacha20(k, e, psk);
    vd_cero(k, 32u);
}

uint8_t vd_conf_ipv4(const char *h, uint8_t ip[4]) {
    for (uint32_t g = 0u; g < 4u; g++) {
        uint32_t v = 0u, d = 0u;
        while (*h >= '0' && *h <= '9' && d < 4u) { v = v * 10u + (uint32_t)(*h++ - '0'); d++; }
        if (d == 0u || d > 3u || v > 255u) return 0u;
        ip[g] = (uint8_t)v;
        if (*h != ((g < 3u) ? '.' : '\0')) return 0u;
        h++;
    }
    return 1u;
}
