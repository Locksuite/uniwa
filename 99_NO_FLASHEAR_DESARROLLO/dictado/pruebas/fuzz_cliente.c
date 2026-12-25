/* Servidor malicioso contra el cliente, todo en memoria: saludo valido (o roto) y despues mensajes al azar,
 * bien cifrados o no, partidos en trozos al azar, con red y microfono que fallan al azar.
 * Se compila con AddressSanitizer + UBSan: cualquier lectura o escritura fuera de lugar corta la prueba. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vd_client.h"
#include "vd_crypto.h"

static uint64_t g_s;
static uint32_t rnd(void) { g_s ^= g_s << 13; g_s ^= g_s >> 7; g_s ^= g_s << 17; return (uint32_t)(g_s >> 16); }
static uint32_t rn(uint32_t n) { return rnd() % n; }

typedef struct {
    uint32_t t;
    int conectado, saludo;
    uint8_t ent[64]; uint32_t ent_n;      /* HELLO recibido */
    uint8_t sal[8192]; uint32_t sal_n, sal_p;
    uint8_t k[32]; uint32_t cont;
    uint32_t cierres, abiertos, mic;
    const VdConfig *cfg;
} F;

static int32_t f_open(void *u, uint8_t ep) { F *f = u; (void)ep; f->abiertos++; f->conectado = 1; f->saludo = 0; f->ent_n = f->sal_n = f->sal_p = 0; f->cont = 0; return rn(20) ? 0 : -1; }
static int32_t f_state(void *u) { (void)u; return rn(3) ? 1 : (rn(10) ? 0 : -1); }
static void f_close(void *u) { F *f = u; f->conectado = 0; f->cierres++; }

static void poner(F *f, const uint8_t *b, uint32_t n) { if (f->sal_n + n <= sizeof(f->sal)) { memcpy(f->sal + f->sal_n, b, n); f->sal_n += n; } }

static void mensaje(F *f) {
    uint8_t b[2 + 1500 + 16], nonce[12] = { 0 };
    uint32_t n;
    static const uint8_t tipos[] = { 0x81, 0x82, 0x82, 0x83, 0x83, 0x84, 0x85, 0x85, 0x86, 0x87, 0x00, 0xFF };
    for (n = 0; n < sizeof(b); n++) b[n] = (uint8_t)rnd();
    n = rn(4) ? 1 + rn(20) : 1 + rn(1400);
    if (rn(10)) b[2] = tipos[rn(sizeof(tipos))];
    if (b[2] == 0x82 && n >= 6 && rn(3)) vd_wr32(b + 3, rn(2) ? 0 : rn(3000));
    if (b[2] == 0x83 && n >= 5 && rn(3)) vd_wr32(b + 3, rn(4000));
    if (b[2] == 0x85 && rn(4)) { b[3] = (uint8_t)rn(3); b[4] = (uint8_t)rn(4); } /* parte / partes */
    if (b[2] == 0x85 && rn(3)) { uint32_t k = rn(700); vd_wr16(b + 5, k); if (rn(2) && 5 + 2 * k <= 1400) n = 5 + 2 * k; }
    if (f->cont == 0 && rn(8)) { b[2] = 0x81; }
    else if (f->cont == 1 && rn(3)) { b[2] = 0x82; n = 6; vd_wr32(b + 3, 0); }
    vd_wr32(nonce + 4, f->cont++);
    vd_wr16(b, n + 16);
    vd_aead_cifrar(f->k, nonce, b, 2, b + 2, n, b + 2 + n);
    if (!rn(60)) b[rn(2 + n + 16)] ^= (uint8_t)(1u << rn(8));
    poner(f, b, 2 + n + 16);
}

static int32_t f_send(void *u, const uint8_t *b, uint32_t n) {
    F *f = u;
    if (!rn(300)) return -1;
    if (!rn(5)) return 0;
    uint32_t k = rn(4) ? n : 1 + rn(n);
    for (uint32_t i = 0; i < k && f->ent_n < sizeof(f->ent); i++) f->ent[f->ent_n++] = b[i];
    if (!f->saludo && f->ent_n >= 28) {
        uint8_t h[20] = { 'V', 'D', '1', 1 }, k0[32], e[16] = { 'V', 'D', '1', 1 };
        for (int i = 4; i < 20; i++) h[i] = (uint8_t)rnd();
        memcpy(e + 8, f->cfg->device_id, 8);
        vd_hchacha20(f->cfg->psk, e, k0);
        vd_hchacha20(k0, f->ent + 12, k0);
        vd_hchacha20(k0, h + 4, k0);
        memset(e, 0, 16); e[0] = 's'; e[1] = '2'; e[2] = 'c';
        vd_hchacha20(k0, e, f->k);
        f->saludo = 1;
        if (!rn(30)) h[rn(4)] ^= 1;
        poner(f, h, 20);
    }
    return (int32_t)k;
}

static int32_t f_recv(void *u, uint8_t *b, uint32_t n) {
    F *f = u;
    if (!rn(400)) return -1;
    if (f->saludo && f->sal_p == f->sal_n) { f->sal_p = f->sal_n = 0; if (rn(3)) mensaje(f); }
    uint32_t k = f->sal_n - f->sal_p;
    if (k > n) k = n;
    if (k && !rn(3)) k = 1 + rn(k);
    memcpy(b, f->sal + f->sal_p, k);
    f->sal_p += k;
    return (int32_t)k;
}

static int32_t f_mic_start(void *u, uint32_t r) { F *f = u; (void)r; if (!rn(50)) return -1; f->mic = 1; return 0; }
static int32_t f_mic_read(void *u, int16_t *p, uint32_t n) {
    (void)u;
    if (!rn(800)) return -1;
    if (!rn(3)) return 0;
    uint32_t k = 1 + rn(n);
    for (uint32_t i = 0; i < k; i++) p[i] = (int16_t)rnd();
    return (int32_t)k;
}
static void f_mic_stop(void *u) { ((F *)u)->mic = 0; }
static uint32_t f_now(void *u) { F *f = u; f->t += rn(3); return f->t; }
static void f_ent(void *u, uint8_t *o, uint32_t n) { (void)u; while (n--) *o++ = (uint8_t)rnd(); }

int main(int argc, char **argv) {
    static const VdOps ops = { f_open, f_state, f_send, f_recv, f_close, f_mic_start, f_mic_read, f_mic_stop, f_now, f_ent };
    static const uint8_t cods[] = { 1, 2, 3, 4, 4, 4, 16 };
    long casos = argc > 1 ? atol(argv[1]) : 20000;
    g_s = 0x1234567890ABCDEFull ^ (argc > 2 ? strtoull(argv[2], 0, 10) * 0x9E3779B97F4A7C15ull : 0);
    uint32_t listos = 0, errores = 0, pasos = 0;
    for (long i = 0; i < casos; i++) {
        VdConfig cfg;
        F f;
        memset(&f, 0, sizeof(f));
        memset(&cfg, 0, sizeof(cfg));
        for (int k = 0; k < 32; k++) cfg.psk[k] = (uint8_t)rnd();
        cfg.n_endpoints = (uint8_t)rn(4);
        cfg.codec = cods[rn(sizeof(cods))];
        cfg.max_ms = 200 + rn(3000);
        cfg.plazo_ms = 500 + rn(20000);
        f.cfg = &cfg;
        f.t = rn(4) ? rnd() : 0xFFFFFFFFu - rn(3000);
        uint32_t rnz = 1024 + rn(6000);
        uint8_t *ring = malloc(rnz);          /* memoria exacta: un byte de mas y ASan corta */
        VdClient *c = malloc(sizeof(VdClient));
        vd_init(c, &ops, &f, &cfg, ring, rnz);
        vd_start(c);
        uint32_t n = 20 + rn(300);
        for (uint32_t s = 0; s < n; s++) {
            f.t += 20 + rn(rn(10) ? 60 : 4000);
            vd_step(c);
            pasos++;
            if (!rn(60)) vd_stop(c);
            if (!rn(400)) vd_cancel(c);
            if (!rn(200)) vd_start(c);
            if ((vd_state(c) == VD_ERROR && rn(2)) || !rn(150)) (void)vd_retry(c);
            if (!rn(100)) vd_net_ready(c);
            uint32_t tn;
            const uint16_t *t = vd_text(c, &tn);
            if (vd_state(c) > VD_ERROR || vd_level(c) > 7 || vd_progress(c) > 100 || tn > VD_TEXTO_MAX || t[tn] != 0 ||
                c->base > c->cab || c->cab - c->base > rnz || c->enviado > c->cab || c->confirmado > c->cab ||
                (vd_state(c) != VD_GRABANDO && f.mic)) {
                fprintf(stderr, "invariante rota caso %ld paso %u estado %d\n", i, s, vd_state(c));
                return 1;
            }
            if (vd_state(c) == VD_LISTO) { listos++; if (rn(2)) vd_start(c); }
            if (vd_state(c) == VD_ERROR) errores++;
        }
        vd_cancel(c);
        free(c);
        free(ring);
    }
    printf("%ld casos, %u pasos, %u con texto, %u con error\n", casos, pasos, listos, errores);
    return (listos > 0 && errores > 0) ? 0 : 2;
}
