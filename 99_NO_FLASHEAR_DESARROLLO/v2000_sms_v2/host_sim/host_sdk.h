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
int    host_db_count_records(void);                 /* registros NV ME usados (multiparte = varios) */
int    host_db_count_msgs(void);
void   host_db_set_box_order_newest_first(int yes);
void   host_pb_add(const char *name_utf8, const char *num);
void   host_incoming(const char *num, const char *utf8, uint8 sim); /* SMS entrante en vivo */

/* Ventanas, teclas y tiempo */
void   host_key(uint32 msg_id);
void   host_pump(void);
void   host_tick(uint32 ms);
uint32 host_top_win(void);
int    host_win_depth(void);

/* Pantalla */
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
