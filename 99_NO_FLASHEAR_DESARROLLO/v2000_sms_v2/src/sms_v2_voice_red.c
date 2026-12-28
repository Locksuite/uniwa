#include "sms_v2.h"

/* =========================================================================
 * Dictado por 4G: backend 3 (SMSV2_VOICE_BACKEND_RED) para el Stock V05.
 *
 * Une la pantalla de dictado (sms_v2_voice.c) con el cliente VD1 (src/voz/vd_client.c), que graba,
 * cifra, manda y reintenta solo. Aca estan las tres piezas que dependen del telefono:
 *   - microfono: NULL_CODEC + ARMVB_RECORD, la via del grabador de video nativo, a 16 kHz
 *   - datos moviles (PDP) y sockets TCP sin bloquear
 *   - la configuracion: llega en un SMS (vd_conf.h) y queda guardada en un item NV propio
 *
 * Sin configuracion guardada, available() da 0 y no se llama a NINGUNA API de audio ni de red.
 * Todo corre en la tarea MMI con el timer de 100 ms de la pantalla, salvo mic_isr.
 * Memoria: se pide al empezar a grabar y se devuelve al terminar. Cero .data/.bss.
 * ========================================================================= */
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_RED
#include "voz/vd_client.h"
#include "voz/vd_conf.h"

#define RED_NV_ID        0xC9D0u        /* libre: SMS 0xC380..0xC95B, agenda 0xCB50..0xCF48 */
#define RED_NV_MAGIA     0x31434456u    /* "VDC1" */
#define RED_APP          0x30u          /* identificador propio ante MMIPDP (los nativos usan 1..0x2C) */

#define PCM_CAP          31200u         /* muestras: ~2 s a 16 kHz */
#define PCM_COLA         320u           /* bloque maximo que entrega el driver (siempre fueron 160) */
#define PCM_PARAM        320u           /* zona aparte para el parametro "buffer" de AUDIO_Create */
#define PCM_TOTAL        (PCM_CAP + PCM_COLA + PCM_PARAM)
_Static_assert(PCM_TOTAL * 2u < 64000u, "anillo de microfono");

#define PDP_NO           0u
#define PDP_PIDE         1u
#define PDP_SI           2u

#define CON_NADA         0u
#define CON_ESPERA       1u             /* faltan los datos moviles */
#define CON_DNS          2u
#define CON_ABRE         3u
#define CON_LISTA        4u
#define CON_MAL          5u
#define CON_WS_TX        6u             /* enviando pedido HTTP Upgrade WebSocket */
#define CON_WS_RX        7u             /* esperando respuesta 101 Switching Protocols */

#define WS_TX_CAP        1536u          /* marco binario max 1480 + cabeceras, o pedido Upgrade */
#define WS_RX_CAP        2048u          /* cabeceras 101 + buffer de lectura WS */
#define WS_PAYLOAD_MAX   1480u          /* VD_REG_MAX (1418) cabe entero en un solo marco */

#define SIN_SOCKET       0xFFFFFFFFu
#define ERR_ESPERAR      35             /* EWOULDBLOCK */
#define ERR_EN_CURSO     36             /* EINPROGRESS */
#define ERR_SIN_LUGAR    55             /* ENOBUFS */
#define ERR_YA_CONECTADO 56             /* EISCONN */
#define SO_SIN_BLOQUEO   0x1014u

typedef struct {
    uint32 magia;
    VdConf conf;
    uint32 crc;
} RedNv;
_Static_assert(sizeof(RedNv) == 128u, "RedNv");

typedef struct {
    VdClient c;                 /* primero: necesita alineacion de 4 */
    VdConf   conf;
    uint8   *ring;

    /* microfono */
    uint32   h_rec;
    uint32  *dev;
    uint32   cb_reg;
    int16   *pcm;
    volatile uint32 pcm_w, pcm_r;   /* contadores: escribe la interrupcion, lee la MMI */
    uint32   pcm_pw, pcm_pr;        /* posiciones dentro del anillo */
    volatile uint32 perdidas;
    volatile uint8 mic_on;

    /* datos moviles */
    volatile uint8 pdp;
    volatile uint8 pdp_mal;     /* el ultimo intento fallo o se corto */
    uint8    sim, sims_mal;
    uint8    con, ep, luz, intentos;
    uint8    sim_mal;       /* fallas seguidas con esta SIM: a las 3 se prueba la otra */
    uint32   t_vida;            /* ultimo avance del servidor que ya se le conto a la pantalla */
    volatile uint32 netid;
    uint32   turno;             /* distingue los avisos de una sesion vieja */
    uint32   t_pdp, t_pdp_prox;
    char     apn[36], usuario[36], clave[36];

    /* socket */
    uint32   so;
    uint32   t_dns;
    uint32   ip[VD_CONF_HOSTS]; /* en orden de red; 0 = sin resolver */
    uint32   t_online;

    /* WebSocket RFC 6455 (solo se reserva si algun servidor usa puerto HTTP de Cloudflare) */
    uint8   *ws_mem;            /* WS_TX_CAP (envio) + WS_RX_CAP (recepcion) */
    uint8    ws_on;             /* 1 = la conexion actual usa WebSocket */
    uint8    ws_in_op;
    uint8    ws_in_masked;
    uint8    ws_pong_pend;
    uint8    ws_pong_len;
    uint8    ws_ctrl_pos;
    uint8    ws_in_mask[4];
    uint32   ws_tx_off, ws_tx_len;
    uint32   ws_rx_off, ws_rx_len;
    uint32   ws_in_rem, ws_in_pos;
    uint8    ws_pong[125];
} VoiceRed;

/* Puertos HTTP sin TLS que reenvia el proxy de Cloudflare (y WebSocket sobre HTTP). */
static uint8 es_puerto_ws(uint16 pto) {
    return (pto == 80u || pto == 8080u || pto == 8880u ||
            pto == 2052u || pto == 2082u || pto == 2086u || pto == 2095u) ? 1u : 0u;
}

/* ---------------- Estado en el Runtime ---------------- */
static VoiceRed *red(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    return rt ? (VoiceRed *)rt->voice_red : (VoiceRed *)PNULL;
}

/* ---------------- Configuracion ---------------- */
static uint32 nv_crc(const RedNv *n) { return ~vd_crc32(0xFFFFFFFFu, (const uint8 *)n, (uint32)sizeof(*n) - 4u); }

static uint8 conf_leer(VdConf *o) {
    RedNv n;
    sdk_SCI_MEMCLR(&n, (uint32)sizeof(n));
    if (sdk_EFS_NvRead(RED_NV_ID, (uint16)sizeof(n), &n) != 0u) return 0u;
    if (n.magia != RED_NV_MAGIA || n.crc != nv_crc(&n) || n.conf.n == 0u || n.conf.n > VD_CONF_HOSTS) return 0u;
    sdk_SCI_MEMCPY(o, &n.conf, (uint32)sizeof(*o));
    return 1u;
}

uint8 sms_v2_voice_cfg_is(const wchar *t, uint16 n) { return vd_conf_es(t, n); }

/* Valida el SMS y arma "servidor[:puerto]" (o ambos con " y ") para mostrar. guardar = 1: lo deja activo */
uint8 sms_v2_voice_cfg_apply(const wchar *t, uint16 n, wchar *host_out, uint16 cap, uint8 guardar) {
    RedNv v;
    sdk_SCI_MEMCLR(&v, (uint32)sizeof(v));
    if (!vd_conf_leer(t, n, &v.conf)) return 0u;
    if (host_out && cap > 0u) {
        uint16 pos = 0u;
        for (uint16 k = 0u; k < v.conf.n; k++) {
            if (k > 0u) {
                static const char sep[] = " y ";
                for (uint16 j = 0u; sep[j] && pos + 1u < cap; j++) {
                    host_out[pos++] = (wchar)(uint8)sep[j];
                }
            }
            for (uint16 i = 0u; v.conf.host[k][i] && pos + 1u < cap; i++) {
                host_out[pos++] = (wchar)(uint8)v.conf.host[k][i];
            }
        }
        host_out[pos] = 0u;
    }
    if (!guardar) return 1u;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;
    v.magia = RED_NV_MAGIA;
    v.crc = nv_crc(&v);
    rt->voice_cfg = 0u; /* volver a leerlo de la memoria: si no se guardo, no decir que si */
    if (sdk_EFS_NvWrite(RED_NV_ID, (uint16)sizeof(v), &v, 0u) != 0u) return 0u;
    return sms_v2_voice_ready();
}

/* ---------------- Microfono ----------------
 * Corre en INTERRUPCION, cada 160 muestras (10 ms): copiar, avanzar el indice y nada mas. */
static uint32 mic_isr(uint32 n) {
    SmsV2Runtime *rt = *(SmsV2Runtime * volatile *)SMSV2_RT_PTR_ADDR;
    VoiceRed *r = rt ? (VoiceRed *)rt->voice_red : (VoiceRed *)PNULL;
    if (!r || !r->mic_on || n == 0u || n > PCM_COLA) return 0u;
    uint32 w = r->pcm_w;
    if (w - r->pcm_r + n > PCM_CAP) { r->perdidas += n; return 0u; }
    uint32 p = r->pcm_pw, bytes = 0u;
    ((void (*)(int16 *, int16 *, uint32, uint32 *))r->dev[0x100u / 4u])(&r->pcm[p], (int16 *)PNULL, n, &bytes);
    if (bytes / 2u < n) n = bytes / 2u;
    p += n;
    if (p >= PCM_CAP) { /* lo que paso del final va al principio */
        p -= PCM_CAP;
        for (uint32 i = 0u; i < p; i++) r->pcm[i] = r->pcm[PCM_CAP + i];
    }
    r->pcm_pw = p;
    __asm__ volatile("" ::: "memory");
    r->pcm_w = w + n;
    return 0u;
}

static void o_mic_stop(void *u) { /* mismo orden que el grabador nativo: parar, sacar el aviso, cerrar */
    VoiceRed *r = (VoiceRed *)u;
    r->mic_on = 0u;
    __asm__ volatile("" ::: "memory");
    if (r->h_rec) {
        (void)sdk_AUDIO_Stop(r->h_rec);
        if (r->cb_reg) ((uint32 (*)(uint32))r->dev[0xFCu / 4u])(r->cb_reg);
        (void)sdk_AUDIO_Close(r->h_rec);
    }
    r->h_rec = 0u;
    r->cb_reg = 0u;
}

static int32 o_mic_start(void *u, uint32 hz) {
    VoiceRed *r = (VoiceRed *)u;
    uint32 codec = *V2000_HCODEC_NULL_PTR, hdev = *V2000_HDEV_REC_PTR;
    r->pcm_w = 0u; r->pcm_r = 0u; r->pcm_pw = 0u; r->pcm_pr = 0u; r->perdidas = 0u;
    r->cb_reg = 0u;
    if (!codec || !hdev) return -1;
    r->h_rec = sdk_AUDIO_CreateRec(codec, 0u, hdev, 0u, &r->pcm[PCM_CAP + PCM_COLA], 0x140u, 0u, 0u, 0u);
    if (!r->h_rec) return -1;
    uint32 *obj = sdk_AUDIO_GetObject(r->h_rec);
    r->dev = obj ? sdk_AUDIO_GetDevice(obj[2]) : (uint32 *)PNULL;
    if (!r->dev || !r->dev[0xF8u / 4u] || !r->dev[0xFCu / 4u] || !r->dev[0x100u / 4u]) {
        (void)sdk_AUDIO_Close(r->h_rec);
        r->h_rec = 0u;
        return -1;
    }
    r->mic_on = 1u;
    r->cb_reg = ((uint32 (*)(uint32 (*)(uint32)))r->dev[0xF8u / 4u])(mic_isr);
    if (r->cb_reg) {
        obj[0x238u / 4u] = hz;
        if (sdk_AUDIO_Play(r->h_rec, 0u) == 0u) return 0;
        ((uint32 (*)(uint32))r->dev[0xFCu / 4u])(r->cb_reg);
    }
    r->mic_on = 0u;
    (void)sdk_AUDIO_Close(r->h_rec);
    r->h_rec = 0u;
    r->cb_reg = 0u;
    return -1;
}

static int32 o_mic_read(void *u, int16 *o, uint32 max) {
    VoiceRed *r = (VoiceRed *)u;
    uint32 hay = r->pcm_w - r->pcm_r;
    __asm__ volatile("" ::: "memory");
    if (hay > max) hay = max;
    if (hay > PCM_CAP - r->pcm_pr) hay = PCM_CAP - r->pcm_pr;
    for (uint32 i = 0u; i < hay; i++) o[i] = r->pcm[r->pcm_pr + i];
    r->pcm_pr += hay;
    if (r->pcm_pr >= PCM_CAP) r->pcm_pr = 0u;
    __asm__ volatile("" ::: "memory");
    r->pcm_r += hay;
    return (int32)hay;
}

/* ---------------- Datos moviles ---------------- */
static uint8 campo(char *o, const uint8 *item, uint32 pos, uint32 pos_n) {
    uint32 n = item[pos_n], i = 0u;
    if (n > 31u) n = 31u;
    while (i < n && item[pos + i] > 0x20u && item[pos + i] < 0x7Fu) { o[i] = (char)item[pos + i]; i++; }
    o[i] = '\0';
    return (uint8)i;
}

static uint8 empieza(const char *a, const char *b) { while (*b) { if (*a++ != *b++) return 0u; } return 1u; }

/* APN del perfil elegido en el telefono; si no sirve para internet, el primero de la SIM que sirva */
static uint8 apn_de(VoiceRed *r, uint32 sim) {
    uint32 idx = sdk_PDP_LinkIndex(sim);
    for (uint32 k = 0u; k < 12u; k++) {
        const uint8 *it = sdk_PDP_LinkItem(sim, (k == 0u) ? idx : k - 1u);
        if (!it || !campo(r->apn, it, 0xD7u, 0xF6u)) continue;
        if (empieza(r->apn, "ims") || empieza(r->apn, "blocked") || empieza(r->apn, "blk") || empieza(r->apn, "mms")) continue;
        (void)campo(r->usuario, it, 0x97u, 0xB6u);
        (void)campo(r->clave, it, 0xB7u, 0xD6u);
        return 1u;
    }
    return 0u;
}

/* Aviso de MMIPDP. Puede llegar antes de que Active() vuelva, o tarde, con el dictado ya cerrado */
static void pdp_aviso(const uint32 *m) {
    VoiceRed *r = red();
    if (!r || !m || m[0] != RED_APP || m[4] != r->turno) return;
    if (m[3] == 2u && m[5] == 0u) {
        r->netid = m[1];
        r->pdp = PDP_SI;
        r->pdp_mal = 0u;
    } else {
        r->pdp = PDP_NO;
        r->pdp_mal = 1u;
    }
}

static void pdp_pedir(VoiceRed *r, uint32 t) {
    uint32 info[0x6Cu / 4u];
    SmsV2Runtime *rt = sms_v2_rt();
    if (!sdk_IsSimOk(r->sim) && sdk_IsSimOk(r->sim ^ 1u)) r->sim ^= 1u;
    r->t_pdp = t;
    r->pdp_mal = 0u;
    if (!rt || !apn_de(r, r->sim)) { r->pdp_mal = 1u; return; }
    sdk_SCI_MEMCLR(info, (uint32)sizeof(info));
    info[0] = RED_APP;
    info[1] = (uint32)r->apn;
    info[2] = r->usuario[0] ? (uint32)r->usuario : 0u;
    info[3] = r->clave[0] ? (uint32)r->clave : 0u;
    info[4] = r->sim;
    info[0x54u / 4u] = 3u;                  /* prioridad comun */
    info[0x5Cu / 4u] = (uint32)pdp_aviso;
    r->turno = ++rt->voice_turno;
    info[0x60u / 4u] = r->turno;
    info[0x64u / 4u] = 2u;
    r->pdp = PDP_PIDE;                      /* antes de llamar: el aviso puede llegar adentro */
    if (!sdk_PDP_Active(info) && r->pdp == PDP_PIDE) { r->pdp = PDP_NO; r->pdp_mal = 1u; }
}

static void pdp_soltar(VoiceRed *r) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!r->turno) return;                  /* nunca se pidieron datos */
    if (rt) r->turno = ++rt->voice_turno;   /* lo que avise de aca en mas ya no cuenta */
    (void)sdk_PDP_Deactive(RED_APP);        /* sin sesion no hace nada */
    r->pdp = PDP_NO;
}

static void pdp_paso(VoiceRed *r, uint32 t) {
    if (r->pdp == PDP_SI) {
        r->sims_mal = 0u;
        if (r->intentos < 5u) return;
        r->pdp_mal = 1u;        /* dice que hay datos pero nada conecta: pedirlos de nuevo */
    }
    if (r->pdp == PDP_PIDE) {
        if ((int32)(t - r->t_pdp) < 40000) return;
        r->pdp_mal = 1u;
        r->sim_mal = 2u;        /* 40 s sin respuesta ya es bastante */
    }
    if (r->pdp_mal) { /* esperar un poco. La otra SIM puede cobrar los datos: solo si esta falla tres veces */
        pdp_soltar(r);          /* que MMIPDP no guarde el pedido viejo */
        r->pdp_mal = 0u;
        r->intentos = 0u;
        if (r->con != CON_NADA) r->con = CON_MAL;
        if (r->sims_mal < 5u) r->sims_mal++;
        r->t_pdp_prox = t + 1000u * r->sims_mal;
        if (r->sim_mal < 3u) r->sim_mal++;
        if (r->sim_mal >= 3u && sdk_IsSimOk(r->sim ^ 1u)) { r->sim ^= 1u; r->sim_mal = 0u; }
        return;
    }
    if ((int32)(t - r->t_pdp_prox) >= 0) {
        pdp_pedir(r, t);
        if (r->pdp == PDP_SI) vd_net_ready(&r->c);
    }
}

/* ---------------- Sockets (sin bloquear + WebSocket RFC 6455) ---------------- */
static void o_entropy(void *u, uint8 *o, uint32 n);

static void ws_reset(VoiceRed *r) {
    r->ws_on = 0u;
    r->ws_in_op = 0u;
    r->ws_in_masked = 0u;
    r->ws_pong_pend = 0u;
    r->ws_pong_len = 0u;
    r->ws_ctrl_pos = 0u;
    r->ws_tx_off = 0u;
    r->ws_tx_len = 0u;
    r->ws_rx_off = 0u;
    r->ws_rx_len = 0u;
    r->ws_in_rem = 0u;
    r->ws_in_pos = 0u;
}

static uint32 ws_put(uint8 *dst, uint32 pos, uint32 cap, const char *s) {
    while (*s && pos < cap) dst[pos++] = (uint8)*s++;
    return pos;
}

static uint32 ws_put_u16(uint8 *dst, uint32 pos, uint32 cap, uint16 v) {
    char d[6];
    uint32 n = 0u;
    if (v == 0u) d[n++] = '0';
    while (v > 0u && n < 5u) { d[n++] = (char)('0' + (v % 10u)); v = (uint16)(v / 10u); }
    while (n > 0u && pos < cap) dst[pos++] = (uint8)d[--n];
    return pos;
}

static uint32 ws_put_b64_16(uint8 *dst, uint32 pos, uint32 cap, const uint8 *in) {
    static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (uint32 i = 0u; i < 16u; i += 3u) {
        uint32 a = in[i];
        uint32 b = (i + 1u < 16u) ? in[i + 1u] : 0u;
        uint32 c = (i + 2u < 16u) ? in[i + 2u] : 0u;
        uint32 t = (a << 16) | (b << 8) | c;
        if (pos < cap) dst[pos++] = (uint8)kB64[(t >> 18) & 63u];
        if (pos < cap) dst[pos++] = (uint8)kB64[(t >> 12) & 63u];
        if (pos < cap) dst[pos++] = (i + 1u < 16u) ? (uint8)kB64[(t >> 6) & 63u] : (uint8)'=';
        if (pos < cap) dst[pos++] = (i + 2u < 16u) ? (uint8)kB64[t & 63u] : (uint8)'=';
    }
    return pos;
}

static void ws_build_upgrade(VoiceRed *r) {
    uint8 *tx = r->ws_mem;
    uint8 rnd[16];
    o_entropy(r, rnd, 16u);
    uint32 p = 0u;
    p = ws_put(tx, p, WS_TX_CAP, "GET /vd1 HTTP/1.1\r\nHost: ");
    p = ws_put(tx, p, WS_TX_CAP, r->conf.host[r->ep]);
    if (r->conf.puerto[r->ep] != 80u) {
        p = ws_put(tx, p, WS_TX_CAP, ":");
        p = ws_put_u16(tx, p, WS_TX_CAP, r->conf.puerto[r->ep]);
    }
    p = ws_put(tx, p, WS_TX_CAP, "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ");
    p = ws_put_b64_16(tx, p, WS_TX_CAP, rnd);
    p = ws_put(tx, p, WS_TX_CAP, "\r\nSec-WebSocket-Version: 13\r\n\r\n");
    r->ws_tx_off = 0u;
    r->ws_tx_len = p;
    r->ws_rx_off = 0u;
    r->ws_rx_len = 0u;
}

/* Devuelve 1 si esta bien (quede pendiente o no), -1 si el socket murio. */
static int32 ws_flush_tx(VoiceRed *r) {
    uint8 *tx = r->ws_mem;
    while (r->ws_tx_off < r->ws_tx_len) {
        int32 k = sdk_sock_send(r->so, tx + r->ws_tx_off, r->ws_tx_len - r->ws_tx_off, 0u);
        if (k > 0) {
            r->ws_tx_off += (uint32)k;
        } else if (k == 0) {
            return 1;
        } else {
            int32 e = sdk_sock_errno(r->so);
            if (e == ERR_ESPERAR || e == ERR_EN_CURSO || e == ERR_SIN_LUGAR) return 1;
            return -1;
        }
    }
    r->ws_tx_off = 0u;
    r->ws_tx_len = 0u;
    if (r->ws_pong_pend && r->con == CON_LISTA) {
        uint8 mask[4];
        uint32 plen = r->ws_pong_len;
        if (plen > 125u) plen = 125u;
        o_entropy(r, mask, 4u);
        tx[0] = 0x8Au; /* FIN + Pong */
        tx[1] = (uint8)(0x80u | plen);
        for (uint32 i = 0u; i < 4u; i++) tx[2u + i] = mask[i];
        for (uint32 i = 0u; i < plen; i++) tx[6u + i] = (uint8)(r->ws_pong[i] ^ mask[i & 3u]);
        r->ws_tx_off = 0u;
        r->ws_tx_len = 6u + plen;
        r->ws_pong_pend = 0u;
        while (r->ws_tx_off < r->ws_tx_len) {
            int32 k = sdk_sock_send(r->so, tx + r->ws_tx_off, r->ws_tx_len - r->ws_tx_off, 0u);
            if (k > 0) r->ws_tx_off += (uint32)k;
            else if (k == 0) return 1;
            else {
                int32 e = sdk_sock_errno(r->so);
                if (e == ERR_ESPERAR || e == ERR_EN_CURSO || e == ERR_SIN_LUGAR) return 1;
                return -1;
            }
        }
        r->ws_tx_off = 0u;
        r->ws_tx_len = 0u;
    }
    return 1;
}

static uint8 ws_is_101(const uint8 *b, uint32 n) {
    if (n < 12u) return 0u;
    if (b[0] != 'H' || b[1] != 'T' || b[2] != 'T' || b[3] != 'P' || b[4] != '/' || b[5] != '1' || b[6] != '.') return 0u;
    uint32 i = 7u;
    while (i < n && b[i] != ' ' && b[i] != '\r' && b[i] != '\n') i++;
    while (i < n && b[i] == ' ') i++;
    if (i + 3u > n) return 0u;
    if (b[i] != '1' || b[i + 1u] != '0' || b[i + 2u] != '1') return 0u;
    if (i + 3u < n && b[i + 3u] != ' ' && b[i + 3u] != '\r' && b[i + 3u] != '\n') return 0u;
    return 1u;
}

static void o_net_close(void *u) {
    VoiceRed *r = (VoiceRed *)u;
    if (r->so != SIN_SOCKET) (void)sdk_sock_close(r->so);
    r->so = SIN_SOCKET;
    r->con = CON_NADA;
    ws_reset(r);
}

static int32 o_net_open(void *u, uint8 ep) {
    VoiceRed *r = (VoiceRed *)u;
    o_net_close(u);
    r->ep = (ep < r->conf.n) ? ep : 0u;
    r->con = CON_ESPERA;
    if (r->pdp == PDP_SI && r->intentos < 200u) r->intentos++; /* conexiones seguidas sin exito */
    return 0;
}

static uint32 dns(VoiceRed *r, uint32 t) { /* 0 = todavia no */
    uint8 b[4];
    uint32 ip = 0u;
    if (vd_conf_ipv4(r->conf.host[r->ep], b)) {
        sdk_SCI_MEMCPY(&ip, b, 4u);
        return ip;
    }
    if (r->ip[r->ep]) return r->ip[r->ep];
    /* Una consulta por paso, sin esperar la respuesta (el resolvedor lleva sus propios tiempos). La funcion
     * publica espera hasta 10 s adentro: congelaba las teclas y se perdia lo que se decia. */
    if ((int32)(t - r->t_dns) < 0) return 0u;
    r->t_dns = t + 150u;
    int32 err = 1;
    const uint8 *he = sdk_dns_consulta(r->conf.host[r->ep], 2u, sdk_dns_netif(r->netid), &err, PNULL);
    if (!he || err != 0) return 0u;
    const uint8 * const *lista = *(const uint8 * const * const *)(he + 0x18u);
    if (!lista || !lista[0]) return 0u;
    for (uint32 i = 0u; i < 4u; i++) b[i] = lista[0][i];
    sdk_SCI_MEMCPY(&ip, b, 4u);
    r->ip[r->ep] = ip;
    return ip;
}

static int32 ws_step_handshake(VoiceRed *r) {
    uint8 *rx = r->ws_mem + WS_TX_CAP;
    if (r->con == CON_WS_TX) {
        if (ws_flush_tx(r) < 0) { r->con = CON_MAL; return -1; }
        if (r->ws_tx_off < r->ws_tx_len) return 0;
        r->con = CON_WS_RX;
    }
    if (r->con == CON_WS_RX) {
        while (r->ws_rx_len < WS_RX_CAP) {
            int32 k = sdk_sock_recv(r->so, rx + r->ws_rx_len, WS_RX_CAP - r->ws_rx_len, 0u);
            if (k > 0) {
                r->ws_rx_len += (uint32)k;
            } else if (k == 0) {
                r->con = CON_MAL;
                return -1;
            } else {
                int32 e = sdk_sock_errno(r->so);
                if (e == ERR_ESPERAR || e == ERR_EN_CURSO) break;
                r->con = CON_MAL;
                return -1;
            }
        }
        for (uint32 i = 0u; i + 3u < r->ws_rx_len; i++) {
            if (rx[i] == '\r' && rx[i + 1u] == '\n' && rx[i + 2u] == '\r' && rx[i + 3u] == '\n') {
                if (!ws_is_101(rx, i)) { r->con = CON_MAL; return -1; }
                uint32 end = i + 4u;
                uint32 rem = r->ws_rx_len - end;
                for (uint32 j = 0u; j < rem; j++) rx[j] = rx[end + j];
                r->ws_rx_off = 0u;
                r->ws_rx_len = rem;
                r->con = CON_LISTA;
                return 1;
            }
        }
        if (r->ws_rx_len >= WS_RX_CAP) { r->con = CON_MAL; return -1; }
        return 0;
    }
    return -1;
}

static int32 o_net_state(void *u) {
    VoiceRed *r = (VoiceRed *)u;
    uint32 t = sdk_GetTickMs();
    if (r->con == CON_LISTA) return 1;
    if (r->con == CON_MAL || r->con == CON_NADA) return -1;
    if (r->con == CON_WS_TX || r->con == CON_WS_RX) return ws_step_handshake(r);
    if (r->pdp != PDP_SI) return 0;
    if (r->con == CON_ESPERA) { r->con = CON_DNS; r->t_dns = t; }
    if (r->con == CON_DNS) {
        if (!dns(r, t)) return 0;
        r->so = sdk_sock_socket(2u, 1u, 0u, r->netid);
        if (r->so == SIN_SOCKET) { r->con = CON_MAL; return -1; }
        /* Si no queda en modo "sin bloquear", no usarlo: connect() congelaria el telefono */
        if (sdk_sock_setsockopt(r->so, SO_SIN_BLOQUEO, PNULL) != 0) { o_net_close(u); r->con = CON_MAL; return -1; }
        r->con = CON_ABRE;
    }
    uint32 sa[4] = { 0u, 0u, 0u, 0u };
    uint32 pto = r->conf.puerto[r->ep];
    sa[0] = 2u | ((((pto & 0xFFu) << 8) | (pto >> 8)) << 16); /* familia, puerto en orden de red */
    sa[1] = dns(r, t);
    if (!sa[1]) { r->con = CON_DNS; return 0; }
    int32 rc = sdk_sock_connect(r->so, sa, 16u);
    int32 e = (rc == 0) ? 0 : sdk_sock_errno(r->so);
    if (rc == 0 || e == ERR_YA_CONECTADO) {
        if (es_puerto_ws((uint16)pto) && r->ws_mem) {
            r->ws_on = 1u;
            ws_build_upgrade(r);
            r->con = CON_WS_TX;
            return ws_step_handshake(r);
        }
        r->con = CON_LISTA;
        return 1;
    }
    if (e == ERR_EN_CURSO || e == ERR_ESPERAR) return 0;
    r->ip[r->ep] = 0u; /* pudo cambiar: preguntar de nuevo */
    r->con = CON_MAL;
    return -1;
}

static int32 o_net_send(void *u, const uint8 *p, uint32 n) {
    VoiceRed *r = (VoiceRed *)u;
    if (r->con != CON_LISTA) return -1;
    if (!r->ws_on) {
        int32 k = sdk_sock_send(r->so, p, n, 0u);
        if (k >= 0) return k;
        int32 e = sdk_sock_errno(r->so);
        return (e == ERR_ESPERAR || e == ERR_EN_CURSO || e == ERR_SIN_LUGAR) ? 0 : -1;
    }
    if (ws_flush_tx(r) < 0) return -1;
    if (r->ws_tx_off < r->ws_tx_len) return 0;
    if (n == 0u) return 0;
    uint32 chunk = (n > WS_PAYLOAD_MAX) ? WS_PAYLOAD_MAX : n;
    uint8 *tx = r->ws_mem;
    uint8 mask[4];
    o_entropy(r, mask, 4u);
    uint32 hdr = 0u;
    tx[hdr++] = 0x82u; /* FIN + Binary */
    if (chunk < 126u) {
        tx[hdr++] = (uint8)(0x80u | chunk);
    } else {
        tx[hdr++] = 0xFEu; /* masked + 16-bit extended length */
        tx[hdr++] = (uint8)(chunk >> 8);
        tx[hdr++] = (uint8)(chunk & 0xFFu);
    }
    for (uint32 i = 0u; i < 4u; i++) tx[hdr++] = mask[i];
    for (uint32 i = 0u; i < chunk; i++) tx[hdr + i] = (uint8)(p[i] ^ mask[i & 3u]);
    r->ws_tx_off = 0u;
    r->ws_tx_len = hdr + chunk;
    if (ws_flush_tx(r) < 0) return -1;
    return (int32)chunk;
}

static void ws_rx_compact(VoiceRed *r) {
    uint8 *rx = r->ws_mem + WS_TX_CAP;
    if (r->ws_rx_off == 0u) return;
    uint32 rem = r->ws_rx_len - r->ws_rx_off;
    for (uint32 i = 0u; i < rem; i++) rx[i] = rx[r->ws_rx_off + i];
    r->ws_rx_off = 0u;
    r->ws_rx_len = rem;
}

static int32 ws_rx_fill(VoiceRed *r) {
    uint8 *rx = r->ws_mem + WS_TX_CAP;
    ws_rx_compact(r);
    if (r->ws_rx_len >= WS_RX_CAP) return 0;
    int32 k = sdk_sock_recv(r->so, rx + r->ws_rx_len, WS_RX_CAP - r->ws_rx_len, 0u);
    if (k > 0) { r->ws_rx_len += (uint32)k; return k; }
    if (k == 0) return -1;
    int32 e = sdk_sock_errno(r->so);
    return (e == ERR_ESPERAR || e == ERR_EN_CURSO) ? 0 : -1;
}

static int32 o_net_recv(void *u, uint8 *p, uint32 n) {
    VoiceRed *r = (VoiceRed *)u;
    if (r->con != CON_LISTA) return -1;
    if (!r->ws_on) {
        int32 k = sdk_sock_recv(r->so, p, n, 0u);
        if (k > 0) return k;
        if (k == 0) return -1; /* el servidor cerro */
        int32 e = sdk_sock_errno(r->so);
        return (e == ERR_ESPERAR || e == ERR_EN_CURSO) ? 0 : -1;
    }
    if (ws_flush_tx(r) < 0) return -1;
    uint8 *rx = r->ws_mem + WS_TX_CAP;
    uint32 got = 0u;
    int32 sock_err = 0;
    while (got < n) {
        if (r->ws_in_rem > 0u) {
            if (r->ws_rx_off >= r->ws_rx_len) {
                int32 f = ws_rx_fill(r);
                if (f < 0) { sock_err = -1; break; }
                if (f == 0) break;
            }
            uint32 avail = r->ws_rx_len - r->ws_rx_off;
            uint32 take = (avail < r->ws_in_rem) ? avail : r->ws_in_rem;
            if (r->ws_in_op == 0u || r->ws_in_op == 1u || r->ws_in_op == 2u) {
                if (take > n - got) take = n - got;
                for (uint32 i = 0u; i < take; i++) {
                    uint8 b = rx[r->ws_rx_off + i];
                    if (r->ws_in_masked) b = (uint8)(b ^ r->ws_in_mask[(r->ws_in_pos + i) & 3u]);
                    p[got + i] = b;
                }
                got += take;
            } else if (r->ws_in_op == 9u) {
                for (uint32 i = 0u; i < take; i++) {
                    uint8 b = rx[r->ws_rx_off + i];
                    if (r->ws_in_masked) b = (uint8)(b ^ r->ws_in_mask[(r->ws_in_pos + i) & 3u]);
                    if (r->ws_ctrl_pos < 125u) r->ws_pong[r->ws_ctrl_pos++] = b;
                }
                if (r->ws_in_rem == take) {
                    r->ws_pong_len = r->ws_ctrl_pos;
                    r->ws_pong_pend = 1u;
                    (void)ws_flush_tx(r);
                }
            } else if (r->ws_in_op == 8u) {
                sock_err = -1;
                r->ws_rx_off += take;
                r->ws_in_rem -= take;
                break;
            }
            r->ws_rx_off += take;
            r->ws_in_pos += take;
            r->ws_in_rem -= take;
            continue;
        }
        /* Leer cabecera de un nuevo marco WS */
        uint32 avail = r->ws_rx_len - r->ws_rx_off;
        if (avail < 14u) {
            int32 f = ws_rx_fill(r);
            if (f < 0) sock_err = -1;
            avail = r->ws_rx_len - r->ws_rx_off;
        }
        if (avail < 2u) break;
        const uint8 *h = rx + r->ws_rx_off;
        uint8 op = (uint8)(h[0] & 0x0Fu);
        uint8 masked = (uint8)((h[1] >> 7) & 1u);
        uint32 len7 = (uint32)(h[1] & 0x7Fu);
        uint32 hdr = 2u + ((len7 == 126u) ? 2u : ((len7 == 127u) ? 8u : 0u)) + (masked ? 4u : 0u);
        if (avail < hdr) break;
        uint32 plen = len7;
        uint32 mp = 2u;
        if (len7 == 126u) {
            plen = ((uint32)h[2] << 8) | (uint32)h[3];
            mp = 4u;
        } else if (len7 == 127u) {
            if (h[2] || h[3] || h[4] || h[5]) { sock_err = -1; break; }
            plen = ((uint32)h[6] << 24) | ((uint32)h[7] << 16) | ((uint32)h[8] << 8) | (uint32)h[9];
            mp = 10u;
        }
        if (masked) {
            for (uint32 i = 0u; i < 4u; i++) r->ws_in_mask[i] = h[mp + i];
        }
        r->ws_rx_off += hdr;
        r->ws_in_op = op;
        r->ws_in_masked = masked;
        r->ws_in_rem = plen;
        r->ws_in_pos = 0u;
        r->ws_ctrl_pos = 0u;
        if (plen == 0u) {
            if (op == 9u) { r->ws_pong_len = 0u; r->ws_pong_pend = 1u; (void)ws_flush_tx(r); }
            else if (op == 8u) { sock_err = -1; break; }
        }
    }
    if (got > 0u) return (int32)got;
    return sock_err ? -1 : 0;
}

/* ---------------- Reloj y azar ---------------- */
static uint32 o_now(void *u) { (void)u; return sdk_GetTickMs(); }

/* No hace falta azar perfecto: el cliente lo pasa por un PRF con la clave, y las claves de cada
 * conexion llevan ademas 16 bytes al azar del servidor. Alcanza con que no se repita. */
static void o_entropy(void *u, uint8 *o, uint32 n) {
    VoiceRed *r = (VoiceRed *)u;
    SmsV2Runtime *rt = sms_v2_rt();
    uint32 h = sdk_GetTickMs() ^ (sms_v2_now_rtc() * 0x9E3779B1u) ^ (rt ? (++rt->voice_turno << 20) : 0u);
    for (uint32 i = 0u; i < 64u; i++) h = ((h << 5) | (h >> 27)) ^ (uint16)r->pcm[(r->pcm_pw + PCM_CAP - 64u + i) % PCM_CAP];
    for (uint32 i = 0u; i < n; i++) {
        h ^= h << 13; h ^= h >> 17; h ^= h << 5;
        if (h == 0u) h = 0x6D2B79F5u;
        o[i] = (uint8)(h >> 24);
    }
}

static const VdOps g_ops_v05 = {
    o_net_open, o_net_state, o_net_send, o_net_recv, o_net_close, o_mic_start, o_mic_read, o_mic_stop, o_now, o_entropy
};

/* ---------------- Memoria ---------------- */
static uint8 *pedir_ring(uint32 *n) {
    static const uint16 kb[] = { 480u, 320u, 240u, 160u, 96u }; /* 480 KB = 60 s de voz sin señal */
    for (uint32 i = 0u; i < sizeof(kb) / sizeof(kb[0]); i++) {
        uint32 b = (uint32)kb[i] * 1024u;
        uint8 *p = (uint8 *)sdk_SCI_ALLOCA(b, __FILE__, __LINE__);
        if (!p) continue;
        /* Que quede lugar para el resto del telefono: hay codigo nativo que se reinicia sin memoria */
        void *resto = sdk_SCI_ALLOCA(256u * 1024u, __FILE__, __LINE__);
        if (resto) {
            sdk_SCI_FREE(resto, __FILE__, __LINE__);
            *n = b;
            return p;
        }
        sdk_SCI_FREE(p, __FILE__, __LINE__);
    }
    return (uint8 *)PNULL;
}

/* on = 1: la pantalla no se apaga (al apagarse se bloquea, y el bloqueo corta la grabacion) */
static void luz(VoiceRed *r, uint8 on) {
    if (r->luz == on) return;
    r->luz = on;
    sdk_AllowTurnOffBackLight(on ? 0u : 1u);
}

static void soltar(SmsV2Runtime *rt) {
    VoiceRed *r = (VoiceRed *)rt->voice_red;
    if (!r) return;
    if (r->c.ops) vd_cancel(&r->c);     /* para el microfono y cierra el socket */
    pdp_soltar(r);
    luz(r, 0u);
    rt->voice_red = PNULL;              /* desde aca ni la interrupcion ni MMIPDP lo ven */
    if (r->ws_mem) sdk_SCI_FREE(r->ws_mem, __FILE__, __LINE__);
    if (r->ring) sdk_SCI_FREE(r->ring, __FILE__, __LINE__);
    if (r->pcm) sdk_SCI_FREE(r->pcm, __FILE__, __LINE__);
    sdk_SCI_MEMCLR(r, (uint32)sizeof(*r)); /* lleva la clave */
    sdk_SCI_FREE(r, __FILE__, __LINE__);
}

/* ---------------- Contrato con la pantalla ---------------- */
static uint8 b_available(void) { /* se llama en cada dibujo: la memoria NV se lee una sola vez */
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;
    if (rt->voice_cfg == 0u) {
        VdConf c;
        rt->voice_cfg = conf_leer(&c) ? 2u : 1u;
    }
    return (rt->voice_cfg == 2u) ? 1u : 0u;
}

static uint8 b_start(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;
    soltar(rt);
    rt->voice_red_err = VOICE_ERR_MEM;
    VoiceRed *r = (VoiceRed *)sdk_SCI_ALLOCA((uint32)sizeof(VoiceRed), __FILE__, __LINE__);
    if (!r) return 0u;
    sdk_SCI_MEMCLR(r, (uint32)sizeof(*r));
    r->so = SIN_SOCKET;
    rt->voice_red = r;
    uint32 ring_n = 0u;
    uint32 pcm_b = PCM_TOTAL * 2u;
    r->pcm = (int16 *)sdk_SCI_ALLOCA(pcm_b, __FILE__, __LINE__);
    r->ring = r->pcm ? pedir_ring(&ring_n) : (uint8 *)PNULL;
    if (!r->ring) { soltar(rt); return 0u; }
    sdk_SCI_MEMCLR(r->pcm, pcm_b);
    if (!conf_leer(&r->conf)) { rt->voice_cfg = 1u; soltar(rt); rt->voice_red_err = VOICE_ERR_KEY; return 0u; }
    uint8 usa_ws = 0u;
    for (uint8 i = 0u; i < r->conf.n && i < VD_CONF_HOSTS; i++) {
        if (es_puerto_ws(r->conf.puerto[i])) usa_ws = 1u;
    }
    if (usa_ws) {
        r->ws_mem = (uint8 *)sdk_SCI_ALLOCA(WS_TX_CAP + WS_RX_CAP, __FILE__, __LINE__);
        if (!r->ws_mem) { soltar(rt); return 0u; }
    }

    VdConfig k;
    sdk_SCI_MEMCLR(&k, (uint32)sizeof(k));
    vd_conf_claves(&r->conf, k.device_id, k.psk);
    k.n_endpoints = r->conf.n;
    k.codec = (uint8)VD_CODEC_ADPCM16K;
    k.idioma[0] = 'e'; k.idioma[1] = 's';
    k.max_ms = SMSV2_VOICE_MAX_DS * 100u + 2000u; /* corta la pantalla; esto es la red de seguridad */
    k.plazo_ms = SMSV2_VOICE_IDLE_DS * 100u + 15000u;
    vd_init(&r->c, &g_ops_v05, r, &k, r->ring, ring_n);
    sdk_SCI_MEMCLR(&k, (uint32)sizeof(k));

    uint32 t = sdk_GetTickMs();
    r->sim = rt->voice_sim & 1u;
    r->t_pdp_prox = t;
    r->t_online = t;
    if (!vd_start(&r->c)) { soltar(rt); rt->voice_red_err = VOICE_ERR_MIC; return 0u; }
    luz(r, 1u);
    rt->voice_red_err = VOICE_ERR_NONE;
    return 1u;
}

static uint8 err_de(uint8 e) {
    switch (e) {
        case VD_ERR_RED:     return VOICE_ERR_NET;
        case VD_ERR_SIN_VOZ: return VOICE_ERR_NO_SPEECH;
        case VD_ERR_MIC:     return VOICE_ERR_MIC;
        case VD_ERR_CLAVE:   return VOICE_ERR_KEY;
        case VD_ERR_PERDIDO: return VOICE_ERR_LOST;
        default:             return VOICE_ERR_SERVER;
    }
}

static void b_tick(void) {
    VoiceRed *r = red();
    if (!r) return;
    uint32 t = sdk_GetTickMs();
    uint8 antes = r->pdp, e = vd_state(&r->c);
    if (e == VD_GRABANDO || e == VD_ENVIANDO || e == VD_TRANSCRIBIENDO) pdp_paso(r, t);
    if (antes != PDP_SI && r->pdp == PDP_SI) vd_net_ready(&r->c);
    vd_step(&r->c);
    if (vd_online(&r->c)) {
        if ((int32)(t - r->c.t_rx) < 8000) r->t_online = t;
        r->intentos = 0u;
        r->sim_mal = 0u;
        sms_v2_rt()->voice_sim = r->sim; /* esta SIM tiene datos: empezar por ella la proxima vez */
    }
    /* Mientras se habla, y mientras se espera un texto que esta por llegar. Sin señal o con un error en
     * pantalla no se gasta bateria: el audio ya esta guardado y sigue solo con la pantalla apagada. */
    e = vd_state(&r->c);
    luz(r, (e == VD_GRABANDO || ((e == VD_ENVIANDO || e == VD_TRANSCRIBIENDO) && (int32)(t - r->t_online) < 20000)) ? 1u : 0u);
}

static uint8 b_status(void) {
    VoiceRed *r = red();
    if (!r) return 0u;
    uint8 s = (vd_state(&r->c) == VD_GRABANDO) ? VOICE_ST_GRABA : 0u;
    if (r->c.t_avance != r->t_vida) { r->t_vida = r->c.t_avance; s |= VOICE_ST_AVANZA; }
    return s;
}

static uint8 b_level(void) { VoiceRed *r = red(); return r ? vd_level(&r->c) : 0u; }

static uint8 b_stop(void) {
    VoiceRed *r = red();
    if (!r) return 0u;
    vd_stop(&r->c);
    r->t_online = sdk_GetTickMs(); /* la primera conexion puede tardar: no decir "sin señal" enseguida */
    if (vd_state(&r->c) != VD_ERROR) return 1u;
    sms_v2_rt()->voice_red_err = err_de(vd_error(&r->c));
    return 0u;
}

static uint8 b_poll(const wchar **txt, uint16 *len) {
    SmsV2Runtime *rt = sms_v2_rt();
    VoiceRed *r = red();
    *txt = PNULL; *len = 0u;
    if (!r) return VOICE_POLL_ERROR;
    uint8 e = vd_state(&r->c);
    if (e == VD_LISTO) {
        uint32 n = 0u;
        *txt = (const wchar *)vd_text(&r->c, &n);
        *len = (uint16)n;
        vd_step(&r->c); /* avisar al servidor que ya puede borrarlo */
        return VOICE_POLL_DONE;
    }
    if (e != VD_ERROR) return VOICE_POLL_WAIT;
    rt->voice_red_err = err_de(vd_error(&r->c));
    luz(r, 0u);
    return VOICE_POLL_ERROR;
}

static uint8 b_progress(void) {
    VoiceRed *r = red();
    if (!r) return 0u;
    uint32 t = sdk_GetTickMs();
    /* Sin conexion, o conectado pero sin que llegue nada: el servidor habla al menos cada 5 s */
    if (vd_online(&r->c) ? ((int32)(t - r->c.t_rx) > 8000) : ((int32)(t - r->t_online) > 5000)) return VOICE_PROGRESS_NO_NET;
    return (vd_state(&r->c) == VD_TRANSCRIBIENDO) ? VOICE_PROGRESS_SERVER : vd_progress(&r->c);
}

static uint8 b_last_error(void) { SmsV2Runtime *rt = sms_v2_rt(); return rt ? rt->voice_red_err : (uint8)VOICE_ERR_SERVER; }

static uint8 b_retry(void) {
    VoiceRed *r = red();
    if (!r || !vd_retry(&r->c)) return 0u;
    r->sims_mal = 0u;
    r->sim_mal = 0u;
    r->t_online = sdk_GetTickMs();
    if (r->pdp == PDP_NO) r->t_pdp_prox = r->t_online;
    return 1u;
}

static void b_cancel(void) { SmsV2Runtime *rt = sms_v2_rt(); if (rt) soltar(rt); }

static const SmsV2VoiceBackend g_voice_red = {
    "red", b_available, b_start, b_tick, b_status, b_level, b_stop, b_poll, b_progress, b_last_error, b_retry, b_cancel
};

const SmsV2VoiceBackend *sms_v2_voice_backend_red(void) { return &g_voice_red; }

#else
uint8 sms_v2_voice_cfg_is(const wchar *t, uint16 n) { (void)t; (void)n; return 0u; }
uint8 sms_v2_voice_cfg_apply(const wchar *t, uint16 n, wchar *host_out, uint16 cap, uint8 guardar) {
    (void)t; (void)n; (void)host_out; (void)cap; (void)guardar;
    return 0u;
}
#endif
