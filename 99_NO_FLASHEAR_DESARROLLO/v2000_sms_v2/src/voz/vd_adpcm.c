#include "vd_adpcm.h"

static const uint16_t k_paso[89] = {
    7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,130,143,157,173,190,209,
    230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,
    2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,
    20350,22385,24623,27086,29794,32767
};
static const int8_t k_idx[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

void vd_adpcm_init(VdAdpcm *a) { a->pred = 0; a->idx = 0; }

int32_t vd_adpcm_decodificar(VdAdpcm *a, uint32_t nibble) {
    int32_t paso = (int32_t)k_paso[a->idx];
    int32_t dif = paso >> 3;
    if (nibble & 1u) dif += paso >> 2;
    if (nibble & 2u) dif += paso >> 1;
    if (nibble & 4u) dif += paso;
    a->pred += (nibble & 8u) ? -dif : dif;
    if (a->pred > 32767) a->pred = 32767;
    if (a->pred < -32768) a->pred = -32768;
    a->idx += k_idx[nibble & 7u];
    if (a->idx < 0) a->idx = 0;
    if (a->idx > 88) a->idx = 88;
    return a->pred;
}

uint32_t vd_adpcm_codificar(VdAdpcm *a, int32_t muestra) {
    int32_t paso = (int32_t)k_paso[a->idx];
    int32_t dif = muestra - a->pred;
    uint32_t n = 0u;
    if (dif < 0) { n = 8u; dif = -dif; }
    if (dif >= paso) { n |= 4u; dif -= paso; }
    if (dif >= (paso >> 1)) { n |= 2u; dif -= paso >> 1; }
    if (dif >= (paso >> 2)) n |= 1u;
    (void)vd_adpcm_decodificar(a, n); /* el codificador sigue exactamente al decodificador */
    return n;
}
