#ifndef SMS_V2_H
#define SMS_V2_H

#include "nokia_ui.h"
#include "sms_v2_voice.h"

/* =========================================================================
 * Nokia Series 30+ (2020-2024) Threaded SMS Architecture for UNIWA V2000
 * Zero .data / zero .bss compliant. Persistent state lives inside NV[17]
 * tail (bytes 756..799) & runtime pointer sits at 0x81AD0890.
 * ========================================================================= */

/* Window IDs in safe unused module 0x3E (s_win_id_name_arr[0x3E] == NULL -> no OOB read) */
#define WIN_SMSV2_LIST     0x003E0001u
#define WIN_SMSV2_OPTIONS  0x003E0002u
#define WIN_SMSV2_THREAD   0x003E0003u
#define WIN_SMSV2_COMPOSE  0x003E0004u
#define WIN_SMSV2_SETTINGS 0x003E0005u
#define WIN_SMSV2_DIALOG   0x003E0006u
#define WIN_SMSV2_VOICE    0x003E0007u

#define WIN_ID_SMSV2_LIST     MMI_WIN_ID(WIN_SMSV2_LIST)
#define WIN_ID_SMSV2_OPTIONS  MMI_WIN_ID(WIN_SMSV2_OPTIONS)
#define WIN_ID_SMSV2_THREAD   MMI_WIN_ID(WIN_SMSV2_THREAD)
#define WIN_ID_SMSV2_COMPOSE  MMI_WIN_ID(WIN_SMSV2_COMPOSE)
#define WIN_ID_SMSV2_SETTINGS MMI_WIN_ID(WIN_SMSV2_SETTINGS)
#define WIN_ID_SMSV2_DIALOG   MMI_WIN_ID(WIN_SMSV2_DIALOG)
#define WIN_ID_SMSV2_VOICE    MMI_WIN_ID(WIN_SMSV2_VOICE)

/* Control IDs in safe unused module 0x3E */
#define CTRL_SMSV2_THREAD_EDIT  0x003E0010u
#define CTRL_SMSV2_COMPOSE_TO   0x003E0011u
#define CTRL_SMSV2_COMPOSE_BODY 0x003E0012u
#define CTRL_SMSV2_SEARCH_EDIT  0x003E0013u

/* Native & custom user events dispatched to WinProcs */
#define MSG_SMSV2_READ_DONE    0x0107u
#define MSG_SMSV2_CHAT_REFRESH 0x0108u
#define MSG_SMSV2_REFRESH      0xE901u
#define MSG_SMSV2_SEND_DONE    0xE902u
#define MSG_SMSV2_PB_PICKED    0xE903u
#define MSG_SMSV2_SIM_PICKED   0xE904u
#define MSG_SMSV2_VOICE_TEXT   0xE905u  /* texto dictado listo para insertar (param = len) */

/* Atajo de dictado con texto ya escrito: mantener '#' (MSG_KEYLONG_HASH de v2000_sdk.h).
 * No se usa la tecla central larga: KEYDOWN_WEB llega primero y ya habria enviado el SMS. */

/* Fixed Screen Geometry (240x320) respecting native 18px Nokia StatusBar (y=0..17) */
#define UI_STATUS_H NOKIA_STATUS_H
#define UI_HDR_Y0   NOKIA_HDR_Y0
#define UI_HDR_H    NOKIA_HDR_H
#define UI_BODY_Y0  NOKIA_BODY_Y0
#define UI_BODY_H   NOKIA_BODY_H
#define UI_BODY_Y1  NOKIA_BODY_Y1
#define UI_SK_Y0    NOKIA_SK_Y0
#define UI_SK_H     NOKIA_SK_H
#define UI_ROW_H    NOKIA_ROW_H

/* NV_SMS[17] Memory Layout:
 * [0..749]   1500 nibbles (4-bit state per ME record)
 * [750..751] reserved alignment
 * [752..755] g_rt pointer (0x81AD0890) zeroed unconditionally on cold boot
 * [756..799] SmsV2PersistNv (44 bytes persistent prefs & monotonic seq)
 */
#define SMSV2_RT_PTR_ADDR   0x81AD0890u
#define SMSV2_PERSIST_ADDR  0x81AD0894u

#define SMSV2_PERSIST_MAGIC 0x53563231u /* 'SV21' */
#define SMSV2_RTC_TAG_MAGIC 0x5254u     /* 'RT' in NV[0xC380+id] +0xc8..+0xc9 */

/* --- Capacidad "1500 en hilo" (v3) ---
 * Indice compacto de TODOS los SMS (1500 ME + 200 SIM + 60 margen = 1760, igual que
 * MMISMS_InitOrderList) y hasta 200 conversaciones. En RAM solo se decodifica una
 * ventana de SMSV2_WIN_MSGS mensajes del hilo abierto; al subir/bajar se pagina. */
#define SMSV2_INDEX_MAX       1760u
#define SMSV2_MAX_THREADS     200u
#define SMSV2_HASH_SLOTS      512u      /* potencia de 2, > 2 x SMSV2_MAX_THREADS */
#define SMSV2_WIN_MSGS        20u       /* mensajes decodificados en RAM (ventana) */
#define SMSV2_PAGE_MSGS       12u       /* paso de paginacion (solapa 8) */
#define SMSV2_MAX_THREAD_MSGS SMSV2_WIN_MSGS
#define SMSV2_MAX_MSG_CHARS   320u      /* Tope de escritura/envio (319 car. utiles) */
#define SMSV2_BODY_CHARS      640u      /* Tope de lectura por mensaje (4 partes GSM-7) */
#define SMSV2_WRAP_LINES      44u       /* renglones por burbuja (640 car. en fuente grande) */
#define SMSV2_MAX_DRAFTS      18u
#define SMSV2_DRAFT_CHARS     SMSV2_MAX_MSG_CHARS /* un borrador nunca recorta lo escrito */
#define SMSV2_NUM_MAX         32u
#define SMSV2_KEY_MAX         24u

typedef enum {
    SIM_PREF_ASK = 0,
    SIM_PREF_1   = 1,
    SIM_PREF_2   = 2,
    SIM_PREF_SAME_ORIG = 3
} SmsV2SimPref;

typedef enum {
    FONT_SZ_SMALL  = 0,
    FONT_SZ_NORMAL = 1,
    FONT_SZ_LARGE  = 2
} SmsV2FontSize;

typedef enum {
    IN_MODE_T9  = 0,
    IN_MODE_Abc = 1,
    IN_MODE_abc = 2,
    IN_MODE_ABC = 3,
    IN_MODE_123 = 4
} SmsV2InputMode;

/* 44-byte persistent config packed at NV[17]+756 (0x81AD0894) */
typedef struct __attribute__((packed)) {
    uint32 magic;            /* +0x00 */
    uint16 version;          /* +0x04 */
    uint16 seq_counter;      /* +0x06: monotonic seq for 4G VoLTE tie-break */
    uint8  font_size;        /* +0x08: 0=Small,1=Normal,2=Large */
    uint8  pref_sim;         /* +0x09: SmsV2SimPref */
    uint8  notify_tone;      /* +0x0a */
    uint8  notify_vibrate;   /* +0x0b */
    uint8  save_sent;        /* +0x0c */
    uint8  delivery_report;  /* +0x0d */
    uint8  char_encoding;    /* +0x0e: 0=Reduced(GSM-7), 1=Full(UCS-2) */
    uint8  auto_draft;       /* +0x0f */
    uint8  preferred_storage;/* +0x10: 0=Phone(ME), 1=SIM */
    uint8  input_mode;       /* +0x11: SmsV2InputMode */
    uint8  zman_city_idx;    /* +0x12: 0=Buenos Aires, 0..19 */
    uint8  zman_candles_idx; /* +0x13: 0=Auto, 1=18m, 2=20m, 3=30m, 4=40m */
    int8   zman_dst_hours;   /* +0x14: 0=Std, +1=DST, -1=-1h */
    uint8  zman_opinion_set; /* +0x15: 0=Estandar, 1=Estricto, 2=Jabad */
    uint8  heb_israel_mode;  /* +0x16: 0=Diaspora, 1=Israel */
    uint8  zman_flags;       /* +0x17: bit0=show_seconds */
    uint8  reserved[12];     /* +0x18..0x23 */
    uint32 last_rtc_sec;     /* +0x24: monotonic floor */
    uint16 orphan_draft_flag;/* +0x28 */
    uint16 crc16;            /* +0x2a..0x2b (44 bytes total) */
} SmsV2PersistNv;

_Static_assert(sizeof(SmsV2PersistNv) == 44, "SmsV2PersistNv must be exactly 44 bytes");

typedef struct {
    char   key[SMSV2_KEY_MAX];       /* Normalized thread key */
    char   raw_num[SMSV2_NUM_MAX];   /* Representative raw number */
    wchar  name[32];                 /* Resolved Phonebook name (lazy, see lazy_flags) */
    wchar  preview[30];              /* Latest message preview (lazy, see lazy_flags) */
    MMISMS_STATE_T *latest_node;     /* For live contact, preview & box refresh */
    uint32 last_time;                /* Effective local RTC timestamp */
    uint16 last_seq;
    uint16 total_msgs;
    uint16 unread_cnt;
    uint16 preview_len;
    uint8  name_len;
    uint8  last_sim;                 /* 0=SIM1, 1=SIM2 */
    uint8  last_mo_mt;               /* MMISMS_MO_MT_TYPE_E */
    uint8  has_failed;
    uint8  has_draft;
    uint8  selected;                 /* Multi-delete checkbox */
    uint8  is_orphan_draft;          /* "Sin destinatario" */
    uint8  lazy_flags;               /* bit0 = nombre resuelto, bit1 = preview resuelto */
    MMISMS_STATE_T *prev_node;       /* nodo del que salio preview (cache entre reconstrucciones) */
    uint32 prev_time;
} SmsV2ThreadSummary;

typedef struct {
    uint16 record_id;
    uint8  storage;      /* MN_SMS_STORAGE_ME / SIM */
    uint8  dual_sys;     /* 0 / 1 */
    uint8  mo_mt;        /* MMISMS_MT_NOT_READ .. MMISMS_MO_DRAFT */
    uint8  is_outgoing;  /* 1 if MO */
    uint8  status;       /* 0=ok, 1=sending, 2=delivered, 3=failed, 4=draft */
    uint8  part_count;
    uint8  body_full;    /* 1 if full body decoded/loaded */
    uint8  day_break;    /* 1 = dibujar separador de fecha antes de esta burbuja */
    uint8  _pad0;
    uint16 h_cache;      /* alto medido en px (0 = sin medir) */
    uint32 time;         /* Effective local RTC timestamp */
    uint16 seq;          /* Monotonic tie-break */
    uint32 native_flag;
    MMISMS_STATE_T *node_ptr;
    char   raw_num[SMSV2_NUM_MAX];
    uint16 body_len;
    wchar  body[SMSV2_BODY_CHARS];
} SmsV2Msg;

#define SMSV2_LAZY_NAME    0x01u
#define SMSV2_LAZY_PREVIEW 0x02u

/* 16 B por SMS: indice compacto de todo el almacenamiento (ME + SIM) */
typedef struct {
    MMISMS_STATE_T *node;  /* +0  nodo MMISMS (cabeza del multiparte) */
    uint32 time;           /* +4  hora efectiva RTC local */
    uint16 seq;            /* +8  desempate monotono */
    uint16 thread;         /* +10 id de conversacion (indice en store->threads) */
    uint16 rec_id;         /* +12 */
    uint8  mo_mt;          /* +14 */
    uint8  flags;          /* +15 bit0-1 storage, bit2 SIM2 */
} SmsV2IdxEnt;

_Static_assert(sizeof(SmsV2IdxEnt) == 16, "SmsV2IdxEnt must be 16 bytes");

/* Dos bloques en heap reservados una sola vez, cada uno < 64 KB, para no exigir
 * un hueco contiguo de ~75 KB en el heap dinamico (SCI_ALLOCA kernel 0x810E36A2
 * devuelve NULL si no entra; se maneja). threads apunta al segundo bloque. */
typedef struct {
    SmsV2ThreadSummary *threads;                      /* [SMSV2_MAX_THREADS], bloque aparte */
    SmsV2IdxEnt        idx[SMSV2_INDEX_MAX];
    uint16             list_order[SMSV2_MAX_THREADS]; /* orden visible (filtro + fecha) */
    uint16             thread_msgs[SMSV2_INDEX_MAX];  /* SMS del hilo abierto, cronologico */
    uint16             hash[SMSV2_HASH_SLOTS];        /* key -> thread_id + 1 */
} SmsV2Store;

/* Conversacion visible numero i de la lista (despues de filtro y orden por fecha) */
#define SMSV2_LT(rt, i) ((rt)->threads[(rt)->list_order[(i)]])

typedef struct {
    uint8  used;
    char   key[SMSV2_KEY_MAX];
    char   raw_num[SMSV2_NUM_MAX];
    uint32 updated_time;
    uint16 text_len;
    wchar  text[SMSV2_DRAFT_CHARS];
} SmsV2Draft;

typedef struct {
    uint8  valid;
    uint16 seq;
    uint32 rtc_sec;
} SmsV2RtcEntry;

typedef enum {
    DLG_CONFIRM_DEL_THREAD = 1,
    DLG_CONFIRM_DEL_MULTI  = 2,
    DLG_CONFIRM_DEL_MSG    = 3,
    DLG_SIM_PICKER         = 4,
    DLG_SEND_RETRY_SIM     = 5,
    DLG_MSG_DETAILS        = 6,
    DLG_MEM_STATUS         = 7,
    DLG_TOAST              = 8,
    DLG_CLASS0_FLASH       = 9,
    DLG_CONFIRM_VOICE_CFG  = 10,
    DLG_BUSY               = 11  /* "Eliminando 120 de 900" */
} SmsV2DlgKind;

typedef enum {
    JOB_NONE   = 0,
    JOB_DELETE = 1,
    JOB_READ   = 2
} SmsV2JobKind;

typedef enum {
    OPT_SRC_LIST = 1,
    OPT_SRC_THREAD_INPUT = 2,
    OPT_SRC_THREAD_MSG   = 3,
    OPT_SRC_COMPOSE      = 4,
    OPT_SRC_TEMPLATES    = 5,
    OPT_SRC_EMOJIS       = 6,
    OPT_SRC_THREAD_MSG_OK = 7, /* mensaje que no fallo: sin "Reintentar" (se fija al abrir el menu) */
    OPT_SRC_THREAD_MSG_CFG = 8 /* SMS de configuracion del dictado: "Activar dictado" arriba */
} SmsV2OptSrc;

/* Runtime State allocated dynamically via SCI_ALLOCA and anchored at 0x81AD0890 */
typedef struct {
    uint8  initialized;
    uint8  allow_classic_once;
    uint8  send_in_progress;
    uint8  active_send_sim;
    uint16 sending_record_id;
    uint32 last_active_win;

    /* Per-ME record local RTC table (survives in RAM + backed up in NV[0xC380+id]+0xc8..0xcf) */
    SmsV2RtcEntry rtc_me[MMISMS_MAX_ME_NUM_V2];

    /* Borradores: copia en RAM; cada uno tiene su item NV (sms_v2_rtc_draft.c) */
    SmsV2Draft drafts[SMSV2_MAX_DRAFTS];
    uint8  drafts_loaded;

    /* Conversation List State (Pantalla 1) - datos en SmsV2Store (heap) */
    SmsV2Store         *store;
    SmsV2ThreadSummary *threads;      /* = store->threads (todas las conversaciones) */
    uint16             *list_order;   /* = store->list_order */
    uint16 thread_count;    /* conversaciones en el indice */
    uint16 list_count;      /* conversaciones visibles (filtro de busqueda) */
    uint16 idx_count;       /* SMS indexados */
    uint16 threads_dropped; /* conversaciones que no entraron (> SMSV2_MAX_THREADS) */
    int16  list_sel;        /* -1 = "+ Nuevo mensaje", 0..thread_count-1 */
    int16  list_scroll;
    uint8  multi_del_mode;
    uint8  search_mode;
    uint8  search_123;
    uint8  search_pending;
    uint8  search_tap_key;
    uint8  search_tap_idx;
    wchar  search_query[24];
    uint16 search_len;

    /* Thread Chat View State (Pantalla 2) */
    char   cur_key[SMSV2_KEY_MAX];
    char   cur_raw_num[SMSV2_NUM_MAX];
    wchar  cur_name[32];
    uint8  cur_name_len;
    SmsV2Msg msgs[SMSV2_WIN_MSGS];   /* ventana decodificada */
    uint16 msg_count;       /* mensajes en la ventana */
    uint16 tmsg_count;      /* mensajes totales del hilo abierto */
    uint16 win_start;       /* posicion de msgs[0] dentro del hilo completo */
    uint16 cur_thread_id;   /* 0xFFFF = sin indice */
    int16  msg_focus;       /* -1 = reply editbox focused (default!), 0..msg_count-1 = message */
    int32  thread_scroll_y; /* Pixel scroll offset from top of thread content */
    int32  thread_total_h;  /* Cached total pixel height of messages */
    uint8  marquee_tick;
    uint16 marquee_off_px;
    uint8  thread_timer_id;
    uint8  read_left;           /* 1 = quedan no leidos por marcar en el hilo abierto */
    uint8  thread_text_handled; /* 1 = al cerrar el hilo no volver a guardar el borrador */
    uint8  hash_down;           /* '#' recien pulsado: KEYLONG debe deshacer el cambio de modo */
    uint8  mode_before_hash;
    uint32 im_before_hash;
    uint8  list_timer_id;
    MmiCtrlHandle edit_ctrl_handle;
    uint8  cur_input_mode;  /* Displayed mode [T9]/[Abc]/[abc]/[ABC]/[123] */
    wchar  pending_reply[SMSV2_MAX_MSG_CHARS];
    uint16 pending_reply_len;

    /* Compose State (Pantalla 3) */
    char   cmp_to_num[SMSV2_NUM_MAX];
    wchar  cmp_to_name[32];
    uint8  cmp_to_name_len;
    wchar  cmp_body[SMSV2_MAX_MSG_CHARS];
    uint16 cmp_body_len;
    MmiCtrlHandle cmp_edit_handle;
    uint8  cmp_focus_field; /* 0 = To field, 1 = Body field */
    char   cmp_orphan_key[SMSV2_KEY_MAX]; /* != "" si se esta editando ese borrador sin destinatario */
    uint8  cmp_sent_or_discarded;
    uint8  pb_pick_mode;    /* 0=Compose To, 1=Compose Insert, 2=Thread Insert */

    /* Options / Dialog / Settings State */
    SmsV2OptSrc opt_src;
    SmsV2OptSrc opt_return_src;
    int16  opt_sel;
    char   opt_key[SMSV2_KEY_MAX]; /* conversacion elegida al abrir Opciones de la lista */
    uint8  opt_unread;      /* 1 = el menu ofrece "Marcar como leido" (se fija al abrirlo) */
    uint8  set_sel;
    uint8  set_sub_sim;     /* 0=General, 1=SIM1, 2=SIM2 */

    SmsV2DlgKind dlg_kind;
    uint8  dlg_sel;
    uint16 dlg_param_u16;
    uint32 dlg_param_u32;
    /* Identidad de lo que confirma el dialogo: si entra un SMS mientras esta abierto,
     * las posiciones cambian; borrar por posicion borraria otra cosa. */
    char   dlg_key[SMSV2_KEY_MAX];
    uint16 dlg_rec_id;
    uint8  dlg_storage;
    uint8  dlg_dual_sys;
    wchar  dlg_title[32];
    wchar  dlg_text[256];
    char   last_send_num[SMSV2_NUM_MAX];
    wchar  last_send_body[SMSV2_MAX_MSG_CHARS];
    uint16 last_send_len;
    uint32 last_send_time;   /* si la confirmacion no llega en 5 min, dejar de esperarla */
    uint8  sim_picked;       /* SIM elegida en el dialogo (PostMsg no puede llevar un numero suelto) */
    uint8  retry_valid;      /* 1 = el envio en curso reintenta el fallido retry_rec: si sale, se borra */
    uint16 retry_rec;
    uint32 retry_time;
    uint16 fail_rec;         /* ultimo registro fallido que creo un envio nuestro (0xFFFF = ninguno) */
    uint32 fail_time;

    /* Borrar o marcar cientos de mensajes: de a tandas, contando las confirmaciones de Stock */
    uint8  job_kind;         /* SmsV2JobKind */
    uint8  job_timer_id;
    uint8  job_quiet;        /* pasos seguidos sin que baje cnf_pend */
    uint8  keep_n;
    uint16 cnf_pend;         /* cambios pedidos a Stock y todavia sin confirmar */
    uint16 job_nkeys;
    uint16 job_total;
    uint16 job_done;
    char (*job_keys)[SMSV2_KEY_MAX]; /* conversaciones del trabajo (heap) */
    uint16 keep_rec[16];     /* llegaron con la pregunta de borrar ya abierta: no se borran */

    /* Async ReadByOrder state & shared heap scratch buffers (avoid task stack bloat!) */
    uint8  async_loading;
    uint16 async_body_idx;
    MMISMS_STATE_T *async_node; /* nodo pedido a ReadByOrder (la ventana puede moverse) */

    /* Foto de la cabeza de enviados/fallidos: detecta si el envio creo un registro nuevo */
    MMISMS_STATE_T *sent_head[2];
    uint32 sent_head_time[2];
    uint16 sent_head_rec[2];

    /* Dictado por voz (sms_v2_voice.c) */
    uint8  voice_state;     /* SmsV2VoiceState */
    uint8  voice_err;       /* SmsV2VoiceErr */
    uint8  voice_target;    /* 0 = hilo, 1 = redaccion */
    uint16 voice_elapsed_ds;/* decimas de segundo grabando */
    uint8  voice_timer_id;
    uint8  voice_level;     /* 0..7 vumetro */
    uint8  voice_retries;   /* reintentos automaticos ya hechos con el mismo audio */
    uint16 voice_idle_ds;   /* decimas sin avance mientras transcribe */
    uint16 voice_wait_ds;   /* decimas desde que termino de hablar */
    uint16 voice_cut_ds;    /* != 0: la grabacion se corto sola a esta altura */
    uint8  voice_progress;
    uint8  voice_cfg;       /* 0 = sin leer, 1 = sin configurar, 2 = lista */
    uint8  voice_red_err;   /* ultimo error del backend de red */
    uint8  voice_sim;       /* SIM con la que hubo datos la ultima vez */
    uint32 voice_turno;     /* contador de pedidos de red: descarta avisos viejos */
    void * volatile voice_red; /* VoiceRed mientras se dicta (lo mira la interrupcion del microfono) */
    uint16 voice_text_len;
    uint16 voice_text_off;  /* parte ya insertada; el resto se carga despues de enviar */
    char   voice_rest_key[SMSV2_KEY_MAX]; /* conversacion a la que pertenece el resto */
    wchar  voice_text[SMSV2_VOICE_TEXT_MAX];
    wchar  voice_in[SMSV2_VOICE_TEXT_MAX];   /* texto recien llegado del backend */
    wchar  scratch_w[SMSV2_MAX_MSG_CHARS];
    wchar  scratch_w2[SMSV2_MAX_MSG_CHARS];
    /* Buffers de dibujo en heap (antes en pila: cadena thread_win_proc llegaba a ~1.4 KB) */
    uint16 wrap_ls[SMSV2_WRAP_LINES];
    uint16 wrap_ll[SMSV2_WRAP_LINES];
    uint16 meas_ls[SMSV2_WRAP_LINES];
    uint16 meas_ll[SMSV2_WRAP_LINES];
    wchar  draw_w[48];
} SmsV2Runtime;

_Static_assert(sizeof(SmsV2Runtime) < 64000u, "SmsV2Runtime must fit < 64KB fast pool");
#define SMSV2_THREADS_BYTES ((uint32)sizeof(SmsV2ThreadSummary) * SMSV2_MAX_THREADS)
_Static_assert(sizeof(SmsV2Store) < 64000u, "SmsV2Store debe entrar en < 64KB");
_Static_assert(sizeof(SmsV2ThreadSummary) * SMSV2_MAX_THREADS < 64000u, "threads[] debe entrar en < 64KB");

/* --- Core Runtime & NV1500 Module (sms_v2_nv1500.c) --- */
void           sms_v2_cold_boot_init(void);
SmsV2Runtime  *sms_v2_rt(void);
SmsV2PersistNv *sms_v2_persist(void);
void           sms_v2_persist_init_defaults(void);
void           sms_v2_persist_save(void);
uint16         sms_v2_next_seq(void);

uint8          sms_v2_nv8_get_bit(uint16 rec_id);
void           sms_v2_nv8_set_bit(uint16 rec_id, uint8 val);
uint8          sms_v2_nv17_get_nibble(uint16 rec_id);
void           sms_v2_nv17_set_nibble(uint16 rec_id, uint8 nib);
uint32         sms_v2_nv17_get_compat(uint16 rec_id);
void           sms_v2_nv17_set_compat(uint16 rec_id, uint32 val);
uint8          sms_v2_get_lock_nv8(uint16 rec_id);
void           sms_v2_set_lock_nv8(uint16 rec_id, uint8 val);

/* --- RTC Timestamp & Drafts (sms_v2_rtc_draft.c) --- */
uint32 sms_v2_now_rtc(void);
void   sms_v2_stamp_record_rtc(uint16 rec_id, uint32 rtc_sec);
uint32 sms_v2_get_effective_time(uint16 rec_id, uint32 stock_time, uint16 *seq_out);
void   sms_v2_on_incoming_sms_order(MMISMS_STATE_T *st);
void   sms_v2_on_boot_read_record(uint16 rec_id, MMISMS_STATE_T *st);

SmsV2Draft *sms_v2_find_draft(const char *key);
void   sms_v2_save_draft(const char *key, const char *raw_num, const wchar *text, uint16 len);
void   sms_v2_clear_draft(const char *key);
void   sms_v2_drafts_load(void);
uint8  sms_v2_is_orphan_key(const char *key);
void   sms_v2_new_orphan_key(char *key_out);  /* primer lugar libre (o el mas viejo) */
void   sms_v2_compose_draft_key(const SmsV2Runtime *rt, char *key_out);

/* --- Store, Normalization, Codec & Actions (sms_v2_store.c) --- */
void   sms_v2_normalize_number(const char *raw, char *key_out, uint32 cap);
uint8  sms_v2_is_alnum_sender(const char *raw);
void   sms_v2_bcd_to_ascii(const uint8 *bcd_num, uint8 len_or_flag, char *out, uint32 cap);
void   sms_v2_node_addr(const MMISMS_STATE_T *cur, char *raw, uint32 cap);
void   sms_v2_lookup_contact_name(const char *raw_num, wchar *name_out, uint8 *len_out, uint8 max_wchars);
void   sms_v2_format_contact_snippet(const char *raw_num, wchar *out, uint16 cap);
void   sms_v2_count_segments(const wchar *text, uint16 len, uint8 *is_ucs2_out, uint16 *used_out, uint16 *limit_out, uint16 *parts_out, uint16 *rem_out);
void   sms_v2_normalize_gsm_reduced(wchar *text, uint16 len);

void   sms_v2_rebuild_threads(void);
void   sms_v2_load_thread(const char *key, const char *raw_num);
uint32 sms_v2_msg_id(const SmsV2Msg *m);
void   sms_v2_load_thread_anchor(const char *key, const char *raw_num, uint32 anchor);
int16  sms_v2_thread_page(int8 dir);
void   sms_v2_thread_resolve(SmsV2ThreadSummary *t);
SmsV2Store *sms_v2_store(void);
uint8  sms_v2_mark_thread_read(const char *key); /* 1 = eran muchos y quedan: volver a llamar mas tarde */
void   sms_v2_read_all(const char *key);
void   sms_v2_mark_thread_unread(const char *key);
void   sms_v2_delete_thread(const char *key);
void   sms_v2_delete_selected_threads(void);
void   sms_v2_delete_message(uint16 rec_id, uint8 storage, uint8 dual_sys);
void   sms_v2_get_me_usage(uint16 *used_out, uint16 *max_out);
void   sms_v2_get_sim_usage(uint8 sim, uint16 *used_out, uint16 *max_out);

uint8  sms_v2_is_dual_sim_active(void);
uint8  sms_v2_resolve_send_sim(const char *key, uint8 *need_ask_out);
#define SMSV2_VOICE_KEY_COMPOSE "_REDACTAR_"  /* resto dictado en Redactar, antes de saber el destino */
uint8  sms_v2_voice_rest_pending(const SmsV2Runtime *rt, const char *key);
uint16 sms_v2_voice_rest_len(const SmsV2Runtime *rt, const char *key);
void   sms_v2_voice_rest_move(SmsV2Runtime *rt, const char *from, const char *to); /* to = PNULL: descartar */
uint16 sms_v2_voice_take(SmsV2Runtime *rt, wchar *dst, uint16 dst_len, const char *key);
uint16 sms_v2_append_text(wchar *dst, uint16 dst_len, uint16 cap, const wchar *src, uint16 src_len, uint8 add_space);
uint8  sms_v2_needs_space(const wchar *dst, uint16 dst_len, const wchar *src, uint16 src_len);
uint8  sms_v2_dispatch_send(uint8 sim, const char *raw_num, const wchar *text, uint16 len);
void   sms_v2_retry_of(uint16 rec_id, uint32 time); /* llamar antes de reintentar un fallido */
void   sms_v2_on_status_cnf(void);
uint8  sms_v2_job_step(void);   /* una tanda; devuelve 1 si queda trabajo */
void   sms_v2_job_end(void);
void   sms_v2_on_send_cnf(uint32 success, uint32 sim);
void   sms_v2_on_status_report(const void *param);

/* --- Shared Dark UI Primitives (sms_v2_ui_common.c -> nokia_ui.c) --- */
typedef NokiaFontSizes SmsV2FontSizes;

void   sms_v2_get_fonts(SmsV2FontSizes *out);
void   sms_v2_draw_rect(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 color);
void   sms_v2_draw_hline(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 x1, int16 y, Color565 color);
void   sms_v2_draw_vline(const GUI_LCD_DEV_INFO *dev, int16 x, int16 y0, int16 y1, Color565 color);
void   sms_v2_draw_frame(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 color);
void   sms_v2_draw_round_rect(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 fill565, Color565 border565);
void   sms_v2_draw_pill(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 bg565, Color565 border565, const char *txt, uint16 font, Color888 col888);
void   sms_v2_flush_rect(int16 x0, int16 y0, int16 x1, int16 y1);
void   sms_v2_flush_lcd(void);
uint8  sms_v2_is_covered(uint32 win_id);  /* 1 = hay otra pantalla nuestra encima: no dibujar */
void   sms_v2_draw_text(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, const wchar *wstr, uint16 len, uint16 font, Color888 color888, uint32 align);
void   sms_v2_draw_ascii(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, const char *s, uint16 font, Color888 color888, uint32 align);
void   sms_v2_draw_header(const GUI_LCD_DEV_INFO *dev, const wchar *title, uint16 len, int16 scroll_px, const char *right_badge, uint8 right_badge_accent);
void   sms_v2_draw_softkeys(const GUI_LCD_DEV_INFO *dev, const wchar *lsk, const wchar *csk, const wchar *rsk);
void   sms_v2_draw_scrollbar(const GUI_LCD_DEV_INFO *dev, int16 y0, int16 y1, int32 pos, int32 visible, int32 total);
void   sms_v2_draw_speech_sep(const GUI_LCD_DEV_INFO *dev, int16 y, uint8 is_outgoing, Color565 color);
void   sms_v2_format_smart_time(uint32 ts, uint8 short_fmt, char *out, uint32 cap);
uint16 sms_v2_ascii_to_wstr(const char *s, wchar *out, uint16 cap);
uint16 sms_v2_wstr_wrap(const wchar *text, uint16 len, uint16 font, int16 max_w, uint16 *line_starts, uint16 *line_lens, uint16 max_lines);
const char *sms_v2_input_mode_label(uint8 m);
Color565 sms_v2_avatar_color(const char *key);
char   sms_v2_avatar_initial(const SmsV2ThreadSummary *t);
uint16 sms_v2_fit_line(const wchar *src, uint16 len, uint16 font, int16 max_w, wchar *out, uint16 cap);
void   sms_v2_format_day_label(uint32 ts, char *out, uint32 cap);
void   sms_v2_draw_date_chip(const GUI_LCD_DEV_INFO *dev, int16 y, int16 clip_y0, int16 clip_y1, uint32 ts);
void   sms_v2_sync_im_mode_from_ctrl(MmiCtrlHandle ctrl_handle, SmsV2Runtime *rt);
MmiCtrlHandle sms_v2_create_textedit_ctrl(MmiWinId win_id, uint32 ctrl_id, int16 x0, int16 y0, int16 x1, int16 y1, uint16 max_len, uint16 font, const wchar *init_text, uint16 init_len);
void   sms_v2_hash_down(SmsV2Runtime *rt, MmiCtrlHandle ctrl_handle);
void   sms_v2_hash_long_undo(SmsV2Runtime *rt, MmiCtrlHandle ctrl_handle);
uint8  sms_v2_edit_backspace(MmiCtrlHandle ctrl_handle, wchar *tmp, uint16 cap);
void   sms_v2_set_edit_active(MmiCtrlHandle ctrl_handle, uint8 active);
void   sms_v2_repaint_edit(MmiCtrlHandle ctrl_handle);

/* --- Screens (ui_list / ui_thread / ui_compose) --- */
void sms_v2_open_list(void);
void sms_v2_open_thread(const char *key, const char *raw_num);
void sms_v2_close_transient(void);            /* opciones, dialogo, ajustes y dictado */
void sms_v2_close_compose_keep_text(void);
void sms_v2_close_thread_keep_text(void);
uint8  sms_v2_thread_add_text(const char *key, const wchar *txt, uint16 len);
void   sms_v2_toast_send_failed(const char *num);
void sms_v2_open_compose(const char *preset_num, const wchar *preset_body, uint16 preset_len);
void sms_v2_open_orphan_draft(const char *orphan_key);
void sms_v2_open_options(SmsV2OptSrc src);
void sms_v2_open_settings(uint8 sub_sim);
void sms_v2_open_busy(void);   /* si quedo un trabajo de borrar/marcar, mostrar el avance */
void sms_v2_open_dialog(SmsV2DlgKind kind, const wchar *title, const wchar *text, uint16 p16, uint32 p32);
void sms_v2_pb_callback(uint32 pb_handle);

/* Entry & Hook Entrypoints called from Stock V05 patches */
void   sms_v2_hook_enter_main(void);
void   sms_v2_hook_enter_main_pre(void);
uint8  sms_v2_hook_enter_box(uint32 box_type);
void   sms_v2_hook_enter_new_sms(void);
void   sms_v2_hook_show_msg(void *read_buf);
void   sms_v2_hook_alert_read(void);
void   sms_v2_hook_incoming_refresh(void);
void   sms_v2_hook_write_with_data(uint32 dual_sys, const MMI_STRING_T *msg, uint32 arg2, const uint8 *dest_num, uint16 dest_len);
uint16 sms_v2_hook_font_conv(uint16 size);

#endif /* SMS_V2_H */
