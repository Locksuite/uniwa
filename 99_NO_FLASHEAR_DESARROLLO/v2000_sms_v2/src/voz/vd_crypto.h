#ifndef VD_CRYPTO_H
#define VD_CRYPTO_H
#include "vd_tipos.h"

/* ChaCha20-Poly1305 (RFC 8439) y HChaCha20 (draft-irtf-cfrg-xchacha). */
#define VD_TAG 16u

void vd_chacha20_bloque(const uint8_t clave[32], uint32_t contador, const uint8_t nonce[12], uint8_t out[64]);
void vd_chacha20_xor(const uint8_t clave[32], uint32_t contador, const uint8_t nonce[12], uint8_t *buf, uint32_t n);
void vd_hchacha20(const uint8_t clave[32], const uint8_t entrada[16], uint8_t out[32]);
void vd_poly1305(const uint8_t clave[32], const uint8_t *aad, uint32_t aad_n, const uint8_t *ct, uint32_t ct_n, uint8_t tag[16]);

/* Cifra buf en el lugar y escribe el sello. */
void vd_aead_cifrar(const uint8_t clave[32], const uint8_t nonce[12], const uint8_t *aad, uint32_t aad_n,
                    uint8_t *buf, uint32_t n, uint8_t tag[16]);
/* 1 = autentico (buf queda descifrado). 0 = rechazado (buf no se toca). */
uint8_t vd_aead_descifrar(const uint8_t clave[32], const uint8_t nonce[12], const uint8_t *aad, uint32_t aad_n,
                          uint8_t *buf, uint32_t n, const uint8_t tag[16]);

/* Poly1305 a secas (para los vectores del RFC). */
void vd_poly1305_mac(const uint8_t clave[32], const uint8_t *m, uint32_t n, uint8_t tag[16]);

#endif
