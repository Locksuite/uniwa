#ifndef SMS_V2_VOICE_H
#define SMS_V2_VOICE_H

#include "v2000_sdk_strict.h"

/* =========================================================================
 * Dictado por voz en Mensajes ("Hablar y que se escriba")
 *
 * El V2000 NO puede transcribir voz por si solo: 48 MiB de RAM, 1 nucleo
 * Cortex-A7 sin NEON (ARCHIVO_MAESTRO 4.5: Vosk/Whisper/Gboard necesitan
 * 100-300 MB). La transcripcion la hace otro equipo:
 *   - BT SPP -> app compañera en un Android cercano (0 datos), o
 *   - 4G -> servidor propio de STT (TLS 1.2, IP en lista blanca).
 *
 * Este modulo separa la UI (lista y probada en simulador) del "backend"
 * que graba y transcribe. Ninguna API de audio/BT/red de Stock V05 esta en
 * mocor_abi_catalog.json todavia, asi que en la ROM real el backend por
 * defecto es NONE: la opcion aparece y explica que falta, sin llamar a
 * ninguna direccion sin verificar (regla AGENTS.md).
 * ========================================================================= */

#define SMSV2_VOICE_BACKEND_NONE      0   /* ROM real: solo UI, sin llamadas de audio */
#define SMSV2_VOICE_BACKEND_SIMULATED 1   /* solo simulador host: graba/transcribe falso */
#define SMSV2_VOICE_BACKEND_BT_SPP    2   /* futuro: requiere APIs verificadas (ver voice_api_probe.py) */

#ifndef SMSV2_VOICE_BACKEND
#define SMSV2_VOICE_BACKEND SMSV2_VOICE_BACKEND_NONE
#endif

#if (SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_BT_SPP) && !defined(SMSV2_VOICE_APIS_VERIFIED)
#error "Backend BT SPP: primero verificar las APIs con voice_api_probe.py y definir SMSV2_VOICE_APIS_VERIFIED"
#endif

typedef enum {
    VOICE_IDLE         = 0,
    VOICE_UNAVAILABLE  = 1,  /* backend NONE o sin puente: pantalla explicativa */
    VOICE_READY        = 2,  /* "Pulsa OK y habla" */
    VOICE_RECORDING    = 3,
    VOICE_TRANSCRIBING = 4,
    VOICE_DONE         = 5,  /* texto listo: OK lo inserta */
    VOICE_ERROR        = 6
} SmsV2VoiceState;

#define SMSV2_VOICE_MAX_DS   300u  /* 30 s maximo por dictado */
#define SMSV2_VOICE_TEXT_MAX 160u

/* Contrato del backend: todas las funciones son no bloqueantes. */
typedef struct {
    const char *name;
    uint8  (*available)(void);                 /* 1 si hay puente/servidor listo */
    uint8  (*start)(void);                     /* empieza a capturar micro */
    uint8  (*level)(void);                     /* 0..7 para el vumetro */
    uint8  (*stop_and_transcribe)(void);       /* corta y pide el texto (asincrono) */
    uint8  (*poll_result)(wchar *out, uint16 cap, uint16 *len_out); /* 1 = listo, 2 = error */
    void   (*cancel)(void);
} SmsV2VoiceBackend;

const SmsV2VoiceBackend *sms_v2_voice_backend(void);
void sms_v2_open_voice(uint8 target_compose);

#endif /* SMS_V2_VOICE_H */
