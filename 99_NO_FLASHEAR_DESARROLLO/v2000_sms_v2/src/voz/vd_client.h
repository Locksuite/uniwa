#ifndef VD_CLIENT_H
#define VD_CLIENT_H
/* =========================================================================
 * Cliente de dictado VD1: graba, cifra y manda la voz por TCP a un servidor
 * propio y recibe el texto. Protocolo completo en dictado/PROTOCOLO.md.
 *
 * - No bloquea nunca: la UI llama vd_step() cada 50-100 ms.
 * - No depende de ninguna direccion del firmware: red, microfono, reloj y azar
 *   entran por VdOps (asi se prueba igual en PC, en Unicorn y en el telefono).
 * - El audio se manda MIENTRAS se habla y se guarda entero en `ring` hasta tener
 *   el texto: si se corta la red se reanuda desde el ultimo byte confirmado, y si
 *   cae un servidor se manda completo al siguiente. Nada se pierde con la app viva.
 * - Sin libc, cero .data/.bss: todo vive en VdClient y en `ring` (heap del que llama).
 * ========================================================================= */
#include "vd_tipos.h"
#include "vd_adpcm.h"

typedef enum {
    VD_IDLE = 0, VD_GRABANDO = 1, VD_ENVIANDO = 2, VD_TRANSCRIBIENDO = 3, VD_LISTO = 4, VD_ERROR = 5
} VdEstado;

typedef enum {
    VD_ERR_NINGUNO  = 0,
    VD_ERR_RED      = 1,  /* no se llego a ningun servidor en el plazo (el audio sigue: vd_retry) */
    VD_ERR_SERVIDOR = 2,  /* el servidor contesto que no puede (el audio sigue: vd_retry) */
    VD_ERR_SIN_VOZ  = 3,  /* no se escucho nada */
    VD_ERR_MIC      = 4,  /* el microfono no arranco o dejo de dar audio */
    VD_ERR_CLAVE    = 5,  /* la clave del telefono no coincide con la del servidor */
    VD_ERR_LLENO    = 6,  /* aviso, no corta el dictado: se lleno la memoria y se transcribe lo grabado */
    VD_ERR_PERDIDO  = 7   /* el servidor nuevo no tiene el principio y el telefono ya lo solto: hay que repetir */
} VdError;

/* Codecs. Desde VD_CODEC_ARCHIVO, mic_read entrega BYTES de un archivo ya codificado. */
#define VD_CODEC_PCM8K     1u   /* PCM 16 bits, 8 kHz  (16 KB/s) */
#define VD_CODEC_PCM16K    2u   /* PCM 16 bits, 16 kHz (32 KB/s) */
#define VD_CODEC_ADPCM8K   3u   /* IMA ADPCM, 8 kHz    (4 KB/s)  */
#define VD_CODEC_ADPCM16K  4u   /* IMA ADPCM, 16 kHz   (8 KB/s), el recomendado */
#define VD_CODEC_ARCHIVO   16u
#define VD_CODEC_AMR       16u  /* archivo .amr del grabador nativo (el servidor usa ffmpeg) */
#define VD_CODEC_WAV       17u

typedef struct {
    int32_t  (*net_open)(void *u, uint8_t endpoint);              /* empieza a conectar; <0 = error */
    int32_t  (*net_state)(void *u);                               /* 0 conectando, 1 conectado, <0 error */
    int32_t  (*net_send)(void *u, const uint8_t *p, uint32_t n);  /* bytes aceptados, 0 = ahora no, <0 error */
    int32_t  (*net_recv)(void *u, uint8_t *p, uint32_t n);        /* bytes leidos, 0 = nada todavia, <0 cerrado/error */
    void     (*net_close)(void *u);
    int32_t  (*mic_start)(void *u, uint32_t rate);                /* <0 = error */
    int32_t  (*mic_read)(void *u, int16_t *pcm, uint32_t max_muestras); /* muestras leidas, 0 = nada, <0 error */
    void     (*mic_stop)(void *u);
    uint32_t (*now_ms)(void *u);                                  /* reloj monotono; puede dar la vuelta */
    void     (*entropy)(void *u, uint8_t *out, uint32_t n);
} VdOps;

typedef struct {
    uint8_t  device_id[8];
    uint8_t  psk[32];
    uint8_t  n_endpoints;   /* 1..8, se prueban en orden desde el ultimo que anduvo */
    uint8_t  codec;         /* VD_CODEC_*; 0 = ADPCM 16 kHz */
    uint8_t  idioma[2];     /* 'e','s' */
    uint32_t max_ms;        /* tope de grabacion; 0 = 120 s */
    uint32_t plazo_ms;      /* sin ningun avance despues de grabar -> VD_ERROR; 0 = 45 s */
} VdConfig;

#define VD_TEXTO_MAX   2600u                        /* 2 minutos hablando rapido; llega en partes de hasta 640 */
#define VD_CLARO_MAX   1400u                         /* bytes en claro por registro */
#define VD_REG_MAX     (2u + VD_CLARO_MAX + 16u)     /* largo + cifrado + sello */

typedef struct {
    const VdOps *ops;
    void        *u;
    uint8_t     *ring;
    uint32_t     ring_n;
    VdConfig     cfg;

    uint8_t  estado, error, aviso, nivel;
    uint8_t  red, ep, fallas, claves_mal;
    uint8_t  start_env, fin_env, got_pend, forzar;
    uint8_t  cerrado, hay_medio, medio, ultimo_err;
    uint8_t  motivo, parte, huecos, sin_principio; /* sin_principio: un bit por servidor */

    /* audio codificado: posiciones absolutas desde el inicio del dictado */
    uint32_t cab;        /* bytes producidos */
    uint32_t base;       /* primer byte que sigue en ring */
    uint32_t enviado;    /* proximo byte a mandar en esta conexion */
    uint32_t confirmado; /* el servidor actual tiene hasta aca */
    uint32_t muestras;
    uint32_t crc;
    VdAdpcm  enc;
    int32_t  pico;

    uint32_t t_ini, t_mic, t_red, t_prox, t_rx, t_tx, t_ping, t_avance, t_cierre;
    uint32_t sesiones;
    uint32_t n_tx, n_rx;             /* contadores de registro por sentido */
    uint32_t tx_n, tx_off, rx_n;
    uint8_t  k_tx[32], k_rx[32];
    uint8_t  cnonce[16], dict_id[16];
    uint32_t texto_n;
    uint16_t texto[VD_TEXTO_MAX + 2u];
    int16_t  pcm[256];
    uint8_t  tx[VD_REG_MAX + 2u];
    uint8_t  rx[VD_REG_MAX + 2u];
} VdClient;

/* `c` alineado a 4. `ring`: 8 KB por segundo con ADPCM 16 kHz (480 KB = 60 s sin red). */
void     vd_init(VdClient *c, const VdOps *ops, void *u, const VdConfig *cfg, uint8_t *ring, uint32_t ring_size);
uint8_t  vd_start(VdClient *c);    /* 1 = grabando. Descarta el dictado anterior */
void     vd_step(VdClient *c);
void     vd_stop(VdClient *c);     /* fin de la grabacion: termina de mandar y espera el texto */
uint8_t  vd_retry(VdClient *c);    /* insiste con el MISMO audio (tambien si seguia esperando); 0 = no hay audio completo */
void     vd_net_ready(VdClient *c); /* volvio la red del telefono: conectar ya, sin esperar el turno */
void     vd_cancel(VdClient *c);
uint8_t  vd_state(const VdClient *c);
uint8_t  vd_error(const VdClient *c);    /* con estado != VD_ERROR puede dar el aviso VD_ERR_LLENO */
uint8_t  vd_level(const VdClient *c);    /* 0..7 */
uint8_t  vd_progress(const VdClient *c); /* 0..100 del audio ya confirmado por el servidor */
uint8_t  vd_online(const VdClient *c);   /* 1 = conectado y con sesion abierta */
const uint16_t *vd_text(const VdClient *c, uint32_t *len);

#endif
