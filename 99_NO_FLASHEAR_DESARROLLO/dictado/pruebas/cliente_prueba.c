/* Cliente de linea de comandos: dicta un archivo PCM (16 bits mono) y muestra el resultado en JSON.
 * cliente_prueba --id HEX --psk HEX --pcm ARCH --ep IP:PUERTO [--ep ...] [--codec 4] [--factor 20]
 *   [--ring BYTES] [--reintentos N] [--cancelar_ms N] [--plazo_ms N] [--max_ms N] [--volcar ARCH]
 *   [--mic_falla N] [--repetir N] */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "ops_posix.h"

static int hex(const char *s, uint8_t *o, int n) {
    for (int i = 0; i < n; i++) { unsigned v; if (sscanf(s + 2 * i, "%2x", &v) != 1) return 0; o[i] = (uint8_t)v; }
    return 1;
}

static void json_texto(const uint16_t *t, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) printf((t[i] < 0x20 || t[i] > 0x7e || t[i] == '"' || t[i] == '\\') ? "\\u%04x" : "%c", t[i]);
}

int main(int argc, char **argv) {
    static VdClient c;
    static OpsPosix p;
    VdConfig cfg;
    const char *pcm = NULL, *volcar = NULL;
    double factor = 20.0;
    uint32_t ring_n = 480u * 1024u;
    int reintentos = 0, cancelar = 0, mic_falla = 0, repetir = 1;
    memset(&cfg, 0, sizeof(cfg));
    ops_posix_init(&p, NULL, 0, 1.0);
    for (int i = 1; i + 1 < argc; i += 2) {
        const char *k = argv[i], *v = argv[i + 1];
        if (!strcmp(k, "--id")) hex(v, cfg.device_id, 8);
        else if (!strcmp(k, "--psk")) hex(v, cfg.psk, 32);
        else if (!strcmp(k, "--pcm")) pcm = v;
        else if (!strcmp(k, "--volcar")) volcar = v;
        else if (!strcmp(k, "--codec")) cfg.codec = (uint8_t)atoi(v);
        else if (!strcmp(k, "--factor")) factor = atof(v);
        else if (!strcmp(k, "--ring")) ring_n = (uint32_t)atoi(v);
        else if (!strcmp(k, "--reintentos")) reintentos = atoi(v);
        else if (!strcmp(k, "--cancelar_ms")) cancelar = atoi(v);
        else if (!strcmp(k, "--plazo_ms")) cfg.plazo_ms = (uint32_t)atoi(v);
        else if (!strcmp(k, "--max_ms")) cfg.max_ms = (uint32_t)atoi(v);
        else if (!strcmp(k, "--mic_falla")) mic_falla = atoi(v);
        else if (!strcmp(k, "--repetir")) repetir = atoi(v);
        else if (!strcmp(k, "--ep") && cfg.n_endpoints < OPS_EP_MAX) {
            const char *d = strrchr(v, ':');
            if (!d) return 2;
            snprintf(p.host[cfg.n_endpoints], 64, "%.*s", (int)(d - v), v);
            p.puerto[cfg.n_endpoints++] = atoi(d + 1);
        } else { fprintf(stderr, "opcion desconocida %s\n", k); return 2; }
    }
    int16_t *m = NULL;
    uint32_t n = 0;
    FILE *f = pcm ? fopen(pcm, "rb") : NULL;
    if (f) {
        fseek(f, 0, SEEK_END); long z = ftell(f); fseek(f, 0, SEEK_SET);
        m = malloc((size_t)z + 2); n = (uint32_t)fread(m, 2, (size_t)z / 2, f); fclose(f);
    }
    p.pcm = m; p.pcm_n = n; p.factor = factor; p.mic_falla_en = mic_falla;
    uint8_t *ring = malloc(ring_n);
    vd_init(&c, &ops_posix, &p, &cfg, ring, ring_n);
    useconds_t dormir = (useconds_t)(50000.0 / factor);
    for (int vez = 0; vez < repetir; vez++) {
        uint32_t nivel = 0, prog_malo = 0, ult = 0;
        vd_start(&c);
        uint32_t t0 = ops_posix.now_ms(&p);
        for (;;) {
            vd_step(&c);
            uint8_t e = vd_state(&c);
            if (vd_level(&c) > nivel) nivel = vd_level(&c);
            if (vd_progress(&c) > 100) prog_malo++;
            uint32_t van = ops_posix.now_ms(&p) - t0;
            if (cancelar && van >= (uint32_t)cancelar) { vd_cancel(&c); break; }
            if (e == VD_GRABANDO && p.pcm_pos >= p.pcm_n && !(mic_falla > 0)) vd_stop(&c);
            if (e == VD_LISTO && c.red == 0) break;
            if (e == VD_ERROR) { if (reintentos-- > 0 && vd_retry(&c)) continue; break; }
            if (e == VD_IDLE) break;
            ult = van;
            usleep(dormir);
        }
        uint32_t tn;
        const uint16_t *t = vd_text(&c, &tn);
        printf("{\"estado\":%d,\"error\":%d,\"aperturas\":%u,\"bytes\":%u,\"base\":%u,\"muestras\":%u,\"nivel\":%u,\"prog_malo\":%u,\"ms\":%u,\"texto\":\"",
               vd_state(&c), vd_error(&c), p.aperturas, c.cab, c.base, c.muestras, nivel, prog_malo, ult);
        json_texto(t, tn);
        printf("\"}\n");
        if (volcar && c.base == 0 && c.cab <= ring_n) { FILE *o = fopen(volcar, "wb"); fwrite(ring, 1, c.cab, o); fclose(o); }
    }
    return 0;
}
