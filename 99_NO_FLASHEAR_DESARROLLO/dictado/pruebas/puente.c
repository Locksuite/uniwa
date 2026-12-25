/* Exporta las funciones internas para probarlas desde Python (ctypes). */
#include "vd_crypto.h"
#include "vd_adpcm.h"
#include "vd_client.h"
#include "vd_conf.h"

uint32_t t_adpcm_cod(const int16_t *x, uint32_t n, uint8_t *o) {
    VdAdpcm a;
    vd_adpcm_init(&a);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = vd_adpcm_codificar(&a, x[i]);
        if (i & 1u) o[i / 2u] = (uint8_t)(o[i / 2u] | (k << 4)); else o[i / 2u] = (uint8_t)k;
    }
    return (n + 1u) / 2u;
}
void t_adpcm_dec(const uint8_t *x, uint32_t n, int16_t *o) {
    VdAdpcm a;
    vd_adpcm_init(&a);
    for (uint32_t i = 0; i < n; i++) o[i] = (int16_t)vd_adpcm_decodificar(&a, (i & 1u) ? (uint32_t)(x[i / 2u] >> 4) : (uint32_t)(x[i / 2u] & 15u));
}
uint32_t t_tam_cliente(void) { return (uint32_t)sizeof(VdClient); }
/* Lee un SMS de configuracion; en `o` deja: n, puertos (4 bytes), hosts (96), id (8), psk (32) */
uint32_t t_conf(const uint16_t *t, uint32_t n, uint8_t *o) {
    VdConf c;
    if (!vd_conf_leer(t, n, &c)) return vd_conf_es(t, n) ? 2u : 0u;
    o[0] = c.n;
    vd_wr16(o + 1, c.puerto[0]); vd_wr16(o + 3, c.puerto[1]);
    vd_copiar(o + 5, (const uint8_t *)c.host, 96u);
    vd_conf_claves(&c, o + 101, o + 109);
    return 1u;
}
uint32_t t_ipv4(const char *h, uint8_t *ip) { return vd_conf_ipv4(h, ip); }
/* A proposito: lee una palabra de 32 bits de donde le digan. Prueba que el control de alineacion avisa. */
uint32_t t_mal_alineado(const uint32_t *p) { return *(const volatile uint32_t *)p; }
