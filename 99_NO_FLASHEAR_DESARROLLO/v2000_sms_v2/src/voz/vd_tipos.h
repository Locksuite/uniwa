#ifndef VD_TIPOS_H
#define VD_TIPOS_H
/* Tipos y ayudas comunes del cliente de dictado VD1.
 * Sin libc, sin .data/.bss y sin accesos desalineados: el kernel del V2000 deja
 * SCTLR.A = 1, asi que toda lectura de un campo de red se hace byte a byte
 * (compilar para ARM con -mno-unaligned-access, igual que el resto del payload). */
#include <stdint.h>

static inline uint32_t vd_rd16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static inline uint32_t vd_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void vd_wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void vd_wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline void vd_copiar(uint8_t *d, const uint8_t *s, uint32_t n) { while (n--) *d++ = *s++; }
static inline void vd_cero(uint8_t *d, uint32_t n) { while (n--) *d++ = 0u; }

#endif
