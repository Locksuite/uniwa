#ifndef OPS_POSIX_H
#define OPS_POSIX_H
/* VdOps sobre sockets POSIX y un archivo PCM como microfono. Para las pruebas en PC y para el
 * simulador de la ROM: la logica del telefono (vd_client.c) corre sin cambios. */
#include "vd_client.h"

#define OPS_EP_MAX 8

typedef struct {
    char     host[OPS_EP_MAX][64];
    int      puerto[OPS_EP_MAX];
    int      sock;
    const int16_t *pcm;       /* lo que "se dice" */
    uint32_t pcm_n, pcm_pos;
    uint32_t rate;
    uint32_t mic_t0;
    int      mic_on;
    double   factor;          /* 20 = el tiempo corre 20 veces mas rapido */
    int      mic_falla_en;    /* >0: el microfono se muere tras tantas muestras */
    uint32_t aperturas;       /* conexiones intentadas */
    double   t0;
} OpsPosix;

void  ops_posix_init(OpsPosix *p, const int16_t *pcm, uint32_t n, double factor);
extern const VdOps ops_posix;

#endif
