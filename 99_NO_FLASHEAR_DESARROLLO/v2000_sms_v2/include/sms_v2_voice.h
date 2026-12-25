#ifndef SMS_V2_VOICE_H
#define SMS_V2_VOICE_H

#include "v2000_sdk_strict.h"

/* =========================================================================
 * Dictado por voz en Mensajes ("Hablar y que se escriba")
 *
 * El V2000 no puede transcribir voz por si solo (48 MiB de RAM, un nucleo). El
 * telefono graba y manda el audio por 4G a un servidor de dictado propio, que
 * devuelve el texto. Ver 99_NO_FLASHEAR_DESARROLLO/dictado/.
 *
 * Este modulo es la UI y su maquina de estados. Quien graba y transcribe es un
 * "backend" con funciones que NUNCA bloquean. En la ROM es RED (sms_v2_voice_red.c):
 * mientras no haya un servidor configurado, la opcion explica que falta y no se
 * llama a ninguna API de audio ni de red.
 * ========================================================================= */

#define SMSV2_VOICE_BACKEND_NONE      0   /* ROM real: solo UI, sin llamadas de audio */
#define SMSV2_VOICE_BACKEND_SIMULATED 1   /* solo simulador host: graba/transcribe falso */
#define SMSV2_VOICE_BACKEND_BT_SPP    2   /* reservado: puente Bluetooth */
#define SMSV2_VOICE_BACKEND_RED       3   /* servidor de dictado por 4G (src/sms_v2_voice_red.c) */

#ifndef SMSV2_VOICE_BACKEND
#define SMSV2_VOICE_BACKEND SMSV2_VOICE_BACKEND_NONE
#endif

#if ((SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_BT_SPP) || (SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_RED)) \
    && !defined(SMSV2_VOICE_APIS_VERIFIED) && !defined(V2000_HOST_SIM)
#error "Dictado real: primero verificar en el binario las APIs de audio y red y definir SMSV2_VOICE_APIS_VERIFIED"
#endif

typedef enum {
    VOICE_IDLE         = 0,
    VOICE_UNAVAILABLE  = 1,  /* sin backend: pantalla explicativa */
    VOICE_RECORDING    = 3,
    VOICE_TRANSCRIBING = 4,
    VOICE_ERROR        = 6   /* el audio se conserva: Reintentar no pide volver a hablar */
} SmsV2VoiceState;

typedef enum {
    VOICE_ERR_NONE      = 0,
    VOICE_ERR_NET       = 1, /* sin red o servidor inalcanzable */
    VOICE_ERR_SERVER    = 2, /* el servidor no pudo transcribir */
    VOICE_ERR_NO_SPEECH = 3, /* no se escucho voz */
    VOICE_ERR_MIC       = 4, /* microfono ocupado */
    VOICE_ERR_KEY       = 5, /* el servidor no reconoce la clave de este telefono */
    VOICE_ERR_MEM       = 6, /* no hay memoria para grabar */
    VOICE_ERR_LOST      = 7  /* cambio el servidor y el principio del audio ya no esta: hay que repetir */
} SmsV2VoiceErr;

#define VOICE_POLL_WAIT  0u
#define VOICE_POLL_DONE  1u
#define VOICE_POLL_ERROR 2u

#define VOICE_PROGRESS_SERVER 101u  /* audio entregado: el servidor esta escribiendo */
#define VOICE_PROGRESS_NO_NET 255u  /* sin señal: el backend reintenta solo */

#define SMSV2_VOICE_MAX_DS   1200u /* 120 s maximo por dictado */
#define SMSV2_VOICE_IDLE_DS  450u  /* 45 s sin ningun avance = error (con el audio guardado) */
#define SMSV2_VOICE_AUTO_RETRY 2u  /* reintentos automaticos antes de preguntar */
#define SMSV2_VOICE_NET_DS   6000u /* 10 min esperando señal, con el audio guardado, antes de preguntar */
#define VOICE_ST_GRABA  1u         /* status(): el microfono sigue abierto */
#define VOICE_ST_AVANZA 2u         /* status(): el servidor dio señales de vida desde la ultima vez */
#define SMSV2_VOICE_TEXT_MAX 3200u /* un dictado entero (2 min hablando rapido: 2.400 letras) mas lo que quedo en espera */

/* Contrato del backend: todas las funciones son no bloqueantes. */
typedef struct {
    const char *name;
    uint8  (*available)(void);   /* 1 si se puede dictar (config y APIs listas) */
    uint8  (*start)(void);       /* empieza a capturar el microfono; descarta el audio anterior */
    void   (*tick)(void);        /* cada 100 ms mientras la pantalla de dictado esta abierta */
    uint8  (*status)(void);      /* VOICE_ST_*: el microfono puede cerrarse solo (memoria llena, falla) */
    uint8  (*level)(void);       /* 0..7 para el vumetro */
    uint8  (*stop)(void);        /* corta la grabacion y pide el texto (asincrono) */
    uint8  (*poll)(const wchar **txt, uint16 *len); /* VOICE_POLL_*; con DONE, *txt vale hasta cancel() */
    uint8  (*progress)(void);    /* 0..100 % enviado, VOICE_PROGRESS_SERVER o _NO_NET */
    uint8  (*last_error)(void);  /* SmsV2VoiceErr */
    uint8  (*retry)(void);       /* reenvia el MISMO audio; 0 si no hay audio guardado */
    void   (*cancel)(void);      /* corta todo y descarta el audio */
} SmsV2VoiceBackend;

const SmsV2VoiceBackend *sms_v2_voice_backend(void);
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_RED
const SmsV2VoiceBackend *sms_v2_voice_backend_red(void);
#endif
uint8 sms_v2_voice_ready(void);

/* Configuracion por SMS ("DICTADO1 servidor:puerto CLAVE", ver src/voz/vd_conf.h) */
uint8 sms_v2_voice_cfg_is(const wchar *t, uint16 n);   /* 1 = parece un SMS de configuracion */
/* 1 = valido (y guardado, si guardar = 1). host_out recibe el nombre del servidor */
uint8 sms_v2_voice_cfg_apply(const wchar *t, uint16 n, wchar *host_out, uint16 cap, uint8 guardar);
void sms_v2_open_voice(uint8 target_compose);

#endif /* SMS_V2_VOICE_H */
