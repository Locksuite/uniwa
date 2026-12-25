#ifndef HOST_SDK_H
#define HOST_SDK_H
/* API del simulador host (solo x86 -m32). */
#include "sms_v2.h"

/* Memoria fija de MOCOR mapeada en el proceso (NV17 RAM, puntero runtime, contadores) */
void   host_init(uint32 now_sec);
void   host_set_now(uint32 now_sec);
uint32 host_now(void);
void   host_set_sims(uint8 sim1_ok, uint8 sim2_ok);

/* Base de datos de SMS simulada (almacenamiento ME del telefono) */
typedef struct {
    const char *num;     /* numero tal como llega (+54 9 11 ..., 011 15 ..., SUBE) */
    uint8  box;          /* 1=entrada, 2=enviados, 3=fallidos, 4=borradores */
    uint8  unread;
    uint8  sim;          /* 0 / 1 */
    uint32 time;         /* segundos MOCOR (local, desde 1980) */
    const char *utf8;    /* cuerpo UTF-8 */
} HostSmsSpec;
int    host_db_add(const HostSmsSpec *s);           /* devuelve id interno o -1 si no hay lugar */
int    host_db_add_sim(const HostSmsSpec *s, uint16 sim_index); /* guardado en la SIM s->sim, indice propio */
void   host_db_perder_parte(int id, int p);
void   host_db_dcs(int id, uint8 dcs);
int    host_db_exists(int id);
void   host_stock_delete(int id);                    /* lo borra Stock por su cuenta, sin pasar por la UI */
int    host_db_unread(int id);
uint32 host_db_time_of(int id);
MMISMS_STATE_T *host_db_node(int id);
const char *host_db_num(int id);
int    host_db_total(void);                          /* ids asignados hasta ahora */
int    host_db_count_records(void);                 /* registros NV ME usados (multiparte = varios) */
int    host_db_count_msgs(void);
int    host_db_in_list(int id);                      /* 0 = ya no esta en la lista de Stock */
int    host_db_sim(int id);
int    host_db_failed(int id);
const char *host_db_text(int id);
int    host_list_faults(void);                       /* operaciones que romperian la lista de Stock */
void   host_trabar(uint32 ms);
uint32 host_box_calls(void);                         /* llamadas a GetOrderByBox */
void   host_reiniciar(void);                          /* apagar y prender */
int    host_cnf_max(void);                           /* confirmaciones encoladas a la vez (500 = reinicio) */
void   host_db_set_box_order_newest_first(int yes);
void   host_pb_add(const char *name_utf8, const char *num);
void   host_incoming(const char *num, const char *utf8, uint8 sim); /* SMS entrante en vivo */

/* Como responde la red al proximo envio */
enum { HOST_SEND_OK = 0, HOST_SEND_FAIL, HOST_SEND_OK_NOSAVE, HOST_SEND_FAIL_NOSAVE, HOST_SEND_REFUSED };
void   host_set_send_mode(int mode);
void   host_set_send_latency(int hold_cnf, int record_at_cnf); /* 1,1 = confirmar a mano con host_send_cnf() */
void   host_send_cnf(void);
int    host_sent_count(void);
const char *host_sent_num(int i);
const char *host_sent_body(int i);
int    host_deleted_count(void);                     /* registro de borrados, en orden */
int    host_deleted_id(int i);

/* Camino que corre en el telefono: control de edicion nativo y foco sincronico */
void   host_set_native_edit(int yes);
void   host_set_sync_focus(int yes);
int    host_native_edit_active(void);
void   host_edit_type(const char *utf8);             /* escribe en el control activo (nativo) */
const char *host_edit_text(void);
int    host_native_edit_on(uint32 win);              /* esa ventana tiene control nativo */
void   host_edit_text_of(uint32 win, char *out, uint32 cap);

/* Dictado simulado: lo que "escucha" y como se comporta la red */
void   host_voice_script(const char *utf8, uint16 delay_ds, uint8 err, uint8 fail_times);
void   host_voice_set_available(uint8 yes);
int    host_voice_starts(void);
int    host_voice_retries(void);
int    host_voice_has_audio(void);
uint8  host_voice_available(void);
uint8  host_voice_start(void);
void   host_voice_tick(void);
uint8  host_voice_status(void);
uint8  host_voice_level(void);
uint8  host_voice_stop(void);
uint8  host_voice_poll(const wchar **txt, uint16 *len);
uint8  host_voice_progress(void);
uint8  host_voice_last_error(void);
uint8  host_voice_retry(void);
void   host_voice_cancel(void);

/* Ventanas, teclas y tiempo */
void   host_press(uint32 key);                       /* pulsacion corta real: KEYDOWN, KEYUP, KEYPRESSUP */
void   host_press_long(uint32 key, int repeats);     /* KEYDOWN, KEYLONG, KEYREPEAT xN, KEYUP */
void   host_key(uint32 msg_id);
int    host_win_open(uint32 id);
void   host_close_all(void);
int    host_prompts(void);                           /* avisos nativos de SMS nuevo mostrados */
void   host_pump(void);
void   host_tick(uint32 ms);
uint32 host_ms(void);
void   host_heap_limit(uint32 bytes);              /* 0 = sin limite */
extern uint8 host_nv_falla;                        /* 1 = la memoria NV no guarda */
uint32 host_top_win(void);
int    host_win_depth(void);

/* Pantalla */
uint32 host_fb_crc(void);
void   host_fb_mark(void);                         /* foto de la pantalla para comparar */
int    host_fb_diff(int box[4]);                    /* pixeles distintos de la foto (sin la barra de estado) y su recuadro */
void   host_save_png(const char *path);
void   host_refresh_statusbar(void);
uint32 host_statusbar_violations(void);
uint32 host_flush_count(void);

/* Contadores para pruebas de rendimiento y memoria */
typedef struct {
    uint32 nv_sms_reads;     /* NV_ReadSmsItem */
    uint32 efs_reads;        /* EFS_NvRead */
    uint32 pb_lookups;
    uint32 heap_live, heap_peak, heap_allocs, heap_frees, heap_bad_free;
    uint32 calls_unsimulated;
    uint32 sends;
    uint32 calls_made;
} HostStats;
HostStats *host_stats(void);
void   host_stats_reset_io(void);
const char *host_last_sent_body_ascii(void);
uint16 host_utf8_to_w(const char *u, wchar *out, uint16 cap);

#endif
