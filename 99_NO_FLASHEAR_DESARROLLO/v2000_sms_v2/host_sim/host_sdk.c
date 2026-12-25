/* =========================================================================
 * Simulador host de MOCOR 20A para Mensajes V2 (x86 32 bits).
 * Implementa las APIs Stock que usa la UI con un modelo fiel en lo que importa
 * para probar la logica: ventanas MMK con cola de mensajes, timers, framebuffer
 * RGB565 240x320, almacenamiento NV de SMS con TPDU reales (GSM-7/UCS-2,
 * multiparte con UDH), agenda, reloj MOCOR (epoch 1980) y heap con auditoria.
 * NO emula el binario Stock: el emulador Unicorn del repo (verify_emulation_v2.py)
 * sigue siendo la prueba de ABI con EXEC_USER_IMAGE.bin real.
 * ========================================================================= */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <sys/mman.h>
#include "host_sdk.h"
#ifndef VOICE_POLL_WAIT /* al compilar contra el codigo anterior al 25/12 (comparar_con.sh) */
enum { VOICE_ERR_NET = 1, VOICE_ERR_MIC = 4 };
#define VOICE_POLL_WAIT  0u
#define VOICE_POLL_DONE  1u
#define VOICE_POLL_ERROR 2u
#define VOICE_PROGRESS_SERVER 101u
#define VOICE_PROGRESS_NO_NET 255u
#endif

/* ---------------- Estado global del host (solo simulador) ---------------- */
static HostStats g_st;
static uint32 g_now = 0;
static uint32 g_ms = 0;
static uint8 g_sim_ok[2] = { 1, 0 };
static void edit_destroy_of(uint32 w);
static uint32 g_sb_violations = 0, g_flushes = 0;
static char g_last_sent[1200];

HostStats *host_stats(void) { return &g_st; }
void host_stats_reset_io(void) { g_st.nv_sms_reads = 0; g_st.efs_reads = 0; g_st.pb_lookups = 0; }
uint32 host_statusbar_violations(void) { return g_sb_violations; }
uint32 host_flush_count(void) { return g_flushes; }
const char *host_last_sent_body_ascii(void) { return g_last_sent; }

void host_unsimulated(const char *name) {
    g_st.calls_unsimulated++;
    fprintf(stderr, "  [HOST] API Stock no simulada llamada: %s\n", name);
}

/* ---------------- Memoria fija + heap ---------------- */
#define FIXED_BASE  0x81A00000u
#define FIXED_SIZE  0x00600000u
#define HEAP_BASE   0x82000000u
#define HEAP_SIZE   0x00E00000u
#define NODE_BASE   0x82E00000u
#define NODE_SIZE   0x00200000u

typedef struct HBlk { uint32 size; uint32 magic; struct HBlk *next; uint32 pad; } HBlk;
static HBlk *g_free = NULL;
static uint8 *g_heap_top = (uint8 *)HEAP_BASE;
static uint8 *g_node_top = (uint8 *)NODE_BASE;

static uint32 g_heap_tope = 0; /* >0: los pedidos que dejarian mas que esto en uso fallan */
void host_heap_limit(uint32 bytes) { g_heap_tope = bytes; }

static void *heap_alloc(uint32 sz) {
    sz = (sz + 15u) & ~15u;
    if (g_heap_tope && g_st.heap_live + sz > g_heap_tope) return NULL;
    HBlk **pp = &g_free;
    while (*pp) {
        if ((*pp)->size >= sz) {
            HBlk *b = *pp;
            if (b->size > sz + 4096u) { /* partir: un pedido chico no se lleva un bloque enorme */
                HBlk *q = (HBlk *)((uint8 *)(b + 1) + sz);
                q->size = b->size - sz - (uint32)sizeof(HBlk); q->magic = 0; q->next = b->next;
                b->size = sz; *pp = q;
            } else *pp = b->next;
            b->magic = 0xA110CA7Eu;
            g_st.heap_live += b->size;
            if (g_st.heap_live > g_st.heap_peak) g_st.heap_peak = g_st.heap_live;
            g_st.heap_allocs++;
            memset(b + 1, 0xCD, b->size);
            return b + 1;
        }
        pp = &(*pp)->next;
    }
    if ((uint32)(g_heap_top + sizeof(HBlk) + sz) > HEAP_BASE + HEAP_SIZE) return NULL;
    HBlk *b = (HBlk *)g_heap_top;
    g_heap_top += sizeof(HBlk) + sz;
    b->size = sz;
    b->magic = 0xA110CA7Eu;
    g_st.heap_live += sz;
    if (g_st.heap_live > g_st.heap_peak) g_st.heap_peak = g_st.heap_live;
    g_st.heap_allocs++;
    memset(b + 1, 0xCD, sz);
    return b + 1;
}

static void heap_free(void *p) {
    if (!p) return;
    HBlk *b = (HBlk *)p - 1;
    if (b->magic != 0xA110CA7Eu) { g_st.heap_bad_free++; fprintf(stderr, "  [HOST] SCI_FREE invalido %p\n", p); return; }
    b->magic = 0xDEADF4EEu;
    g_st.heap_live -= b->size;
    g_st.heap_frees++;
    b->next = g_free;
    g_free = b;
}

void *host_SCI_ALLOCA(uint32 sz, const char *f, uint32 l) { (void)f; (void)l; return heap_alloc(sz); }
void *host_SCI_ALLOC(uint32 sz, const char *f, uint32 l) { (void)f; (void)l; return heap_alloc(sz); }
void host_SCI_FREE(void *p, const char *f, uint32 l) { (void)f; (void)l; heap_free(p); }
void *host_SCI_MEMCPY(void *d, const void *s, uint32 n) { return memmove(d, s, n); }
void host_SCI_MEMCLR(void *d, uint32 n) { memset(d, 0, n); }
uint32 host_strlen(const char *s) { return (uint32)strlen(s); }
int32 host_memcmp(const void *a, const void *b, uint32 n) { return memcmp(a, b, n); }
int32 host_sprintf(char *o, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsprintf(o, fmt, ap); va_end(ap); return r; }
void host_TraceLow(const char *fmt, ...) { (void)fmt; }

/* ---------------- Reloj MOCOR (segundos locales desde 1980-01-01) ---------------- */
static int is_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static const int mdays[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };

void host_Second2Tm(MMI_TM_T *o, uint32 sec) {
    memset(o, 0, sizeof(*o));
    uint32 days = sec / 86400u, rem = sec % 86400u;
    o->tm_hour = (uint8)(rem / 3600u); o->tm_min = (uint8)((rem % 3600u) / 60u); o->tm_sec = (uint8)(rem % 60u);
    o->tm_wday = (uint8)((days + 2u) % 7u);
    int y = 1980;
    while (days >= (uint32)(is_leap(y) ? 366 : 365)) { days -= is_leap(y) ? 366 : 365; y++; }
    int m = 0;
    while (1) { int md = mdays[m] + (m == 1 && is_leap(y)); if (days < (uint32)md) break; days -= md; m++; }
    o->tm_year = (uint16)y; o->tm_mon = (uint8)(m + 1); o->tm_mday = (uint8)(days + 1);
}

uint32 host_Tm2Second(uint32 sec, uint32 min, uint32 hour, uint32 day, uint32 mon, uint32 year) {
    uint32 d = 0;
    for (uint32 y = 1980; y < year; y++) d += is_leap((int)y) ? 366 : 365;
    for (uint32 m = 1; m < mon; m++) d += mdays[m - 1] + (m == 2 && is_leap((int)year));
    d += day - 1;
    return d * 86400u + hour * 3600u + min * 60u + sec;
}

uint32 host_GetCurTimeSec(void) { return g_now; }
void host_set_now(uint32 s) { g_now = s; }
uint32 host_now(void) { return g_now; }
void host_TM_GetTime(SCI_TIME_T *t) { MMI_TM_T tm; host_Second2Tm(&tm, g_now); t->sec = tm.tm_sec; t->min = tm.tm_min; t->hour = tm.tm_hour; }
void host_TM_GetDate(SCI_DATE_T *d) { MMI_TM_T tm; host_Second2Tm(&tm, g_now); d->mday = tm.tm_mday; d->mon = tm.tm_mon; d->year = tm.tm_year; d->wday = tm.tm_wday; }

/* ---------------- UTF-8 ---------------- */
uint16 host_utf8_to_w(const char *u, wchar *out, uint16 cap) {
    uint16 n = 0;
    const uint8 *p = (const uint8 *)u;
    while (*p && n + 1 < cap) {
        uint32 c = *p++;
        if (c >= 0xE0) { c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
        else if (c >= 0xC0) { c = ((c & 0x1F) << 6) | (p[0] & 0x3F); p += 1; }
        out[n++] = (wchar)c;
    }
    out[n] = 0;
    return n;
}

/* ---------------- Base de datos de SMS + NV ---------------- */
#define DB_MAX 2200
#define PART_CHARS_GSM 153
#define PART_CHARS_UCS 67
typedef struct {
    int used;
    uint8 storage;   /* MN_SMS_STORAGE_ME / _SIM */
    uint8 box, mo_mt, sim, ucs2, nparts, total, falta, dcs;
    char num[32];
    uint32 time;
    wchar body[1000];
    uint16 len;
    uint16 rec[8];
    MMISMS_STATE_T *node[8];
    uint8 en_lista;  /* 0 = fuera de la lista de Stock, 1 = no leidos (o unica), 2 = leidos */
    uint8 nviva;     /* partes que siguen en la lista (node[0..nviva-1]) */
} DbMsg;
static DbMsg g_db[DB_MAX];
static int g_lista_sucia = 1; /* hay que rearmar las bandejas y los enlaces +0x60 */
static int g_db_n = 0;
static int g_rec_owner[MMISMS_MAX_ME_NUM_V2];   /* rec_id -> id de mensaje + 1 */
static uint8 g_rec_part[MMISMS_MAX_ME_NUM_V2];
static int g_del_ids[DB_MAX], g_del_n = 0;
static uint8 g_rec_tag[MMISMS_MAX_ME_NUM_V2][8]; /* bytes +0xC8..+0xCF (sello RTC) */
static uint8 g_nv17[800], g_nv8[200];
static int g_newest_first = 1;
static uint8 g_concat_ref = 1;

void host_db_set_box_order_newest_first(int y) { g_newest_first = y; }

static int free_rec(void) {
    for (int i = 0; i < (int)MMISMS_MAX_ME_NUM_V2; i++) if (!g_rec_owner[i]) return i;
    return -1;
}

static int is_gsm_basic(wchar c) {
    if (c < 0x80) return !(c == '`' || c == '{' || c == '}' || c == '[' || c == ']' || c == '~' || c == '\\' || c == '|' || c == '^');
    switch (c) { case 0xA1: case 0xBF: case 0xD1: case 0xF1: case 0xE9: case 0xE8: case 0xE0: case 0xFC:
                 case 0xF9: case 0xE4: case 0xF6: case 0xC9: case 0xE7: case 0xA3: case 0xA5: return 1; }
    return 0;
}

static void bcd_encode(const char *num, uint8 *ton, uint8 *digits_out, uint8 *ndig) {
    const char *p = num;
    *ton = 0x81;
    if (*p == '+') { *ton = 0x91; p++; }
    uint8 n = 0;
    for (; *p; p++) {
        if (*p < '0' || *p > '9') continue;
        uint8 d = (uint8)(*p - '0');
        if (n & 1) digits_out[n / 2] |= (uint8)(d << 4); else digits_out[n / 2] = (uint8)(0xF0 | d);
        n++;
    }
    *ndig = n;
}

static int is_alpha_num(const char *n) { for (; *n; n++) if ((*n >= 'A' && *n <= 'Z') || (*n >= 'a' && *n <= 'z')) return 1; return 0; }

static void gsm_pack(const uint8 *sept, int n, int skip_bits, uint8 *out) {
    for (int i = 0; i < n; i++) {
        int bit = skip_bits + i * 7;
        out[bit / 8] |= (uint8)(sept[i] << (bit % 8));
        if (bit % 8 > 1) out[bit / 8 + 1] |= (uint8)(sept[i] >> (8 - bit % 8));
    }
}

static uint8 ucs_to_gsm(wchar c) {
    switch (c) {
        case '@': return 0x00; case 0xA3: return 0x01; case '$': return 0x02; case 0xA5: return 0x03; case 0xE8: return 0x04;
        case 0xE9: return 0x05; case 0xF9: return 0x06; case '\n': return 0x0A; case '_': return 0x11; case 0xC9: return 0x1F;
        case 0xA1: return 0x40; case 0xD1: return 0x5D; case 0xBF: return 0x60; case 0xE4: return 0x7B; case 0xF6: return 0x7C;
        case 0xF1: return 0x7D; case 0xFC: return 0x7E; case 0xE0: return 0x7F;
    }
    return (uint8)(c & 0x7F);
}

/* Construye el registro NV (0xE8 B) con TPDU real: SMS-DELIVER (MT) o SMS-SUBMIT (MO) */
static void build_nv_record(const DbMsg *m, int part, uint8 *rec) {
    memset(rec, 0, 0xE8);
    uint8 *t = rec + 0x12;
    int pos = 0;
    int mo = m->mo_mt >= 5;
    int udhi = m->total > 1;
    t[pos++] = (uint8)((mo ? 0x01 : 0x04) | (udhi ? 0x40 : 0));
    if (mo) t[pos++] = 0x00; /* MR */
    if (is_alpha_num(m->num)) {
        uint8 sept[16]; int n = 0;
        for (const char *p = m->num; *p && n < 11; p++) sept[n++] = (uint8)*p;
        t[pos++] = (uint8)((n * 7 + 3) / 4); t[pos++] = 0xD0;
        uint8 buf[12] = { 0 }; gsm_pack(sept, n, 0, buf);
        int nb = (n * 7 + 7) / 8; memcpy(&t[pos], buf, nb); pos += nb;
    } else {
        uint8 ton, dig[12] = { 0 }, nd;
        bcd_encode(m->num, &ton, dig, &nd);
        t[pos++] = nd; t[pos++] = ton; memcpy(&t[pos], dig, (nd + 1) / 2); pos += (nd + 1) / 2;
    }
    t[pos++] = 0x00; /* PID */
    t[pos++] = m->dcs ? m->dcs : m->ucs2 ? 0x08 : 0x00;
    if (!mo) { memset(&t[pos], 0x11, 7); pos += 7; }
    int per = m->ucs2 ? PART_CHARS_UCS : PART_CHARS_GSM;
    if (m->total == 1) per = m->ucs2 ? 70 : 160;
    int start = part * per;
    int cnt = m->len - start; if (cnt > per) cnt = per; if (cnt < 0) cnt = 0;
    uint8 *udl = &t[pos++];
    uint8 *ud = &t[pos];
    int udh_len = 0;
    if (udhi) { ud[0] = 5; ud[1] = 0; ud[2] = 3; ud[3] = g_concat_ref; ud[4] = m->total; ud[5] = (uint8)(part + 1); udh_len = 6; }
    if (m->ucs2) {
        for (int i = 0; i < cnt; i++) { ud[udh_len + 2 * i] = (uint8)(m->body[start + i] >> 8); ud[udh_len + 2 * i + 1] = (uint8)m->body[start + i]; }
        *udl = (uint8)(udh_len + 2 * cnt);
    } else {
        uint8 sept[170]; int n = 0;
        for (int i = 0; i < cnt; i++) sept[n++] = ucs_to_gsm(m->body[start + i]);
        int skip_sept = udh_len ? (udh_len * 8 + 6) / 7 : 0;
        gsm_pack(sept, n, skip_sept * 7, ud);
        *udl = (uint8)(skip_sept + n);
    }
}

static uint32 node_flag(const DbMsg *m) {
    uint32 f = m->storage;
    f = STATE_SET_MO_MT(f, m->mo_mt);
    if (m->total > 1) f |= (1u << 7) | (m->falta ? 0u : 1u << 8); /* largo, y completo */
    f |= ((uint32)m->sim & 7u) << 12; /* 0x88b5b800: bits 12-14 en telefono y en SIM; 18-20 es la carpeta */
    return f;
}

static MMISMS_STATE_T *node_alloc(void) {
    MMISMS_STATE_T *n = (MMISMS_STATE_T *)g_node_top;
    g_node_top += (sizeof(MMISMS_STATE_T) + 15u) & ~15u;
    memset(n, 0, sizeof(*n));
    return n;
}

static void db_build_nodes(int id) {
    DbMsg *m = &g_db[id];
    MMISMS_STATE_T *prev = NULL;
    for (int p = 0; p < m->nparts; p++) {
        MMISMS_STATE_T *n = m->node[p] ? m->node[p] : node_alloc();
        memset(n, 0, sizeof(*n));
        n->time = m->time;
        n->record_id = m->rec[p];
        n->flag = node_flag(m);
        uint8 ton, dig[12] = { 0 }, nd;
        if (!is_alpha_num(m->num)) {
            bcd_encode(m->num, &ton, dig, &nd);
            /* Igual que Stock: [0] = bytes BCD (sin contar el tipo), [1] = tipo, [2..] = digitos */
            n->addr_raw[0] = (uint8)((nd + 1) / 2); n->addr_raw[1] = ton; memcpy(&n->addr_raw[2], dig, (nd + 1) / 2);
        } else {
            /* Remitente alfanumerico (verificado en V05): TON 5 sin bit alto y GSM-7 desempaquetado */
            uint8 k = 0;
            for (const char *p = m->num; *p && k < 20; p++) n->addr_raw[2 + k++] = ucs_to_gsm((wchar)(uint8)*p);
            n->addr_raw[0] = k; n->addr_raw[1] = 0x50;
        }
        uint16 pl = m->len < 14 ? m->len : 14;
        memcpy(n->preview, m->body + p * (m->ucs2 ? PART_CHARS_UCS : PART_CHARS_GSM) * (m->nparts > 1), pl * 2);
        n->preview_len = (uint8)pl;
        n->longsms_seq = (uint16)(id + 1);
        n->longsms_max = m->total;
        n->longsms_cur = (uint8)(p + 1);
        if (prev) prev->longsms_next = n;
        prev = n;
        m->node[p] = n;
    }
    m->nviva = m->nparts;
    m->en_lista = (m->mo_mt == MMISMS_MT_HAVE_READ || m->mo_mt == MMISMS_MT_SR_HAVE_READ) ? 2 : 1;
}

/* Falta la parte p (desde 0) de un mensaje largo: no llego nunca */
void host_db_perder_parte(int id, int p) {
    DbMsg *m = &g_db[id];
    g_rec_owner[m->rec[p]] = 0;
    MMISMS_STATE_T *n = m->node[p];
    if (p > 0) m->node[p - 1]->longsms_next = n->longsms_next;
    memset(n, 0, sizeof(*n));
    for (int q = p; q + 1 < m->nviva; q++) { m->node[q] = m->node[q + 1]; m->rec[q] = m->rec[q + 1]; }
    m->nviva--; m->falta = 1;
    m->nparts = m->nviva;
    g_lista_sucia = 1;
}
/* Reescribe el DCS guardado (avisos de casilla, clase de mensaje) */
void host_db_dcs(int id, uint8 dcs) { g_db[id].dcs = dcs; }

int host_db_add(const HostSmsSpec *s) {
    if (g_db_n >= DB_MAX) return -1;
    DbMsg *m = &g_db[g_db_n];
    memset(m, 0, sizeof(*m));
    strncpy(m->num, s->num, sizeof(m->num) - 1);
    m->box = s->box; m->sim = s->sim; m->time = s->time;
    m->mo_mt = (s->box == 1) ? (s->unread ? MMISMS_MT_NOT_READ : MMISMS_MT_HAVE_READ)
             : (s->box == 2) ? 5 : (s->box == 3) ? 6 : 7; /* numeros del V05 (0x88b3c4b6), a proposito sin usar nuestro header */
    m->storage = MN_SMS_STORAGE_ME;
    m->len = host_utf8_to_w(s->utf8, m->body, 1000);
    m->ucs2 = 0;
    for (int i = 0; i < m->len; i++) if (!is_gsm_basic(m->body[i])) m->ucs2 = 1;
    int single = m->ucs2 ? 70 : 160, per = m->ucs2 ? PART_CHARS_UCS : PART_CHARS_GSM;
    m->nparts = (uint8)(m->len <= single ? 1 : (m->len + per - 1) / per);
    if (m->nparts > 8) m->nparts = 8;
    m->total = m->nparts;
    for (int p = 0; p < m->nparts; p++) {
        int r = free_rec();
        if (r < 0) { for (int q = 0; q < p; q++) g_rec_owner[m->rec[q]] = 0; return -1; }
        m->rec[p] = (uint16)r; g_rec_owner[r] = g_db_n + 1; g_rec_part[r] = (uint8)p;
        memset(g_rec_tag[r], 0, 8);   /* Stock escribe el registro entero: el sello viejo no queda */
    }
    g_concat_ref++;
    m->used = 1;
    db_build_nodes(g_db_n);
    g_lista_sucia = 1;
    return g_db_n++;
}

int host_db_add_sim(const HostSmsSpec *s, uint16 sim_index) {
    int id = host_db_add(s);
    if (id < 0) return -1;
    DbMsg *m = &g_db[id];
    for (int p = 0; p < m->nparts; p++) g_rec_owner[m->rec[p]] = 0; /* no ocupa memoria del telefono */
    m->storage = MN_SMS_STORAGE_SIM;
    m->nparts = m->total = 1;
    m->rec[0] = sim_index;
    db_build_nodes(id);
    g_lista_sucia = 1;
    m->node[0]->longsms_next = NULL;
    return id;
}

static void db_delete(DbMsg *m);
void host_stock_delete(int id) { if (host_db_exists(id)) { db_delete(&g_db[id]); g_db[id].en_lista = 0; g_del_n--; } }
int host_db_in_list(int id) { return g_db[id].en_lista; }
int host_db_sim(int id) { return g_db[id].sim; }
int host_db_failed(int id) { return g_db[id].box == 3; }
const char *host_db_text(int id) {
    static char u[3100]; int p = 0;
    for (int i = 0; i < g_db[id].len; i++) { wchar c = g_db[id].body[i]; if (c < 0x80) u[p++] = (char)c; else if (c < 0x800) { u[p++] = (char)(0xC0 | (c >> 6)); u[p++] = (char)(0x80 | (c & 63)); }
        else { u[p++] = (char)(0xE0 | (c >> 12)); u[p++] = (char)(0x80 | ((c >> 6) & 63)); u[p++] = (char)(0x80 | (c & 63)); } }
    u[p] = 0; return u;
}
int host_db_total(void) { return g_db_n; }
int host_db_exists(int id) { return id >= 0 && id < g_db_n && g_db[id].used; }
int host_db_unread(int id) { return g_db[id].mo_mt == MMISMS_MT_NOT_READ; }
uint32 host_db_time_of(int id) { return g_db[id].time; }
MMISMS_STATE_T *host_db_node(int id) { return g_db[id].node[0]; }
const char *host_db_num(int id) { return g_db[id].num; }

int host_db_count_records(void) { int n = 0; for (int i = 0; i < (int)MMISMS_MAX_ME_NUM_V2; i++) if (g_rec_owner[i]) n++; return n; }
int host_db_count_msgs(void) { int n = 0; for (int i = 0; i < g_db_n; i++) if (g_db[i].used) n++; return n; }

static int box_list(uint32 box, int *ids, int cap) {
    int n = 0;
    for (int i = 0; i < g_db_n && n < cap; i++) {
        if (!g_db[i].en_lista || g_db[i].box != box) continue; /* borrado pero sin sacar de la lista = fantasma, como en Stock */
        ids[n++] = i;
    }
    /* orden por hora (como el MMISMS: mas nuevo primero por defecto) */
    for (int i = 1; i < n; i++) { int v = ids[i], j = i;
        while (j > 0 && (g_db[ids[j-1]].en_lista != g_db[v].en_lista ? g_db[ids[j-1]].en_lista > g_db[v].en_lista : g_newest_first ? g_db[ids[j-1]].time < g_db[v].time : g_db[ids[j-1]].time > g_db[v].time)) { ids[j] = ids[j-1]; j--; }
        ids[j] = v; }
    return n;
}

static int g_box_cache[5][DB_MAX];
static int g_box_n[5];
static void refresh_boxes(void) {
    if (!g_lista_sucia) return;
    g_lista_sucia = 0;
    for (uint32 b = 1; b <= 4; b++) {
        int n = g_box_n[b] = box_list(b, g_box_cache[b], DB_MAX);
        /* +0x60 enlaza cada sublista (no leidos / leidos); el ultimo de cada una apunta a 0 */
        for (int i = 0; i < n; i++) {
            DbMsg *m = &g_db[g_box_cache[b][i]], *q = i + 1 < n ? &g_db[g_box_cache[b][i + 1]] : NULL;
            m->node[0]->next_ptr = (q && q->en_lista == m->en_lista) ? q->node[0] : NULL;
        }
    }
}

uint32 host_SMS_IsInit(void) { return 1; }
uint32 host_SMS_IsOrderReady(void) { return 1; }
uint16 host_GetBoxCount(uint32 box) { if (box < 1 || box > 4) return 0; refresh_boxes(); return (uint16)g_box_n[box]; }
static uint32 g_box_calls = 0;
uint32 host_box_calls(void) { return g_box_calls; }
MMISMS_STATE_T *host_GetOrderByBox(uint32 box, uint16 idx) {
    g_box_calls++;
    if (box < 1 || box > 4) return NULL;
    refresh_boxes();
    if (idx >= g_box_n[box]) return NULL;
    return g_db[g_box_cache[box][idx]].node[0];
}

static DbMsg *db_by_node(const MMISMS_STATE_T *st) {
    for (int i = 0; i < g_db_n; i++) if (g_db[i].en_lista) for (int p = 0; p < g_db[i].nviva; p++) if (g_db[i].node[p] == st) return &g_db[i];
    return NULL;
}

/* --- Lista de Stock: sacar (0x88b3c388) y cambiar de estado (0x88b3cd92) ---
 * El original elige la sublista por el estado que dice el nodo: si no coincide con aquella en la
 * que esta, pisa la cabeza de la otra. Aca se cuenta como falta. */
static int g_faltas_lista = 0;
int host_list_faults(void) { return g_faltas_lista; }
static uint8 sublista_de(uint32 flag) { uint32 e = STATE_MO_MT(flag); return (e == MMISMS_MT_HAVE_READ || e == MMISMS_MT_SR_HAVE_READ) ? 2 : 1; }
uint32 host_UnlinkOrder(MMISMS_STATE_T *n) {
    if (!n) return 0;
    DbMsg *m = db_by_node(n);
    if (!m) { g_faltas_lista++; return 0; }
    if (sublista_de(n->flag) != m->en_lista) g_faltas_lista++;
    int p = 0;
    while (m->node[p] != n) p++;
    if (p > 0) m->node[p - 1]->longsms_next = n->longsms_next;
    for (int q = p; q + 1 < m->nviva; q++) m->node[q] = m->node[q + 1];
    if (--m->nviva == 0) m->en_lista = 0;
    memset(n, 0, sizeof(*n));
    g_lista_sucia = 1;
    return 1;
}
uint32 host_ChangeOrder(MMISMS_STATE_T *n, MMISMS_STATE_T *nuevo) {
    DbMsg *m = n ? db_by_node(n) : NULL;
    if (!m || !nuevo) { g_faltas_lista++; return 0; }
    int p = 0;
    while (m->node[p] != n) p++;
    if (p == 0 && sublista_de(n->flag) != m->en_lista) g_faltas_lista++;
    MMISMS_STATE_T *x = node_alloc(), *sig = n->longsms_next;
    *x = *nuevo;
    x->next_ptr = NULL;
    x->longsms_next = sig;
    if (p > 0) m->node[p - 1]->longsms_next = x;
    m->node[p] = x;
    if (p == 0) m->en_lista = sublista_de(x->flag);
    if (p == 0 && m->falta) for (int q = 1; q < m->nviva; q++) { /* incompleto: Stock junta las demas partes con esta (0x88b3cac0) */
        MMISMS_STATE_T *y = node_alloc();
        *y = *m->node[q]; y->flag = STATE_SET_MO_MT(y->flag, STATE_MO_MT(x->flag));
        memset(m->node[q], 0, sizeof(*y));
        m->node[q - 1]->longsms_next = y; m->node[q] = y;
    }
    memset(n, 0, sizeof(*n));
    g_lista_sucia = 1;
    return 1;
}

uint32 host_GetAddrByOrder(const MMISMS_STATE_T *st, uint32 *sim, char *out, uint32 max) {
    DbMsg *m = db_by_node(st);
    if (!m) return 0;
    if (is_alpha_num(m->num)) return 0; /* 0x88388ffc: TON 5 -> devuelve 0 sin tocar 'out' */
    if (sim) *sim = m->sim;
    strncpy(out, m->num, max); out[max] = 0;
    return (uint32)strlen(out);
}

uint8 host_NV_ReadSmsItem(uint16 rec, MMISMS_NV_RECORD_T *out) {
    g_st.nv_sms_reads++;
    if (rec >= MMISMS_MAX_ME_NUM_V2 || !g_rec_owner[rec]) return 0;
    build_nv_record(&g_db[g_rec_owner[rec] - 1], g_rec_part[rec], out->raw);
    memcpy(&out->raw[0xC8], g_rec_tag[rec], 8);
    return 1;
}

/* Items NV propios (configuracion del dictado) */
#define NVX 32
static struct { uint16 id, len; uint8 b[1024]; } g_nvx[NVX];
uint8 host_nv_falla = 0;

uint32 host_EFS_NvRead(uint16 id, uint16 len, void *buf) {
    g_st.efs_reads++;
    for (int i = 0; i < NVX; i++) if (g_nvx[i].id == id && id && g_nvx[i].len == len) { memcpy(buf, g_nvx[i].b, len); return 0; }
    if (id >= NV_SMS_BASE_ME_ID && id < NV_SMS_BASE_ME_ID + MMISMS_MAX_ME_NUM_V2 && len >= 0xD0) {
        uint16 rec = (uint16)(id - NV_SMS_BASE_ME_ID);
        if (!g_rec_owner[rec]) return 1;
        build_nv_record(&g_db[g_rec_owner[rec] - 1], g_rec_part[rec], buf);
        memcpy((uint8 *)buf + 0xC8, g_rec_tag[rec], 8);
        return 0;
    }
    return 1;
}

uint32 host_EFS_NvWrite(uint16 id, uint16 len, const void *buf, uint8 async) {
    (void)async;
    if ((id < NV_SMS_BASE_ME_ID || id >= NV_SMS_BASE_ME_ID + MMISMS_MAX_ME_NUM_V2) && len <= 1024) {
        if (host_nv_falla) return 1;
        for (int i = 0; i < NVX; i++) if (g_nvx[i].id == id || !g_nvx[i].id) { g_nvx[i].id = id; g_nvx[i].len = len; memcpy(g_nvx[i].b, buf, len); return 0; }
        return 1;
    }
    if (id >= NV_SMS_BASE_ME_ID && id < NV_SMS_BASE_ME_ID + MMISMS_MAX_ME_NUM_V2 && len >= 0xD0) {
        memcpy(g_rec_tag[id - NV_SMS_BASE_ME_ID], (const uint8 *)buf + 0xC8, 8);
        return 0;
    }
    return 1;
}

uint32 host_MMINV_Read(uint32 item, void *buf) {
    if (item == NV_SMS_PARAM_ITEM_ID) { memcpy(buf, g_nv17, 800); return 0; }
    if (item == NV_SMS_LOCK_ITEM_ID) { memcpy(buf, g_nv8, 200); return 0; }
    return 1;
}
uint32 host_MMINV_Write(uint32 item, const void *buf) {
    if (item == NV_SMS_PARAM_ITEM_ID) { memcpy(g_nv17, buf, 800); return 0; }
    if (item == NV_SMS_LOCK_ITEM_ID) { memcpy(g_nv8, buf, 200); return 0; }
    return 1;
}

int host_deleted_count(void) { return g_del_n; }
int host_deleted_id(int i) { return g_del_ids[i]; }
static void db_delete(DbMsg *m) {
    if (m->storage == MN_SMS_STORAGE_ME) {
        for (int p = 0; p < m->nparts; p++) { g_rec_owner[m->rec[p]] = 0; memset(g_rec_tag[m->rec[p]], 0, 8); }
    }
    m->used = 0;
    g_lista_sucia = 1;
    if (g_del_n < DB_MAX) g_del_ids[g_del_n++] = (int)(m - g_db);
}

/* Cada cambio deja una confirmacion (0xA1C3) en la cola de la tarea de pantalla, que tiene 500
 * lugares y solo se vacia cuando volvemos al sistema. Si se llena, el telefono se reinicia. */
static int g_cnf_cola = 0, g_cnf_max = 0;
int host_cnf_max(void) { return g_cnf_max; }
static int cnf_step(void) { if (!g_cnf_cola) return 0; g_cnf_cola--; sms_v2_on_status_cnf(); return 1; }

uint32 host_MNSMS_UpdateSmsStatus(uint32 sim, uint32 storage, uint16 rec, uint32 st) {
    DbMsg *m = NULL;
    if (++g_cnf_cola > g_cnf_max) g_cnf_max = g_cnf_cola;
    if (storage == MN_SMS_STORAGE_SIM) {
        for (int i = 0; i < g_db_n; i++) {
            if (g_db[i].used && g_db[i].storage == MN_SMS_STORAGE_SIM && g_db[i].sim == sim && g_db[i].rec[0] == rec) m = &g_db[i];
        }
        if (!m) return 0;
    } else {
        if (storage != MN_SMS_STORAGE_ME || rec >= MMISMS_MAX_ME_NUM_V2 || !g_rec_owner[rec]) return 0;
        m = &g_db[g_rec_owner[rec] - 1];
    }
    if (st == MN_SMS_FREE_SPACE) db_delete(m);
    else if (st == MN_SMS_MT_READED && m->mo_mt == MMISMS_MT_NOT_READ) m->mo_mt = MMISMS_MT_HAVE_READ;
    else if (st == MN_SMS_MT_TO_BE_READ && m->mo_mt == MMISMS_MT_HAVE_READ) m->mo_mt = MMISMS_MT_NOT_READ;
    return 1;
}
uint32 host_MNSMS_GetSmsNum(uint32 sim, uint32 storage, uint16 *mx, uint16 *us) { (void)sim; (void)storage; *mx = 50; *us = 0; return 1; }
void host_UpdateSmsIcon(uint32 f) { (void)f; }
uint8 host_IsSimOk(uint32 s) { return s < 2 ? g_sim_ok[s] : 0; }
void host_set_sims(uint8 a, uint8 b) { g_sim_ok[0] = a; g_sim_ok[1] = b; }

/* ---------------- Agenda ---------------- */
typedef struct { wchar name[32]; uint16 len; char num[24]; } PbEnt;
static PbEnt g_pb[64];
static int g_pb_n = 0;
void host_pb_add(const char *name, const char *num) {
    PbEnt *e = &g_pb[g_pb_n++];
    e->len = host_utf8_to_w(name, e->name, 32);
    strncpy(e->num, num, 23);
}
static const PbEnt *pb_find(const char *num) {
    g_st.pb_lookups++;
    char k1[SMSV2_KEY_MAX], k2[SMSV2_KEY_MAX];
    sms_v2_normalize_number(num, k1, sizeof(k1));
    for (int i = 0; i < g_pb_n; i++) { sms_v2_normalize_number(g_pb[i].num, k2, sizeof(k2)); if (!strcmp(k1, k2)) return &g_pb[i]; }
    return NULL;
}
static uint32 pb_fill(const PbEnt *e, MMI_STRING_T *out, uint32 max) {
    if (!e || !out || !out->wstr_ptr) return 0;
    uint16 n = e->len < max ? e->len : (uint16)max;
    memcpy((void *)out->wstr_ptr, e->name, n * 2);
    out->wstr_len = n;
    return 1;
}
uint8 host_GetPBName(const uint8 *num, MMI_STRING_T *out, uint16 max) { return (uint8)pb_fill(pb_find((const char *)num), out, max); }
uint32 host_PB_GetNameByNumber(const void *bcd, MMI_STRING_T *out, uint32 max, uint32 z) {
    (void)z;
    const uint8 *b = bcd; char num[40]; int p = 0;
    if ((b[1] >> 4) == 5) return 0;
    if (b[1] == 0x91) num[p++] = '+';
    for (int i = 0; i < b[0] && p < 36; i++) { uint8 lo = b[2 + i] & 15, hi = b[2 + i] >> 4; if (lo > 9) break; num[p++] = '0' + lo; if (hi > 9) break; num[p++] = '0' + hi; }
    num[p] = 0;
    return pb_fill(pb_find(num), out, max);
}
void host_GetPBName_Stock(const MMISMS_STATE_T *st, MMI_STRING_T *out, uint16 max) {
    DbMsg *m = db_by_node(st);
    if (m) pb_fill(pb_find(m->num), out, max);
}

/* ---------------- Envio ---------------- */
#define SENT_MAX 4096
typedef struct { char num[48]; char *body; } SentRec;
static SentRec g_sent[SENT_MAX];
static int g_sent_n = 0;
int host_sent_count(void) { return g_sent_n; }
const char *host_sent_num(int i) { return g_sent[i].num; }
const char *host_sent_body(int i) { return g_sent[i].body; }

static char g_dest_num[48];
static int g_send_mode = HOST_SEND_OK, g_hold_cnf = 0, g_rec_at_cnf = 0;
void host_set_send_mode(int m) { g_send_mode = m; }
void host_set_send_latency(int hold, int at_cnf) { g_hold_cnf = hold; g_rec_at_cnf = at_cnf; }
void host_ClearDestList(void) { g_dest_num[0] = 0; }
uint8 host_AppendDestAddr(const char *num, uint8 len, void *d) { (void)d; memcpy(g_dest_num, num, len); g_dest_num[len] = 0; return 1; }

typedef struct { int mode, sim, rec_done; char num[48]; char body[1200]; } PendSend;
static PendSend g_pend[16];
static int g_pend_n = 0;

static void send_store(PendSend *p) {
    if (p->rec_done) return;
    p->rec_done = 1;
    if (p->mode == HOST_SEND_OK_NOSAVE || p->mode == HOST_SEND_FAIL_NOSAVE) return;
    HostSmsSpec s = { p->num, (uint8)(p->mode == HOST_SEND_FAIL ? 3 : 2), 0, (uint8)p->sim, g_now, p->body };
    host_db_add(&s);
}

void host_send_cnf(void) {
    if (!g_pend_n) return;
    PendSend p = g_pend[0];
    memmove(&g_pend[0], &g_pend[1], (size_t)(--g_pend_n) * sizeof(PendSend));
    send_store(&p);
    int ok = (p.mode == HOST_SEND_OK || p.mode == HOST_SEND_OK_NOSAVE);
    sms_v2_on_send_cnf((uint32)ok, (uint32)p.sim);
}

uint32 host_SendSmsWithData(uint32 sim, uint8 resend, const void *dest, const wchar *w, uint32 wl, const void *cb) {
    (void)dest; (void)cb;
    if (g_send_mode == HOST_SEND_REFUSED || g_pend_n >= 16) return 0;
    g_st.sends++;
    PendSend *q = &g_pend[g_pend_n++];
    memset(q, 0, sizeof(*q));
    int p = 0;
    for (uint32 i = 0; i < wl && p < 1190; i++) { wchar c = w[i]; if (c < 0x80) q->body[p++] = (char)c; else if (c < 0x800) { q->body[p++] = (char)(0xC0 | (c >> 6)); q->body[p++] = (char)(0x80 | (c & 63)); }
        else { q->body[p++] = (char)(0xE0 | (c >> 12)); q->body[p++] = (char)(0x80 | ((c >> 6) & 63)); q->body[p++] = (char)(0x80 | (c & 63)); } }
    q->body[p] = 0;
    if (resend) strcpy(q->body, "(TEXTO DE OTRO SMS)"); /* 0x88b41326: con is_resend ignora el texto y copia el ultimo leido */
    q->sim = (int)sim;
    q->mode = g_send_mode;
    strcpy(q->num, g_dest_num);
    strcpy(g_last_sent, q->body);
    if (g_sent_n < SENT_MAX) { strcpy(g_sent[g_sent_n].num, g_dest_num); g_sent[g_sent_n].body = strdup(q->body); g_sent_n++; }
    if (!g_rec_at_cnf) send_store(q);
    return 1;
}
uint32 host_MakeCall(uint32 sim, const uint8 *n, uint16 l, uint32 a, uint32 b, uint32 c, uint32 d, uint32 e) {
    (void)sim; (void)n; (void)l; (void)a; (void)b; (void)c; (void)d; (void)e; g_st.calls_made++; return 1;
}
/* Lectura asincrona (SMS en SIM): el aviso llega por la cola, como en el telefono */
static struct { void (*cb)(void *); uint32 win; int id; int pending; } g_rd;
static int g_rd_cur = -1;
uint32 host_SMS_ReadByOrder(const MMISMS_STATE_T *st, void (*cb)(void *), uint32 z, uint32 w) {
    (void)z;
    DbMsg *m = db_by_node(st);
    g_rd.cb = cb; g_rd.win = w; g_rd.id = m ? (int)(m - g_db) : -1; g_rd.pending = 1;
    return 1;
}
static int read_done_step(void) {
    if (!g_rd.pending) return 0;
    g_rd.pending = 0;
    uint32 p[8] = { 0 };
    g_rd_cur = g_rd.id;
    p[0] = (g_rd.id >= 0 && g_db[g_rd.id].used) ? 1u : 0u;
    p[4] = g_rd.win; /* +0x10 */
    g_rd.cb(p);
    return 1;
}
void host_SMS_GetReadContent(void *blk) { memset(blk, 0, 0x728); memcpy(blk, &g_rd_cur, sizeof(int)); }
void host_SMS_ExtractReadBody(const void *blk, wchar *w, uint16 *n) {
    int id; memcpy(&id, blk, sizeof(int));
    *n = 0;
    if (id < 0) return;
    memcpy(w, g_db[id].body, g_db[id].len * 2u); w[g_db[id].len] = 0; *n = g_db[id].len;
}

/* ---------------- Dictado simulado ---------------- */
static struct { char txt[4000]; uint16 delay, waited; uint8 err, fails_left, avail, audio, rec, busy; int starts, retries; } g_v = { "Hola, ya estoy saliendo para all\xC3\xA1. Llego en 20 minutos.", 8, 0, 0, 0, 1, 0, 0, 0, 0, 0 };
void host_voice_script(const char *u, uint16 delay, uint8 err, uint8 fails) { strncpy(g_v.txt, u, sizeof(g_v.txt) - 1); g_v.delay = delay; g_v.err = err; g_v.fails_left = fails; }
void host_voice_set_available(uint8 y) { g_v.avail = y; }
int host_voice_starts(void) { return g_v.starts; }
int host_voice_retries(void) { return g_v.retries; }
int host_voice_has_audio(void) { return g_v.audio; }
uint8 host_voice_available(void) { return g_v.avail; }
uint8 host_voice_start(void) { if (g_v.err == VOICE_ERR_MIC) return 0; g_v.starts++; g_v.rec = 1; g_v.audio = 0; g_v.busy = 0; return 1; }
void host_voice_tick(void) { if (g_v.busy && g_v.waited < 0xFFF0) g_v.waited++; }
uint8 host_voice_status(void) { return g_v.rec ? VOICE_ST_GRABA : 0u; }
uint8 host_voice_level(void) { return (uint8)((g_ms / 100 * 5u + 3u) % 8u); }
uint8 host_voice_stop(void) { if (!g_v.rec) return 0; g_v.rec = 0; g_v.audio = 1; g_v.busy = 1; g_v.waited = 0; return 1; }
uint8 host_voice_poll(const wchar **txt, uint16 *len) {
    static wchar out[4000];
    if (!g_v.busy) return VOICE_POLL_ERROR;
    if (g_v.waited < g_v.delay) return VOICE_POLL_WAIT;
    if (g_v.err && g_v.fails_left) { g_v.fails_left--; g_v.busy = 0; return VOICE_POLL_ERROR; }
    *len = host_utf8_to_w(g_v.txt, out, 4000); *txt = out; g_v.busy = 0; g_v.audio = 0;
    return VOICE_POLL_DONE;
}
uint8 host_voice_progress(void) {
    if (g_v.err == VOICE_ERR_NET && g_v.fails_left) return VOICE_PROGRESS_NO_NET;
    uint32 half = g_v.delay / 2u + 1u;
    return g_v.waited >= half ? VOICE_PROGRESS_SERVER : (uint8)(g_v.waited * 100u / half);
}
uint8 host_voice_last_error(void) { return g_v.err; }
uint8 host_voice_retry(void) { if (!g_v.audio) return 0; g_v.retries++; g_v.busy = 1; g_v.waited = 0; return 1; }
void host_voice_cancel(void) { g_v.rec = 0; g_v.audio = 0; g_v.busy = 0; }

/* ---------------- Framebuffer + texto ---------------- */
static uint16 g_fb[LCD_H][LCD_W];

static void put_px(int x, int y, uint16 c) { if (x >= 0 && x < LCD_W && y >= 0 && y < LCD_H) g_fb[y][x] = c; }

void host_GUI_FillRect(const GUI_LCD_DEV_INFO *dev, GUI_RECT_T r, uint16 c) {
    (void)dev;
    if (r.top < 18) g_sb_violations++;
    for (int y = r.top; y <= r.bottom; y++) for (int x = r.left; x <= r.right; x++) put_px(x, y, c);
}
void host_StoreUpdateRect(const GUI_LCD_DEV_INFO *dev, GUI_RECT_T r) { (void)dev; (void)r; g_flushes++; }

typedef struct { uint16 px, h, n; uint16 *cp; uint8 *w; uint32 *off; uint8 *pix; } FontSz;
static FontSz g_fonts[16];
static int g_nfonts = 0;

static void font_load(void) {
    const char *paths[] = { "font_atlas.bin", "host_sim/font_atlas.bin", "../host_sim/font_atlas.bin", NULL };
    FILE *f = NULL;
    for (int i = 0; paths[i] && !f; i++) f = fopen(paths[i], "rb");
    if (!f) { fprintf(stderr, "font_atlas.bin no encontrado\n"); exit(2); }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    uint8 *b = malloc(sz); if (fread(b, 1, sz, f) != (size_t)sz) exit(2); fclose(f);
    uint32 ns; memcpy(&ns, b + 4, 4);
    uint8 *p = b + 8;
    for (uint32 s = 0; s < ns; s++) {
        FontSz *fs = &g_fonts[g_nfonts++];
        memcpy(&fs->px, p, 2); memcpy(&fs->h, p + 2, 2); memcpy(&fs->n, p + 4, 2); p += 6;
        fs->cp = malloc(fs->n * 2); fs->w = malloc(fs->n); fs->off = malloc(fs->n * 4);
        for (int i = 0; i < fs->n; i++) { memcpy(&fs->cp[i], p, 2); fs->w[i] = p[2]; p += 4; }
        uint32 o = 0;
        for (int i = 0; i < fs->n; i++) { fs->off[i] = o; o += fs->w[i] * fs->h; }
        fs->pix = p; p += o;
    }
}

static const FontSz *font_for(uint32 px) {
    const FontSz *best = &g_fonts[0];
    for (int i = 0; i < g_nfonts; i++) if (abs((int)g_fonts[i].px - (int)px) < abs((int)best->px - (int)px)) best = &g_fonts[i];
    return best;
}
static int glyph_idx(const FontSz *f, wchar c) {
    for (int i = 0; i < f->n; i++) if (f->cp[i] == c) return i;
    for (int i = 0; i < f->n; i++) if (f->cp[i] == '?') return i;
    return 0;
}
/* label: de ImageMagick incluye margenes: avance efectivo = ancho - 2 */
static int glyph_adv(const FontSz *f, int gi) { int w = f->w[gi] - 2; return w < 2 ? 2 : w; }

static int text_width(const FontSz *f, const wchar *s, uint16 len) {
    int w = 0;
    for (uint16 i = 0; i < len; i++) w += glyph_adv(f, glyph_idx(f, s[i]));
    return w;
}

uint16 host_GUISTR_Width(const GUISTR_STYLE_T *st, const MMI_STRING_T *str, uint32 state) {
    (void)state;
    return (uint16)text_width(font_for(st->font), str->wstr_ptr, str->wstr_len);
}
uint16 host_GetStringWidth(uint16 font, const wchar *w, uint16 len, uint16 cs) { (void)cs; return (uint16)text_width(font_for(font), w, len); }
uint16 host_GetFontHeight(uint16 font, const wchar *w, uint16 len) { (void)w; (void)len; return font_for(font)->h; }

static uint16 blend565(uint16 bg, uint16 fg, uint8 a) {
    int br = (bg >> 11) & 31, bgg = (bg >> 5) & 63, bb = bg & 31;
    int fr = (fg >> 11) & 31, fgg = (fg >> 5) & 63, fb = fg & 31;
    int r = (fr * a + br * (255 - a)) / 255, g = (fgg * a + bgg * (255 - a)) / 255, b = (fb * a + bb * (255 - a)) / 255;
    return (uint16)((r << 11) | (g << 5) | b);
}

void host_GUISTR_DrawTextInRect(const GUI_LCD_DEV_INFO *dev, const GUI_RECT_T *d, const GUI_RECT_T *c,
                                const MMI_STRING_T *str, const GUISTR_STYLE_T *st, uint32 state, int32 dir) {
    (void)dev; (void)state; (void)dir;
    if (!str || !str->wstr_ptr || !str->wstr_len) return;
    const FontSz *f = font_for(st->font);
    if (c->top < 18) g_sb_violations++;
    int tw = text_width(f, str->wstr_ptr, str->wstr_len);
    int x = d->left;
    if (st->align == ALIGN_RIGHT) x = d->right - tw;
    else if (st->align == ALIGN_HMIDDLE) x = d->left + ((d->right - d->left + 1) - tw) / 2;
    int y = d->top - 1;
    for (uint16 i = 0; i < str->wstr_len; i++) {
        int gi = glyph_idx(f, str->wstr_ptr[i]);
        const uint8 *g = f->pix + f->off[gi];
        for (int yy = 0; yy < f->h; yy++) for (int xx = 0; xx < f->w[gi]; xx++) {
            uint8 a = g[yy * f->w[gi] + xx];
            int px = x + xx - 1, py = y + yy;
            if (!a || px < c->left || px > c->right || py < c->top || py > c->bottom) continue;
            if (px < LCD_W && py < LCD_H && px >= 0 && py >= 0) g_fb[py][px] = blend565(g_fb[py][px], st->font_color, a);
        }
        x += glyph_adv(f, gi);
    }
}

/* ---------------- Ventanas MMK, cola de mensajes, timers ---------------- */
typedef uint32 (*WinProc)(uint32, uint32, const void *);
typedef struct { uint32 id; WinProc proc; uint32 add; } Win;
static Win g_win[24];
static int g_nwin = 0;
typedef struct { uint32 id, msg; const void *param; } QMsg;
static QMsg g_q[256];
static int g_qh = 0, g_qt = 0;
typedef struct { int used; uint8 id; uint32 win, period_ms, next_ms; } Tmr;
static Tmr g_tmr[16];

static int g_sync_focus = 0, g_native_edit = 0;
void host_set_sync_focus(int y) { g_sync_focus = y; }
void host_set_native_edit(int y) { g_native_edit = y; }

/* Control de edicion nativo. Como en Stock V05 (MMK_DispatchMsg 0x88b2919e) la ventana recibe la
 * tecla PRIMERO y el control solo si la ventana devolvio 0. */
#define EDIT_BASE 0x81F00000u
typedef struct { int used; uint32 handle, win; uint8 active; uint16 max, len, cur; uint8 pad[0x88 - 20]; uint32 im; uint32 im_mode; GUI_RECT_T box; uint16 font; wchar txt[1024]; } Edit;
_Static_assert(offsetof(Edit, im) == 0x88, "el puntero de IM va en +0x88 como en Stock");
static const uint8 k_im[5][2] = { { 1, 0x11 }, { 1, 0x01 }, { 1, 0x21 }, { 0, 0x02 }, { 2, 0x11 } }; /* metodo, tipo */
uint32 host_IM_GetMethod(uint32 im) { return k_im[*(uint32 *)im % 5][0]; }
uint32 host_IM_GetType(uint32 im) { return k_im[*(uint32 *)im % 5][1]; }
static Edit *g_ed = (Edit *)EDIT_BASE;
static Edit *edit_by_handle(uint32 h) { for (int i = 0; i < 4; i++) if (g_ed[i].used && g_ed[i].handle == h) return &g_ed[i]; return NULL; }
static Edit *edit_of_win(uint32 w) { for (int i = 0; i < 4; i++) if (g_ed[i].used && g_ed[i].win == w) return &g_ed[i]; return NULL; }
static void edit_destroy_of(uint32 w) { Edit *e = edit_of_win(w); if (e) e->used = 0; }

static uint8 edit_proc(Edit *e, uint32 msg);
static Win *win_find(uint32 id) { for (int i = 0; i < g_nwin; i++) if (g_win[i].id == id) return &g_win[i]; return NULL; }
int host_win_open(uint32 id) { return win_find(id) != NULL; }
uint32 host_top_win(void) { return g_nwin ? g_win[g_nwin - 1].id : 0; }
int host_win_depth(void) { return g_nwin; }

static void post(uint32 id, uint32 msg, const void *p) { g_q[g_qt] = (QMsg){ id, msg, p }; g_qt = (g_qt + 1) & 255; }

uint32 host_MMK_CreateWin(const uint32 *tab, uint32 add) {
    WinProc proc = NULL; uint32 id = 0;
    for (int i = 0; tab[i] != WIN_TAG_END && i < 32; i += 2) {
        if (tab[i] == WIN_TAG_FUNC) proc = (WinProc)tab[i + 1];
        else if (tab[i] == WIN_TAG_ID) id = tab[i + 1];
    }
    if (!proc || win_find(id) || g_nwin >= 24) return 0;
    if (g_nwin) g_win[g_nwin - 1].proc(g_win[g_nwin - 1].id, MSG_LOSE_FOCUS, NULL);
    g_win[g_nwin++] = (Win){ id, proc, add };
    proc(id, MSG_OPEN_WINDOW, NULL);
    return id;
}

uint8 host_MMK_CloseWin(uint32 id) {
    Win *w = win_find(id);
    if (!w) return 0;
    int was_top = (w == &g_win[g_nwin - 1]);
    WinProc proc = w->proc;
    for (int i = 0; i < 16; i++) if (g_tmr[i].used && g_tmr[i].win == id) g_tmr[i].used = 0;
    int idx = (int)(w - g_win);
    memmove(&g_win[idx], &g_win[idx + 1], (g_nwin - idx - 1) * sizeof(Win));
    g_nwin--;
    proc(id, MSG_CLOSE_WINDOW, NULL);
    edit_destroy_of(id);
    if (was_top && g_nwin) {
        if (g_sync_focus) g_win[g_nwin - 1].proc(g_win[g_nwin - 1].id, MSG_GET_FOCUS, NULL);
        else post(g_win[g_nwin - 1].id, MSG_GET_FOCUS, NULL);
    }
    return 1;
}
uint8 host_MMK_IsOpenWin(uint32 id) { return win_find(id) ? 1 : 0; }
uint32 host_MMK_GetFocusWin(void) { return host_top_win(); }
uint8 host_MMK_IsFocusWin(uint32 id) { return host_top_win() == id; }
uint8 host_MMK_SendMsg(uint32 h, uint32 msg, const void *p) {
    Edit *e = edit_by_handle(h);
    if (e) return edit_proc(e, msg);
    Win *w = win_find(h); if (!w) return 0; return (uint8)w->proc(h, msg, p);
}
/* 0x8835a57c: si p no es nulo reserva sz bytes, los copia y entrega ESA direccion (no el valor) */
uint8 host_MMK_PostMsg(uint32 h, uint32 msg, const void *p, uint32 sz) {
    static uint8 copia[256][64]; static int k = 0;
    if (!win_find(h)) return 0;
    if (p) { k = (k + 1) & 255; if (sz && sz <= 64) memcpy(copia[k], p, sz); p = copia[k]; }
    post(h, msg, p);
    return 1;
}
uint8 host_MMK_StartWinTimer(uint32 win, uint32 ms, uint32 per, const char *f, uint32 l) {
    (void)f; (void)l;
    for (int i = 0; i < 16; i++) if (!g_tmr[i].used) { g_tmr[i] = (Tmr){ 1, (uint8)(i + 1), win, per ? ms : 0, g_ms + ms }; return (uint8)(i + 1); }
    return 0;
}
void host_MMK_StopTimer(uint8 id) { if (id >= 1 && id <= 16) g_tmr[id - 1].used = 0; }
void *host_MMK_CreateControl(const MMI_CONTROL_CREATE_T *cr) {
    if (!g_native_edit) return NULL; /* sin control nativo: la UI dibuja y edita el texto */
    const GUIEDIT_INIT_DATA_T *in = cr->init_data_ptr;
    for (int i = 0; i < 4; i++) if (!g_ed[i].used) {
        memset(&g_ed[i], 0, sizeof(Edit));
        g_ed[i].used = 1; g_ed[i].handle = 0x00700000u + cr->ctrl_id; g_ed[i].win = cr->parent_win_handle;
        g_ed[i].im = (uint32)&g_ed[i].im_mode;
        g_ed[i].active = 1; g_ed[i].max = in->str_max_len > 1000 ? 1000 : in->str_max_len;
        return &g_ed[i];
    }
    return NULL;
}
uint32 host_IGUICTRL_GetCtrlHandle(const void *p) { return p ? ((const Edit *)p)->handle : 0; }
void *host_MMK_GetCtrlPtr(uint32 h) { return edit_by_handle(h); }
/* El control se dibuja solo, como el de Stock: fondo propio y las ultimas lineas que entran */
static void edit_draw(Edit *e) {
    if (!e || e->box.right <= e->box.left || e->win != host_top_win()) return;
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    uint16 ls[80], ll[80], font = e->font ? e->font : 16u;
    nokia_draw_rect(&dev, e->box.left, e->box.top, e->box.right, e->box.bottom, S30_CARD_565);
    if (e->len == 0) return;
    int lh = font + 3, rows = (e->box.bottom - e->box.top + 1) / lh; if (rows < 1) rows = 1;
    int n = nokia_wstr_wrap(e->txt, e->len, font, (int16)(e->box.right - e->box.left - 4), ls, ll, 80u);
    int first = n > rows ? n - rows : 0;
    for (int i = first; i < n; i++) nokia_draw_text(&dev, (int16)(e->box.left + 2), (int16)(e->box.top + (i - first) * lh), e->box.right, (int16)(e->box.top + (i - first + 1) * lh), &e->txt[ls[i]], ll[i], font, S30_WHITE_888, ALIGN_LEFT);
}
uint8 host_GUIAPICTRL_SetBothRect(uint32 h, const GUI_BOTH_RECT_T *b) { Edit *e = edit_by_handle(h); if (e) e->box = b->v_rect; return e != NULL; }
void host_EDIT_SetStyle(uint32 h, uint32 s) { (void)h; (void)s; }
void host_EDIT_SetFont(uint32 h, const uint32 *f, const uint16 *c) { Edit *e = edit_by_handle(h); (void)c; if (e && f) e->font = (uint16)*f; }
void host_EDIT_SetDividingLine(uint32 h, uint16 w, uint16 c) { (void)h; (void)w; (void)c; }
void host_EDIT_SetHandleRedKey(uint32 f, uint32 h) { (void)f; (void)h; }
uint32 host_EDIT_SetDispImIcon(uint32 h, uint32 d) { (void)h; (void)d; return 1; }
void host_EDIT_GetString(uint32 h, MMI_STRING_T *o) { Edit *e = edit_by_handle(h); o->wstr_ptr = e ? e->txt : NULL; o->wstr_len = e ? e->len : 0; }
void host_EDIT_SetString(uint32 h, const wchar *w, uint16 n) {
    Edit *e = edit_by_handle(h); if (!e) return;
    if (n > e->max) n = e->max;
    memmove(e->txt, w, n * 2u); e->txt[n] = 0; e->len = n; e->cur = n;
    edit_draw(e);
}
uint32 host_EDIT_ClearAllStr(uint32 h) { Edit *e = edit_by_handle(h); if (e) { e->len = 0; e->cur = 0; e->txt[0] = 0; edit_draw(e); } return 1; }
void host_MMK_SetCtrlDisableActive(uint32 h, uint32 dis) { Edit *e = edit_by_handle(h); if (e && dis) e->active = 0; }
uint8 host_MMK_SetActiveCtrl(uint32 h, uint8 p) { (void)p; Edit *e = edit_by_handle(h); if (e) e->active = 1; return e != NULL; }

static void edit_changed(Edit *e) { edit_draw(e); post(e->win, MSG_EDIT_UPDATE, NULL); }
static uint8 edit_proc(Edit *e, uint32 msg) {
    uint32 k = msg & 0xFFu, base = msg & 0xFF00u;
    if (msg == MSG_CTL_PAINT) { edit_draw(e); return 1; }
    if (base == MSG_KEYDOWN_BASE && ((k >= KEY_1 && k <= KEY_9) || k == KEY_0)) {
        if (e->len < e->max) {
            memmove(&e->txt[e->cur + 1], &e->txt[e->cur], (size_t)(e->len - e->cur) * 2u);
            e->txt[e->cur++] = (wchar)(k == KEY_0 ? ' ' : "abcdefghi"[k - KEY_1]);
            e->len++;
            edit_changed(e);
        }
        return 1;
    }
    if ((msg == MSG_KEYDOWN_CANCEL || msg == MSG_KEYREPEAT_CANCEL) && e->len > 0) {
        if (e->cur > 0) { memmove(&e->txt[e->cur - 1], &e->txt[e->cur], (size_t)(e->len - e->cur) * 2u); e->cur--; e->len--; edit_changed(e); }
        return 1;
    }
    if (msg == MSG_KEYDOWN_LEFT) { if (e->cur) e->cur--; return 1; }
    if (msg == MSG_KEYDOWN_RIGHT) { if (e->cur < e->len) e->cur++; return 1; }
    if (msg == MSG_KEYDOWN_HASH) { e->im_mode++; post(e->win, MSG_EDIT_IMSYNC, NULL); return 1; }
    return 0;
}
int host_native_edit_active(void) { Edit *e = edit_of_win(host_top_win()); return e && e->active; }
int host_native_edit_on(uint32 win) { return edit_of_win(win) != NULL; }
void host_edit_text_of(uint32 win, char *out, uint32 cap) {
    Edit *e = edit_of_win(win); uint32 p = 0;
    for (int i = 0; e && i < e->len && p + 4 < cap; i++) { wchar c = e->txt[i]; if (c < 0x80) out[p++] = (char)c; else if (c < 0x800) { out[p++] = (char)(0xC0 | (c >> 6)); out[p++] = (char)(0x80 | (c & 63)); } else { out[p++] = (char)(0xE0 | (c >> 12)); out[p++] = (char)(0x80 | ((c >> 6) & 63)); out[p++] = (char)(0x80 | (c & 63)); } }
    out[p] = 0;
}
const char *host_edit_text(void) {
    static char u[4000]; int p = 0; Edit *e = edit_of_win(host_top_win());
    for (int i = 0; e && i < e->len; i++) { wchar c = e->txt[i]; if (c < 0x80) u[p++] = (char)c; else if (c < 0x800) { u[p++] = (char)(0xC0 | (c >> 6)); u[p++] = (char)(0x80 | (c & 63)); } else { u[p++] = (char)(0xE0 | (c >> 12)); u[p++] = (char)(0x80 | ((c >> 6) & 63)); u[p++] = (char)(0x80 | (c & 63)); } }
    u[p] = 0; return u;
}
void host_edit_type(const char *utf8) {
    Edit *e = edit_of_win(host_top_win());
    if (!e || !e->active) return;
    static wchar w[1024]; uint16 n = host_utf8_to_w(utf8, w, 1024);
    for (uint16 i = 0; i < n && e->len < e->max; i++) { e->txt[e->len++] = w[i]; }
    e->txt[e->len] = 0; e->cur = e->len;
    edit_changed(e); host_pump();
}
uint32 host_MMK_GetWinAddData(uint32 id) { Win *w = win_find(id); return w ? w->add : 0; }
void *host_MMK_GetWinAddDataPtr(uint32 id) { Win *w = win_find(id); return w ? (void *)w->add : NULL; }

/* Despacho de una tecla como MMK_DispatchMsg: ventana y, si no la quiso, control activo */
static void dispatch_key(uint32 msg) {
    if (!g_nwin) return;
    uint32 id = g_win[g_nwin - 1].id;
    uint8 used = (uint8)g_win[g_nwin - 1].proc(id, msg, NULL);
    if (used) return;
    Edit *e = edit_of_win(id);
    if (e && e->active && win_find(id)) (void)edit_proc(e, msg);
}

void host_pump(void) {
    for (int guard = 0; guard < 4000; guard++) {
        if (cnf_step()) continue;
        if (g_pend_n && !g_hold_cnf) { host_send_cnf(); continue; }
        if (read_done_step()) continue;
        if (g_qh == g_qt) return;
        QMsg m = g_q[g_qh]; g_qh = (g_qh + 1) & 255;
        Win *w = win_find(m.id);
        if (w) w->proc(m.id, m.msg, m.param);
    }
    fprintf(stderr, "  [HOST] cola de mensajes no se vacia (posible bucle)\n");
    exit(3);
}

extern void host_dictado_10ms(void) __attribute__((weak)); /* host_dictado.c: microfono y avisos de red */
uint32 host_ms(void) { return g_ms; }

/* La tarea de la pantalla trabada: pasa el tiempo, sigue el microfono, y nadie nos llama */
void host_trabar(uint32 ms) { for (uint32 i = 0; i < ms; i += 10) { g_ms += 10; if (host_dictado_10ms) host_dictado_10ms(); } }

void host_tick(uint32 ms) {
    uint32 end = g_ms + ms;
    while (g_ms < end) {
        g_ms += 10;
        if (g_ms % 1000 == 0) g_now++;
        if (host_dictado_10ms) host_dictado_10ms();
        for (int i = 0; i < 16; i++) {
            if (g_tmr[i].used && g_tmr[i].next_ms <= g_ms) {
                static uint8 idb[16];
                idb[i] = g_tmr[i].id;
                Win *w = win_find(g_tmr[i].win);
                if (g_tmr[i].period_ms) g_tmr[i].next_ms += g_tmr[i].period_ms; else g_tmr[i].used = 0;
                if (w) w->proc(w->id, MSG_TIMER, &idb[i]);
            }
        }
        host_pump();
    }
}

void host_key(uint32 msg) {
    dispatch_key(msg);
    host_pump();
}

void host_press(uint32 key) {
    host_key(MSG_KEYDOWN_BASE | key); host_key(MSG_KEYUP_BASE | key); host_key(MSG_KEYPRESSUP_BASE | key);
}
void host_press_long(uint32 key, int repeats) {
    host_key(MSG_KEYDOWN_BASE | key); host_tick(600); host_key(MSG_KEYLONG_BASE | key);
    for (int i = 0; i < repeats; i++) host_key(MSG_KEYREPEAT_BASE | key);
    host_key(MSG_KEYUP_BASE | key);
}
void host_close_all(void) { while (g_nwin) { host_MMK_CloseWin(g_win[g_nwin - 1].id); host_pump(); } }

void host_incoming(const char *num, const char *utf8, uint8 sim) {
    HostSmsSpec s = { num, 1, 1, sim, g_now, utf8 };
    int id = host_db_add(&s);
    if (id >= 0) { sms_v2_on_incoming_sms_order(g_db[id].node[0]); sms_v2_hook_incoming_refresh(); }
    host_pump();
}

/* Llamadas a ventanas nativas: solo registrar */
static int g_prompts = 0;
int host_prompts(void) { return g_prompts; }
void host_ShowNewMsgPrompt(void) { g_prompts++; }
void host_WriteMsgWithData_Stock(uint32 a, const MMI_STRING_T *b, uint32 c, const uint8 *d, uint32 e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
void host_OpenPBPicker(uint32 a, uint32 b, uint32 c, uint16 d, uint32 e, void (*cb)(uint32)) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)cb; }
void host_EnterSimMsgWin(void) { }
void host_EnterVoicemailWin(void) { }
void host_EnterCellBcastWin(void) { }
void host_EnterStockSetWin(void) { }
void host_EnterTemplatesWin(void) { }
void host_EnterClassicSms(uint8 r) { (void)r; }
void host_MMISMS_SaveNumToPB(const MMISMS_STATE_T *st, const char *n) { (void)st; (void)n; }

/* ---------------- PNG (deflate "stored", sin zlib) ---------------- */
static uint32 crc_tab[256];
static uint32 crc32b(const uint8 *b, uint32 n, uint32 c) {
    if (!crc_tab[1]) for (uint32 i = 0; i < 256; i++) { uint32 k = i; for (int j = 0; j < 8; j++) k = (k & 1) ? 0xEDB88320u ^ (k >> 1) : k >> 1; crc_tab[i] = k; }
    c = ~c; for (uint32 i = 0; i < n; i++) c = crc_tab[(c ^ b[i]) & 255] ^ (c >> 8); return ~c;
}
static void be32(uint8 *p, uint32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = (uint8)v; }
static void chunk(FILE *f, const char *t, const uint8 *d, uint32 n) {
    uint8 h[8]; be32(h, n); memcpy(h + 4, t, 4); fwrite(h, 1, 8, f); if (n) fwrite(d, 1, n, f);
    uint32 c = crc32b((const uint8 *)t, 4, 0); c = crc32b(d, n, c); uint8 cc[4]; be32(cc, c); fwrite(cc, 1, 4, f);
}
void host_save_png(const char *path) {
    const int S = 2, W = LCD_W * S, H = LCD_H * S;
    uint32 raw_n = (uint32)H * (1 + W * 3);
    uint8 *raw = malloc(raw_n);
    for (int y = 0; y < H; y++) {
        uint8 *r = raw + y * (1 + W * 3); r[0] = 0;
        for (int x = 0; x < W; x++) { uint16 c = g_fb[y / S][x / S];
            r[1 + x * 3] = (uint8)(((c >> 11) & 31) * 255 / 31); r[2 + x * 3] = (uint8)(((c >> 5) & 63) * 255 / 63); r[3 + x * 3] = (uint8)((c & 31) * 255 / 31); }
    }
    uint32 nblk = (raw_n + 65534) / 65535;
    uint8 *z = malloc(raw_n + nblk * 5 + 6); uint32 zp = 0;
    z[zp++] = 0x78; z[zp++] = 0x01;
    for (uint32 o = 0; o < raw_n; o += 65535) { uint32 n = raw_n - o > 65535 ? 65535 : raw_n - o;
        z[zp++] = (o + n >= raw_n); z[zp++] = n & 255; z[zp++] = n >> 8; z[zp++] = ~n & 255; z[zp++] = (~n >> 8) & 255; memcpy(z + zp, raw + o, n); zp += n; }
    uint32 a = 1, b = 0; for (uint32 i = 0; i < raw_n; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    be32(z + zp, (b << 16) | a); zp += 4;
    FILE *f = fopen(path, "wb");
    if (!f) { free(raw); free(z); return; }
    static const uint8 sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 }; fwrite(sig, 1, 8, f);
    uint8 ih[13]; be32(ih, W); be32(ih + 4, H); ih[8] = 8; ih[9] = 2; ih[10] = 0; ih[11] = 0; ih[12] = 0;
    chunk(f, "IHDR", ih, 13); chunk(f, "IDAT", z, zp); chunk(f, "IEND", NULL, 0);
    fclose(f); free(raw); free(z);
}

static uint16 g_fb_ref[LCD_H][LCD_W];
void host_fb_mark(void) { memcpy(g_fb_ref, g_fb, sizeof(g_fb_ref)); }
int host_fb_diff(int b[4]) {
    int n = 0; b[0] = LCD_W; b[1] = LCD_H; b[2] = b[3] = -1;
    for (int y = 18; y < (int)LCD_H; y++) for (int x = 0; x < (int)LCD_W; x++) if (g_fb[y][x] != g_fb_ref[y][x]) {
        n++; if (x < b[0]) b[0] = x; if (y < b[1]) b[1] = y; if (x > b[2]) b[2] = x; if (y > b[3]) b[3] = y;
    }
    return n;
}
uint32 host_fb_crc(void) { return crc32b((const uint8 *)g_fb[18], (LCD_H - 18) * LCD_W * 2, 0); }

/* Barra de estado nativa simulada (la dibuja MOCOR, no nosotros) */
static void draw_native_statusbar(void) {
    for (int y = 0; y < 18; y++) for (int x = 0; x < LCD_W; x++) g_fb[y][x] = 0x0000;
    GUI_RECT_T r = { 0, 0, LCD_W - 1, 17 };
    GUISTR_STYLE_T st; memset(&st, 0, sizeof(st)); st.font = 11; st.font_color = 0xFFFF; st.align = ALIGN_HMIDDLE;
    MMI_TM_T tm; host_Second2Tm(&tm, g_now);
    char t[16]; sprintf(t, "%02u:%02u", tm.tm_hour, tm.tm_min);
    wchar w[16]; uint16 n = host_utf8_to_w(t, w, 16);
    MMI_STRING_T s = { w, n, 0 };
    uint32 saved = g_sb_violations;
    host_GUISTR_DrawTextInRect(NULL, &r, &r, &s, &st, 0, 0);
    wchar w2[8]; uint16 n2 = host_utf8_to_w("4G", w2, 8); MMI_STRING_T s2 = { w2, n2, 0 }; st.align = ALIGN_LEFT;
    GUI_RECT_T r2 = { 6, 1, 60, 17 }; host_GUISTR_DrawTextInRect(NULL, &r2, &r2, &s2, &st, 0, 0);
    for (int i = 0; i < 4; i++) for (int y = 13 - i * 3; y < 15; y++) for (int x = 24 + i * 4; x < 27 + i * 4; x++) g_fb[y][x] = 0xFFFF;
    for (int y = 5; y < 13; y++) for (int x = 214; x < 232; x++) g_fb[y][x] = (y == 5 || y == 12 || x == 214 || x == 231) ? 0xFFFF : (x < 228 ? 0x2DE0 : 0);
    g_sb_violations = saved;
}

void host_init(uint32 now) {
    if (mmap((void *)FIXED_BASE, FIXED_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)FIXED_BASE ||
        mmap((void *)HEAP_BASE, HEAP_SIZE + NODE_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != (void *)HEAP_BASE) {
        fprintf(stderr, "No se pudo mapear la RAM fija de MOCOR (compilar con -m32)\n");
        exit(2);
    }
    /* Punteros globales del kernel (codecs de audio): fuera de la RAM fija de arriba */
    (void)mmap((void *)0x81700000u, 0x10000u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    g_now = now;
    font_load();
    draw_native_statusbar();
}

void host_refresh_statusbar(void) { draw_native_statusbar(); }

/* Apagar y prender: la RAM se pierde, la memoria permanente y los SMS guardados no */
void host_reiniciar(void) {
    while (g_nwin) host_MMK_CloseWin(g_win[g_nwin - 1].id);
    g_qh = g_qt = 0; g_cnf_cola = 0; g_pend_n = 0;
    SmsV2Runtime *rt = sms_v2_rt();
    if (rt) { if (rt->store) { host_SCI_FREE(rt->store->threads, __FILE__, 0); host_SCI_FREE(rt->store, __FILE__, 0); } host_SCI_FREE(rt, __FILE__, 0); }
    for (int i = 0; i < g_db_n; i++) if (g_db[i].used) { for (int p = 0; p < 8; p++) g_db[i].node[p] = NULL; db_build_nodes(i); } else g_db[i].en_lista = 0;
    g_lista_sucia = 1;
}
