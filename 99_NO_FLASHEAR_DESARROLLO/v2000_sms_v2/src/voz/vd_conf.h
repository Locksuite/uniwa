#ifndef VD_CONF_H
#define VD_CONF_H
/* Configuracion del dictado que el telefono recibe en un SMS y guarda:
 *
 *   DICTADO1 servidor:puerto[,servidor2:puerto2] CLAVE
 *
 * CLAVE = 32 letras base32 = 16 bytes al azar + CRC-32 de "servidor:puerto[,...]" (como esta escrito) y
 * esos 16 bytes. El control detecta un SMS cortado o cambiado. La arma "python -m vd_servidor clave".
 * Asi la ROM se graba una sola vez, no lleva ninguna clave adentro y el servidor se puede cambiar despues. */
#include "vd_tipos.h"

#define VD_CONF_MARCA  "DICTADO1"
#define VD_CONF_HOSTS  2u
#define VD_CONF_HOST   48u    /* con el cero final */
#define VD_CONF_MAX    160u   /* un SMS de 7 bits */

typedef struct {
    uint8_t  n;                              /* servidores: 1 o 2 */
    uint8_t  _res;
    uint16_t puerto[VD_CONF_HOSTS];
    char     host[VD_CONF_HOSTS][VD_CONF_HOST];
    uint8_t  secreto[16];
} VdConf;

/* 1 = el texto (UTF-16) empieza con la marca: parece un SMS de configuracion */
uint8_t vd_conf_es(const uint16_t *t, uint32_t n);
/* 1 = valido y con el control bien; si no, *o queda en cero */
uint8_t vd_conf_leer(const uint16_t *t, uint32_t n, VdConf *o);
/* Identidad y clave del telefono a partir del secreto */
void    vd_conf_claves(const VdConf *c, uint8_t id[8], uint8_t psk[32]);
/* 1 = es una direccion "a.b.c.d"; ip en orden de red */
uint8_t vd_conf_ipv4(const char *h, uint8_t ip[4]);
uint32_t vd_crc32(uint32_t crc, const uint8_t *p, uint32_t n); /* empezar con 0xFFFFFFFF y terminar con ~ */

#endif
