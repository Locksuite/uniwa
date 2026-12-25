#ifndef VD_ADPCM_H
#define VD_ADPCM_H
#include "vd_tipos.h"

/* IMA ADPCM de flujo continuo: predictor 0 e indice 0 al empezar, medio byte por
 * muestra, primero el medio byte bajo. 4 bits x 16 kHz = 8 KB por segundo. */
typedef struct {
    int32_t pred;
    int32_t idx;
} VdAdpcm;

void     vd_adpcm_init(VdAdpcm *a);
uint32_t vd_adpcm_codificar(VdAdpcm *a, int32_t muestra);  /* devuelve 0..15 */
int32_t  vd_adpcm_decodificar(VdAdpcm *a, uint32_t nibble);

#endif
