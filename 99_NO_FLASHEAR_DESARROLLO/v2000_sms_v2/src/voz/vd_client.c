#include "vd_client.h"
#include "vd_crypto.h"

/* Mensajes (primer byte del texto en claro de cada registro) */
#define M_START     0x01u
#define M_AUDIO     0x02u
#define M_FIN       0x03u
#define M_CANCEL    0x04u
#define M_GOT       0x05u
#define M_PING      0x06u
#define M_READY     0x81u
#define M_START_OK  0x82u
#define M_ACK       0x83u
#define M_ESTADO    0x84u
#define M_RESULT    0x85u
#define M_ERROR     0x86u
#define M_PONG      0x87u

#define E_SIN_VOZ   1u
#define E_MOTORES   2u
#define E_PROTOCOLO 3u
#define E_CRC       4u

/* Estado de la conexion */
#define R_OFF       0u
#define R_CONECTA   1u
#define R_HELLO     2u   /* HELLO mandado, falta el nonce del servidor */
#define R_READY     3u   /* claves listas, falta el primer registro (prueba que el servidor tiene la clave) */
#define R_INICIO    4u   /* falta START_OK */
#define R_FLUJO     5u

#define T_CONECTAR  10000u
#define T_SALUDO    10000u
#define T_SILENCIO  15000u
#define T_PING      5000u
#define T_MIC       3000u
#define T_DESPEDIDA 3000u
#define T_JUNTAR    200u
#define AUDIO_REG   1024u
#define AUDIO_MIN   512u

/* Con signo: `desde` puede ser unos ms POSTERIOR a `ahora` (se anoto mas tarde en el mismo paso) y el
 * reloj de 32 bits puede dar la vuelta; ninguna de las dos cosas debe parecer un plazo vencido. */
static uint8_t paso(uint32_t ahora, uint32_t desde, uint32_t ms) { return ((int32_t)(ahora - desde) >= (int32_t)ms) ? 1u : 0u; }
static uint32_t ahora(const VdClient *c) { return c->ops->now_ms(c->u); }
static uint32_t rate_de(uint8_t codec) { return (codec == VD_CODEC_PCM8K || codec == VD_CODEC_ADPCM8K) ? 8000u : 16000u; }

static uint32_t crc_byte(uint32_t crc, uint8_t b) {
    crc ^= b;
    for (uint32_t i = 0u; i < 8u; i++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    return crc;
}

/* Id de dictado y nonce de conexion: PRF con la clave sobre azar + contador, para que sigan
 * siendo distintos aunque la fuente de azar del telefono sea mala. */
static void azar_prf(VdClient *c, uint8_t out[32]) {
    uint8_t e[16];
    vd_cero(e, 16u);
    c->ops->entropy(c->u, e, 16u);
    c->sesiones++;
    uint32_t v = vd_rd32(e + 12) ^ (c->sesiones * 0x9E3779B1u);
    vd_wr32(e + 12, v);
    v = vd_rd32(e + 8) ^ ahora(c);
    vd_wr32(e + 8, v);
    vd_hchacha20(c->cfg.psk, e, out);
}

/* ---------------- Audio -> ring ---------------- */
static uint8_t hay_lugar(VdClient *c, uint32_t n) {
    if (c->cab - c->base + n <= c->ring_n) return 1u;
    /* Lleno: recien ahora soltar lo que el servidor ya confirmo, y solo lo justo */
    uint32_t falta = c->cab - c->base + n - c->ring_n;
    if (c->confirmado < c->base || c->confirmado - c->base < falta) return 0u;
    c->base += falta;
    return 1u;
}

static void poner(VdClient *c, uint8_t b) {
    c->ring[c->cab % c->ring_n] = b;
    c->cab++;
    c->crc = crc_byte(c->crc, b);
}

static void cerrar_audio(VdClient *c) {
    if (c->cerrado) return;
    c->ops->mic_stop(c->u);
    if (c->hay_medio) { /* el lugar se reservo con la primera mitad */
        poner(c, c->medio);
        c->hay_medio = 0u;
    }
    c->cerrado = 1u;
    c->nivel = 0u;
    c->t_avance = ahora(c);
    c->t_cierre = c->t_avance;
}

static void red_cerrar(VdClient *c) {
    if (c->red != R_OFF) c->ops->net_close(c->u);
    c->red = R_OFF;
    c->tx_n = 0u; c->tx_off = 0u; c->rx_n = 0u;
    vd_cero(c->k_tx, 32u);
    vd_cero(c->k_rx, 32u);
}

static void a_error(VdClient *c, uint8_t err) {
    red_cerrar(c);
    c->estado = VD_ERROR;
    c->error = err;
}

static void terminar_grabacion(VdClient *c) {
    cerrar_audio(c);
    uint32_t minimo = (c->cfg.codec >= VD_CODEC_ARCHIVO) ? 0u : rate_de(c->cfg.codec) / 4u;
    if (c->cab == 0u || c->muestras < minimo) {
        a_error(c, (c->aviso == VD_ERR_MIC) ? VD_ERR_MIC : VD_ERR_SIN_VOZ);
        return;
    }
    c->estado = VD_ENVIANDO;
}

static uint8_t nivel_de(int32_t pico) {
    uint8_t n = 0u;
    int32_t u = 300;
    while (n < 7u && pico >= u) { n++; u += u + (u >> 2); } /* x2,25 por escalon: 300 .. 38k */
    return n;
}

static void mic_bombear(VdClient *c, uint32_t t) {
    uint8_t codec = c->cfg.codec;
    c->pico = 0;
    uint8_t hubo = 0u;
    for (uint32_t vuelta = 0u; vuelta < 16u; vuelta++) {
        int32_t r = c->ops->mic_read(c->u, c->pcm, 256u);
        if (r < 0) {
            c->aviso = VD_ERR_MIC;
            terminar_grabacion(c);
            return;
        }
        if (r == 0) break;
        hubo = 1u;
        if (codec >= VD_CODEC_ARCHIVO) {
            const uint8_t *b = (const uint8_t *)c->pcm;
            if (r > 512) r = 512;
            if (!hay_lugar(c, (uint32_t)r)) { c->aviso = VD_ERR_LLENO; terminar_grabacion(c); return; }
            for (int32_t i = 0; i < r; i++) poner(c, b[i]);
            continue;
        }
        if (r > 256) r = 256;
        for (int32_t i = 0; i < r; i++) {
            int32_t s = c->pcm[i];
            int32_t a = (s < 0) ? -s : s;
            if (a > c->pico) c->pico = a;
            if (codec == VD_CODEC_PCM8K || codec == VD_CODEC_PCM16K) {
                if (!hay_lugar(c, 2u)) { c->aviso = VD_ERR_LLENO; terminar_grabacion(c); return; }
                poner(c, (uint8_t)((uint32_t)s & 0xFFu));
                poner(c, (uint8_t)(((uint32_t)s >> 8) & 0xFFu));
            } else if (!c->hay_medio) {
                if (!hay_lugar(c, 1u)) { c->aviso = VD_ERR_LLENO; terminar_grabacion(c); return; }
                c->medio = (uint8_t)vd_adpcm_codificar(&c->enc, s);
                c->hay_medio = 1u;
            } else {
                poner(c, (uint8_t)(c->medio | (vd_adpcm_codificar(&c->enc, s) << 4)));
                c->hay_medio = 0u;
            }
            c->muestras++;
        }
    }
    if (hubo) {
        c->t_mic = t;
        c->nivel = nivel_de(c->pico);
    } else if (paso(t, c->t_mic, T_MIC)) {
        c->aviso = VD_ERR_MIC;
        terminar_grabacion(c);
        return;
    }
    if (paso(t, c->t_ini, c->cfg.max_ms)) terminar_grabacion(c);
}

/* ---------------- Red ---------------- */
static void red_falla(VdClient *c, uint32_t t, uint8_t motivo) {
    red_cerrar(c);
    c->ultimo_err = motivo;
    if (motivo == VD_ERR_CLAVE) { if (c->claves_mal < 255u) c->claves_mal++; }
    else c->claves_mal = 0u;
    /* "No tengo el principio": solo cuenta si lo dicen TODOS. Uno que no contesta puede volver con el audio. */
    uint8_t n = c->cfg.n_endpoints, yo = (uint8_t)(1u << c->ep);
    if (motivo != VD_ERR_PERDIDO) { c->sin_principio &= (uint8_t)~yo; c->huecos = 0u; }
    else {
        c->sin_principio |= yo;
        if (c->sin_principio == (uint8_t)((1u << n) - 1u)) { c->sin_principio = 0u; c->huecos++; }
    }
    c->ep = (uint8_t)((c->ep + 1u) % n);
    if (c->fallas < 250u) c->fallas++;
    uint32_t espera = 100u;
    if (c->fallas % n == 0u) { /* ya se probaron todos: espera creciente, 0,5 s .. 8 s */
        uint32_t k = c->fallas / n - 1u;
        espera = 500u << ((k > 4u) ? 4u : k);
        uint8_t j = 0u;
        c->ops->entropy(c->u, &j, 1u);
        espera += j;
    }
    c->t_prox = t + espera;
    /* Todos los servidores rechazaron la clave dos veces: reintentar no lo va a arreglar */
    if (c->claves_mal >= 2u * n && c->estado != VD_GRABANDO) a_error(c, VD_ERR_CLAVE);
    /* Ninguno tiene el principio del audio y aca ya no esta: insistir no puede salir bien. Avisar ya,
     * aunque siga hablando: lo que diga tampoco serviria. */
    if (c->huecos >= 2u) { cerrar_audio(c); a_error(c, VD_ERR_PERDIDO); }
}

static void sellar(VdClient *c, uint32_t n) { /* c->tx[2..2+n) en claro -> registro listo */
    uint8_t nonce[12];
    vd_cero(nonce, 12u);
    vd_wr32(nonce + 4, c->n_tx++);
    vd_wr16(c->tx, n + 16u);
    vd_aead_cifrar(c->k_tx, nonce, c->tx, 2u, c->tx + 2, n, c->tx + 2u + n);
    c->tx_n = 2u + n + 16u;
    c->tx_off = 0u;
}

/* Arma el proximo registro si hay algo para decir. 1 = hay algo para mandar */
static uint8_t armar(VdClient *c, uint32_t t) {
    uint8_t *m = c->tx + 2;
    if (c->red == R_INICIO) {
        if (c->start_env) return 0u;
        m[0] = (uint8_t)M_START;
        vd_copiar(m + 1, c->dict_id, 16u);
        m[17] = c->cfg.codec;
        m[18] = c->forzar;
        m[19] = c->cfg.idioma[0];
        m[20] = c->cfg.idioma[1];
        c->start_env = 1u;
        sellar(c, 21u);
        return 1u;
    }
    if (c->red != R_FLUJO) return 0u;
    if (c->got_pend) {
        m[0] = (uint8_t)M_GOT;
        c->got_pend = 0u;
        sellar(c, 1u);
        return 1u;
    }
    if (c->estado == VD_LISTO) return 0u;
    uint32_t pend = c->cab - c->enviado;
    if (pend > 0u && (pend >= AUDIO_MIN || c->cerrado || paso(t, c->t_tx, T_JUNTAR))) {
        uint32_t k = (pend < AUDIO_REG) ? pend : AUDIO_REG;
        m[0] = (uint8_t)M_AUDIO;
        vd_wr32(m + 1, c->enviado);
        for (uint32_t i = 0u; i < k; i++) m[5u + i] = c->ring[(c->enviado + i) % c->ring_n];
        c->enviado += k;
        c->t_tx = t;
        sellar(c, 5u + k);
        return 1u;
    }
    if (c->cerrado && pend == 0u && !c->fin_env) {
        m[0] = (uint8_t)M_FIN;
        vd_wr32(m + 1, c->cab);
        vd_wr32(m + 5, c->crc ^ 0xFFFFFFFFu);
        vd_wr32(m + 9, c->muestras);
        c->fin_env = 1u;
        sellar(c, 13u);
        return 1u;
    }
    if (paso(t, c->t_rx, T_PING) && paso(t, c->t_ping, T_PING)) {
        m[0] = (uint8_t)M_PING;
        c->t_ping = t;
        sellar(c, 1u);
        return 1u;
    }
    return 0u;
}

/* 0 = la conexion ya no sirve */
static uint8_t procesar(VdClient *c, const uint8_t *m, uint32_t n, uint32_t t) {
    if (c->red == R_READY) {
        if (m[0] != M_READY) return 0u;
        c->red = R_INICIO;
        c->t_red = t;
        return 1u;
    }
    switch (m[0]) {
        case M_START_OK: {
            if (n < 6u || c->red != R_INICIO) return 0u;
            uint32_t tiene = vd_rd32(m + 1);
            /* base: ya no tengo lo que a este servidor le falta. cab: dice tener de mas. */
            if (tiene < c->base) { c->motivo = VD_ERR_PERDIDO; return 0u; }
            if (tiene > c->cab) return 0u;
            c->enviado = tiene;
            c->confirmado = tiene;
            c->fin_env = 0u;
            c->parte = 0u;
            c->texto_n = 0u; c->texto[0] = 0u;
            c->red = R_FLUJO;
            c->huecos = 0u; c->sin_principio = 0u;
            c->fallas = 0u;
            c->claves_mal = 0u;
            c->t_avance = t;
            return 1u;
        }
        case M_ACK: {
            if (n < 5u || c->red != R_FLUJO) return 0u;
            uint32_t tiene = vd_rd32(m + 1);
            if (tiene > c->enviado) return 0u;
            if (tiene > c->confirmado) { c->confirmado = tiene; c->t_avance = t; }
            return 1u;
        }
        case M_ESTADO:
            if (c->estado == VD_ENVIANDO && c->fin_env) c->estado = VD_TRANSCRIBIENDO;
            c->t_avance = t;
            return 1u;
        case M_RESULT: {
            if (n < 5u || c->red != R_FLUJO) return 0u;
            if (c->estado != VD_ENVIANDO && c->estado != VD_TRANSCRIBIENDO) return 1u;
            /* El texto largo llega en partes, en orden. Si se corta a la mitad, en la proxima conexion
             * el servidor empieza otra vez por la parte 0. */
            uint8_t partes = m[2] ? m[2] : 1u;
            uint32_t k = vd_rd16(m + 3);
            if (m[1] == 0u) { c->parte = 0u; c->texto_n = 0u; c->texto[0] = 0u; }
            if (m[1] != c->parte || c->parte >= partes) return 0u;
            if (k > VD_TEXTO_MAX - c->texto_n || n < 5u + 2u * k) return 0u;
            for (uint32_t i = 0u; i < k; i++) c->texto[c->texto_n + i] = (uint16_t)vd_rd16(m + 5u + 2u * i);
            c->texto_n += k;
            c->texto[c->texto_n] = 0u;
            c->parte++;
            c->t_avance = t;
            if (c->parte < partes) return 1u;
            c->confirmado = c->cab;
            c->estado = VD_LISTO;
            c->error = VD_ERR_NINGUNO;
            c->got_pend = 1u;
            return 1u;
        }
        case M_ERROR: {
            if (n < 3u) return 0u;
            if (c->estado != VD_ENVIANDO && c->estado != VD_TRANSCRIBIENDO) return (m[2] != 0u) ? 0u : 1u;
            if (m[1] == E_SIN_VOZ) { a_error(c, VD_ERR_SIN_VOZ); return 1u; }
            if (m[2] != 0u) { c->motivo = VD_ERR_SERVIDOR; return 0u; } /* probar otro servidor */
            a_error(c, VD_ERR_SERVIDOR);
            return 1u;
        }
        case M_PONG:
            return 1u;
        default:
            return 1u; /* mensaje de una version futura: ignorar */
    }
}

static void red_abrir(VdClient *c, uint32_t t) {
    c->tx_n = 0u; c->tx_off = 0u; c->rx_n = 0u;
    c->n_tx = 0u; c->n_rx = 0u;
    c->start_env = 0u;
    c->t_red = t;
    c->red = R_CONECTA;
    if (c->ops->net_open(c->u, c->ep) < 0) red_falla(c, t, VD_ERR_RED);
}

static void mandar_hello(VdClient *c, uint32_t t) {
    uint8_t r[32];
    azar_prf(c, r);
    vd_copiar(c->cnonce, r, 16u);
    c->tx[0] = 'V'; c->tx[1] = 'D'; c->tx[2] = '1'; c->tx[3] = 1u;
    vd_copiar(c->tx + 4, c->cfg.device_id, 8u);
    vd_copiar(c->tx + 12, c->cnonce, 16u);
    c->tx_n = 28u;
    c->tx_off = 0u;
    c->red = R_HELLO;
    c->t_red = t;
    c->t_rx = t;
    c->t_ping = t;
}

static void derivar(VdClient *c, const uint8_t snonce[16]) {
    uint8_t k[32], e[16];
    vd_cero(e, 16u);
    e[0] = 'V'; e[1] = 'D'; e[2] = '1'; e[3] = 1u;
    vd_copiar(e + 8, c->cfg.device_id, 8u);
    vd_hchacha20(c->cfg.psk, e, k);
    vd_hchacha20(k, c->cnonce, k);
    vd_hchacha20(k, snonce, k);
    vd_cero(e, 16u);
    e[0] = 'c'; e[1] = '2'; e[2] = 's';
    vd_hchacha20(k, e, c->k_tx);
    e[0] = 's'; e[2] = 'c';
    vd_hchacha20(k, e, c->k_rx);
    vd_cero(k, 32u);
}

/* Consume lo que haya completo en rx. 0 = cortar la conexion (motivo en *err) */
static uint8_t consumir(VdClient *c, uint32_t t, uint8_t *err) {
    uint32_t p = 0u;
    uint8_t ok = 1u;
    while (ok) {
        uint32_t hay = c->rx_n - p;
        uint8_t *b = c->rx + p;
        if (c->red == R_HELLO) {
            if (hay < 20u) break;
            if (b[0] != 'V' || b[1] != 'D' || b[2] != '1' || b[3] != 1u) { ok = 0u; break; }
            derivar(c, b + 4);
            c->red = R_READY;
            c->t_red = t;
            p += 20u;
            continue;
        }
        if (hay < 2u) break;
        uint32_t n = vd_rd16(b);
        if (n < 17u || n > VD_REG_MAX - 2u) { ok = 0u; break; }
        if (hay < 2u + n) break;
        uint8_t nonce[12];
        vd_cero(nonce, 12u);
        vd_wr32(nonce + 4, c->n_rx);
        if (!vd_aead_descifrar(c->k_rx, nonce, b, 2u, b + 2, n - 16u, b + 2u + (n - 16u))) {
            if (c->red == R_READY) *err = VD_ERR_CLAVE;
            ok = 0u;
            break;
        }
        c->n_rx++;
        p += 2u + n;
        ok = procesar(c, b + 2, n - 16u, t);
        if (c->red == R_OFF) return 1u; /* a_error ya cerro todo */
    }
    if (p > 0u) {
        for (uint32_t i = p; i < c->rx_n; i++) c->rx[i - p] = c->rx[i];
        c->rx_n -= p;
    }
    if (!ok && c->motivo != VD_ERR_NINGUNO) *err = c->motivo;
    c->motivo = VD_ERR_NINGUNO;
    return ok;
}

static void red_bombear(VdClient *c, uint32_t t) {
    uint8_t quiere = (c->estado == VD_GRABANDO || c->estado == VD_ENVIANDO || c->estado == VD_TRANSCRIBIENDO) ? 1u : 0u;
    if (c->red == R_OFF) {
        if (quiere && (int32_t)(t - c->t_prox) >= 0) red_abrir(c, t);
        return;
    }
    if (c->red == R_CONECTA) {
        int32_t s = c->ops->net_state(c->u);
        if (s < 0 || (s == 0 && paso(t, c->t_red, T_CONECTAR))) { red_falla(c, t, VD_ERR_RED); return; }
        if (s == 0) return;
        mandar_hello(c, t);
    }

    /* Leer */
    for (uint32_t i = 0u; i < 8u; i++) {
        uint32_t lugar = VD_REG_MAX - c->rx_n;
        int32_t r = c->ops->net_recv(c->u, c->rx + c->rx_n, lugar);
        if (r < 0 || (uint32_t)r > lugar) { red_falla(c, t, VD_ERR_RED); return; }
        if (r == 0) break;
        c->rx_n += (uint32_t)r;
        c->t_rx = t;
        uint8_t err = VD_ERR_RED;
        if (!consumir(c, t, &err)) { red_falla(c, t, err); return; }
        if (c->red == R_OFF) return;
    }

    /* Escribir: hasta 12 registros por paso */
    for (uint32_t i = 0u; i < 12u; i++) {
        if (c->tx_off >= c->tx_n && !armar(c, t)) break;
        int32_t r = c->ops->net_send(c->u, c->tx + c->tx_off, c->tx_n - c->tx_off);
        if (r < 0 || (uint32_t)r > c->tx_n - c->tx_off) { red_falla(c, t, VD_ERR_RED); return; }
        c->tx_off += (uint32_t)r;
        if (c->tx_off < c->tx_n) break; /* la red no acepta mas por ahora */
    }

    if (c->estado == VD_LISTO) { /* despedida: avisar que el texto llego y colgar */
        if ((!c->got_pend && c->tx_off >= c->tx_n) || paso(t, c->t_avance, T_DESPEDIDA)) red_cerrar(c);
        return;
    }
    if (c->red == R_FLUJO) {
        if (paso(t, c->t_rx, T_SILENCIO)) red_falla(c, t, VD_ERR_RED);
        else if (c->estado == VD_ENVIANDO && c->fin_env && c->confirmado == c->cab) c->estado = VD_TRANSCRIBIENDO;
    } else if (paso(t, c->t_red, T_SALUDO)) {
        red_falla(c, t, VD_ERR_RED);
    }
}

/* ---------------- API ---------------- */
void vd_init(VdClient *c, const VdOps *ops, void *u, const VdConfig *cfg, uint8_t *ring, uint32_t ring_size) {
    vd_cero((uint8_t *)c, (uint32_t)sizeof(*c));
    c->ops = ops;
    c->u = u;
    vd_copiar((uint8_t *)&c->cfg, (const uint8_t *)cfg, (uint32_t)sizeof(*cfg));
    if (c->cfg.n_endpoints == 0u) c->cfg.n_endpoints = 1u;
    if (c->cfg.n_endpoints > 8u) c->cfg.n_endpoints = 8u;
    if (c->cfg.codec == 0u) c->cfg.codec = VD_CODEC_ADPCM16K;
    if (c->cfg.idioma[0] == 0u) { c->cfg.idioma[0] = 'e'; c->cfg.idioma[1] = 's'; }
    if (c->cfg.max_ms == 0u) c->cfg.max_ms = 120000u;
    if (c->cfg.plazo_ms == 0u) c->cfg.plazo_ms = 45000u;
    c->ring = ring;
    c->ring_n = ring_size;
}

uint8_t vd_start(VdClient *c) {
    if (!c->ring || c->ring_n < 1024u) return 0u;
    if (c->estado != VD_IDLE) vd_cancel(c);
    uint8_t r[32];
    azar_prf(c, r);
    vd_copiar(c->dict_id, r, 16u);
    uint32_t t = ahora(c);
    c->cab = 0u; c->base = 0u; c->enviado = 0u; c->confirmado = 0u;
    c->muestras = 0u; c->crc = 0xFFFFFFFFu;
    c->cerrado = 0u; c->hay_medio = 0u; c->fin_env = 0u; c->got_pend = 0u; c->forzar = 0u;
    c->error = VD_ERR_NINGUNO; c->aviso = VD_ERR_NINGUNO; c->ultimo_err = VD_ERR_NINGUNO;
    c->fallas = 0u; c->claves_mal = 0u; c->huecos = 0u; c->sin_principio = 0u; c->nivel = 0u; c->pico = 0;
    c->texto_n = 0u; c->texto[0] = 0u;
    vd_adpcm_init(&c->enc);
    c->t_ini = t; c->t_mic = t; c->t_prox = t; c->t_avance = t; c->t_tx = t;
    if (c->ops->mic_start(c->u, rate_de(c->cfg.codec)) < 0) {
        c->cerrado = 1u;
        a_error(c, VD_ERR_MIC);
        return 0u;
    }
    c->estado = VD_GRABANDO;
    return 1u;
}

void vd_step(VdClient *c) {
    if (c->estado == VD_IDLE || c->estado == VD_ERROR) return;
    if (c->estado == VD_LISTO && c->red == R_OFF) return;
    uint32_t t = ahora(c);
    if (c->estado == VD_GRABANDO) mic_bombear(c, t);
    if (c->estado == VD_ERROR) return;
    red_bombear(c, t);
    /* Sin avance en plazo_ms, o 4 veces eso en total aunque el servidor siga diciendo "un momento" */
    if ((c->estado == VD_ENVIANDO || c->estado == VD_TRANSCRIBIENDO) &&
        (paso(t, c->t_avance, c->cfg.plazo_ms) || paso(t, c->t_cierre, 4u * c->cfg.plazo_ms))) {
        uint8_t e = VD_ERR_RED;
        if (c->claves_mal > 0u) e = VD_ERR_CLAVE;
        else if (c->ultimo_err == VD_ERR_SERVIDOR || c->estado == VD_TRANSCRIBIENDO) e = VD_ERR_SERVIDOR;
        a_error(c, e);
    }
}

void vd_stop(VdClient *c) {
    /* Todo lo que quedo en el microfono: si el telefono estuvo trabado pueden ser 2 s, y cada vuelta
     * saca 256 ms. Con tope, porque mientras tanto sigue entrando audio. */
    for (uint32_t i = 0u; i < 12u && c->estado == VD_GRABANDO; i++) {
        uint32_t antes = c->cab;
        mic_bombear(c, ahora(c));
        if (c->cab == antes) break;
    }
    if (c->estado == VD_GRABANDO) terminar_grabacion(c);
}

uint8_t vd_retry(VdClient *c) {
    if (!c->cerrado || c->cab == 0u) return 0u;
    if (c->estado == VD_ENVIANDO || c->estado == VD_TRANSCRIBIENDO) {
        /* Seguia esperando: empezar de cero con otra conexion. El servidor no repite el trabajo hecho */
        red_cerrar(c);
        c->estado = VD_ERROR;
        c->error = VD_ERR_NINGUNO;
    }
    if (c->estado != VD_ERROR) return 0u;
    if (c->error == VD_ERR_PERDIDO) return 0u;
    if (c->error == VD_ERR_MIC && c->muestras == 0u && c->cfg.codec < VD_CODEC_ARCHIVO) return 0u;
    uint32_t t = ahora(c);
    if (c->error == VD_ERR_SIN_VOZ) c->forzar = 1u; /* insistir = transcribir igual, aunque parezca silencio */
    c->fin_env = 0u;
    c->fallas = 0u;
    c->claves_mal = 0u;
    c->ultimo_err = VD_ERR_NINGUNO;
    c->error = VD_ERR_NINGUNO;
    c->t_prox = t;
    c->t_avance = t;
    c->t_cierre = t;
    c->estado = VD_ENVIANDO;
    return 1u;
}

void vd_cancel(VdClient *c) {
    if (c->estado == VD_GRABANDO && !c->cerrado) {
        c->ops->mic_stop(c->u);
        c->cerrado = 1u;
    }
    /* Mejor esfuerzo: avisar al servidor para que borre el audio ya; si no, vence solo */
    if (c->red == R_FLUJO && c->estado != VD_LISTO && c->tx_off >= c->tx_n) {
        c->tx[2] = (uint8_t)M_CANCEL;
        sellar(c, 1u);
        (void)c->ops->net_send(c->u, c->tx, c->tx_n);
    }
    red_cerrar(c);
    c->estado = VD_IDLE;
    c->error = VD_ERR_NINGUNO;
    c->aviso = VD_ERR_NINGUNO;
    c->nivel = 0u;
    c->cab = 0u; c->base = 0u; c->enviado = 0u; c->confirmado = 0u;
    c->texto_n = 0u; c->texto[0] = 0u;
}

void vd_net_ready(VdClient *c) {
    c->fallas = 0u;
    if (c->red == R_OFF) c->t_prox = ahora(c);
}

uint8_t vd_state(const VdClient *c) { return c->estado; }
uint8_t vd_error(const VdClient *c) { return (c->estado == VD_ERROR) ? c->error : c->aviso; }
uint8_t vd_level(const VdClient *c) { return c->nivel; }
uint8_t vd_online(const VdClient *c) { return (c->red == R_FLUJO) ? 1u : 0u; }

uint8_t vd_progress(const VdClient *c) {
    if (c->estado == VD_TRANSCRIBIENDO || c->estado == VD_LISTO) return 100u;
    if (c->cab == 0u) return 0u;
    uint32_t a = c->confirmado, b = c->cab;
    while (b > 0x01000000u) { a >>= 1; b >>= 1; }
    uint32_t p = (a * 100u) / b;
    return (uint8_t)((p > 100u) ? 100u : p);
}

const uint16_t *vd_text(const VdClient *c, uint32_t *len) {
    uint32_t n = (c->estado == VD_LISTO) ? c->texto_n : 0u; /* a medio llegar no se muestra */
    if (len) *len = n;
    return (n > 0u) ? c->texto : c->texto + c->texto_n;
}
