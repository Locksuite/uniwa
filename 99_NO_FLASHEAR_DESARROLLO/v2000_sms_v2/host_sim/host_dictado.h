#ifndef HOST_DICTADO_H
#define HOST_DICTADO_H
/* Telefono de mentira para src/sms_v2_voice_red.c: microfono por interrupcion, datos moviles, DNS y
 * sockets con las reglas que se vieron en el binario del Stock V05. Los sockets son TCP de verdad.
 * Cada uso indebido de una API (el que en el telefono cuelga o reinicia) se cuenta en `faltas`. */
#include "host_sdk.h"

typedef struct {
    /* que pasa */
    const int16 *pcm; uint32 pcm_n;      /* lo que "se dice"; despues, silencio */
    uint32 pdp_ms;                       /* cuanto tarda en haber datos */
    uint8  pdp_res[2];                   /* resultado por SIM: 0 = bien */
    uint8  pdp_en_el_acto;               /* avisa adentro de Active() */
    uint8  pdp_mudo;                     /* nunca avisa */
    uint8  dns_falta;                    /* cuantas veces contesta "todavia no" */
    uint8  mic_ocupado, mic_sin_play, mic_mudo;
    uint8  apn_vacio;                    /* el perfil elegido no tiene APN */
    uint8  socket_bloqueante;            /* setsockopt falla */
    uint8  sin_red;                      /* connect() se queda esperando y lo conectado no pasa nada */
    uint32 envio_max;                    /* >0: send() acepta de a pocos bytes */
    /* que paso */
    int    faltas;
    char   ultima[160];
    int    activaciones, bajas, conexiones, sockets_abiertos, grabadores_abiertos, dns_consultas;
    uint8  pdp_on, luz_fija;
    uint32 bloques;
    char   apn[40];
} HostDictado;

extern HostDictado g_hd;
void host_dictado_reset(void);
void host_dictado_cortar_datos(void);    /* la red corta la sesion de datos (evento 5) */

#endif
