/* =========================================================================
 * Fuzz de Mensajes: teclas al azar (cortas y largas), texto, dictado, SMS
 * entrantes, envios que fallan y avisos nativos, con semillas fijas.
 * Despues de cada paso comprueba:
 *   - barra de estado sin escribir, sin fugas ni SCI_FREE invalidos
 *   - focos y contadores en rango
 *   - todo SMS que sale va al contacto que mostraba la pantalla y dice lo que mostraba
 *   - solo se borra lo que el usuario confirmo
 *   - nada escrito se pierde por un cierre que no pidio el usuario
 *   - en pantalla esta la ventana que recibe las teclas (no una de abajo dibujada encima)
 * Uso: sim_fuzz [semillas] [pasos] [semilla_inicial] [-v]
 * ========================================================================= */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "host_sdk.h"
#ifndef SMSV2_THREADS_BYTES /* versiones viejas: las conversaciones iban dentro de SmsV2Store */
#define SMSV2_THREADS_BYTES 0u
#endif

#ifdef CODIGO_ANTERIOR            /* para comprobar que el fuzz encuentra los errores viejos */
#define SMSV2_BODY_CHARS SMSV2_MAX_MSG_CHARS
enum { VOICE_ERR_NET = 1, VOICE_ERR_SERVER = 2, VOICE_ERR_MIC = 4 };
#define VOICE_REST_OK(rt) 1
#else
#define VOICE_REST_OK(rt) ((rt)->voice_text_off <= (rt)->voice_text_len && (rt)->voice_text_len <= SMSV2_VOICE_TEXT_MAX)
#endif

static uint32 g_rng;
static uint32 rnd(uint32 n) { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return n ? g_rng % n : 0; }
static int g_verbose;
static char g_hist[24][120]; static int g_hist_n;
#define STEP(...) do { snprintf(g_hist[g_hist_n % 24], 120, __VA_ARGS__); if (g_verbose) printf("%s\n", g_hist[g_hist_n % 24]); g_hist_n++; } while (0)

static SmsV2Runtime *RT(void) { return sms_v2_rt(); }
static void u8(const wchar *w, uint32 n, char *o, uint32 cap) {
    uint32 p = 0;
    for (uint32 i = 0; i < n && p + 4 < cap; i++) { wchar c = w[i]; if (c < 0x80) o[p++] = (char)c; else if (c < 0x800) { o[p++] = (char)(0xC0 | (c >> 6)); o[p++] = (char)(0x80 | (c & 63)); } else { o[p++] = (char)(0xE0 | (c >> 12)); o[p++] = (char)(0x80 | ((c >> 6) & 63)); o[p++] = (char)(0x80 | (c & 63)); } }
    o[p] = 0;
}
static void norm(const char *num, char *k) { sms_v2_normalize_number(num, k, SMSV2_KEY_MAX); }

static const char *k_nums[] = {
    "+5491155550001", "1155550001", "01115 5555-0002", "+5491155550002", "1155550003", "03414556677", "0341 15 455-6677",
    "SUBE", "GALICIA", "*611", "+59899123456", "1155550004", "1155550005", "1155550006", "1155550007", "1155550008"
};
#define NNUMS ((int)(sizeof(k_nums) / sizeof(k_nums[0])))
static int g_serial = 1;

/* ---------- Lo que mostraba la pantalla antes del paso ---------- */
typedef struct {
    uint32 top;
    char thr_key[SMSV2_KEY_MAX], box[1400];
    char cmp_num[SMSV2_NUM_MAX], cmp_box[1400];
    int  thr_open, cmp_open;
    char foc_body[2700], foc_num[SMSV2_NUM_MAX]; int foc_id;   /* mensaje enfocado en el hilo */
    char sel_key[SMSV2_KEY_MAX];                                /* conversacion elegida en la lista */
    int  opt_src, opt_sel, dlg_kind, dlg_sel;
    char last_num[SMSV2_NUM_MAX], last_body[1400];
    int  nmark; char mark[SMSV2_MAX_THREADS][SMSV2_KEY_MAX];
} Snap;
static Snap g_a, g_dlg;       /* antes del paso / cuando se abrio la pregunta */

static int node_id(const MMISMS_STATE_T *n) { for (int i = 0; i < host_db_total(); i++) if (host_db_exists(i) && host_db_node(i) == n) return i; return -1; }

static void snap(Snap *s) {
    SmsV2Runtime *rt = RT();
    memset(s, 0, sizeof(*s));
    s->top = host_top_win();
    s->thr_open = host_win_open(WIN_SMSV2_THREAD);
    s->cmp_open = host_win_open(WIN_SMSV2_COMPOSE);
    if (s->thr_open) {
        strcpy(s->thr_key, rt->cur_key);
        host_edit_text_of(WIN_SMSV2_THREAD, s->box, sizeof(s->box));
        if (!s->box[0] && !host_native_edit_on(WIN_SMSV2_THREAD)) u8(rt->pending_reply, rt->pending_reply_len, s->box, sizeof(s->box));
        if (rt->msg_focus >= 0 && rt->msg_focus < (int16)rt->msg_count) {
            const SmsV2Msg *m = &rt->msgs[rt->msg_focus];
            u8(m->body, m->body_len, s->foc_body, sizeof(s->foc_body));
            strcpy(s->foc_num, m->raw_num);
            s->foc_id = m->node_ptr ? node_id(m->node_ptr) : -1;
        } else s->foc_id = -1;
    }
    if (s->cmp_open) {
        strcpy(s->cmp_num, rt->cmp_to_num);
        host_edit_text_of(WIN_SMSV2_COMPOSE, s->cmp_box, sizeof(s->cmp_box));
        if (!s->cmp_box[0] && !host_native_edit_on(WIN_SMSV2_COMPOSE)) u8(rt->cmp_body, rt->cmp_body_len, s->cmp_box, sizeof(s->cmp_box));
    }
    if (rt->list_sel >= 0 && rt->list_sel < (int16)rt->list_count) strcpy(s->sel_key, SMSV2_LT(rt, rt->list_sel).key);
    s->opt_src = rt->opt_src; s->opt_sel = rt->opt_sel; s->dlg_kind = rt->dlg_kind; s->dlg_sel = rt->dlg_sel;
    strcpy(s->last_num, rt->last_send_num);
    u8(rt->last_send_body, rt->last_send_len, s->last_body, sizeof(s->last_body));
    if (rt->multi_del_mode) for (uint16 i = 0; i < rt->list_count; i++) if (SMSV2_LT(rt, i).selected) strcpy(s->mark[s->nmark++], SMSV2_LT(rt, i).key);
}

static int g_bad;
#define INV(c, ...) do { if (!(c)) { if (!g_bad) { printf("    INVARIANTE ROTA: "); printf(__VA_ARGS__); printf("  (linea %d)\n", __LINE__); } g_bad++; } } while (0)

static void reduce(const char *in, char *out, uint32 cap) {
    static wchar w[1500];
    uint16 n = host_utf8_to_w(in, w, 1500);
    if (sms_v2_persist()->char_encoding == 0u) sms_v2_normalize_gsm_reduced(w, n);
    u8(w, n, out, cap);
}
static int same_text(const char *shown, const char *sent) { static char r[3000]; reduce(shown, r, sizeof(r)); return !strcmp(shown, sent) || !strcmp(r, sent); }

static int text_saved(const char *key, const char *txt) {     /* esta en la caja o en el borrador de esa conversacion */
    static char d[1500];
    SmsV2Runtime *rt = RT();
    SmsV2Draft *dr = sms_v2_find_draft(key);
    if (dr) { u8(dr->text, dr->text_len, d, sizeof(d)); if (strstr(d, txt)) return 1; }
    if (host_win_open(WIN_SMSV2_THREAD) && !strcmp(rt->cur_key, key)) {
        host_edit_text_of(WIN_SMSV2_THREAD, d, sizeof(d));
        if (!d[0]) u8(rt->pending_reply, rt->pending_reply_len, d, sizeof(d));
        if (strstr(d, txt)) return 1;
    }
    return 0;
}

static int in_some_draft(const char *txt) {
    static char d[1500];
    for (uint32 i = 0; i < SMSV2_MAX_DRAFTS; i++) if (RT()->drafts[i].used) { u8(RT()->drafts[i].text, RT()->drafts[i].text_len, d, sizeof(d)); if (strstr(d, txt)) return 1; }
    return 0;
}

static int g_sent0, g_del0, g_long;
static int g_preg; /* pregunta que abrio el dialogo */
static void check(int user_key, int alerted) {
    SmsV2Runtime *rt = RT();
    HostStats *h = host_stats();
    INV(host_statusbar_violations() == 0, "se escribio en la barra de estado");
    INV(h->heap_bad_free == 0, "SCI_FREE invalido");
    INV(h->heap_live <= sizeof(SmsV2Runtime) + sizeof(SmsV2Store) + SMSV2_THREADS_BYTES + 256u + (rt->job_kind ? 4900u + 4096u : 0u), "fuga: %u bytes vivos", h->heap_live);
    INV(h->calls_unsimulated == 0, "API Stock inesperada");
    INV(rt->msg_count <= SMSV2_WIN_MSGS && rt->list_count <= SMSV2_MAX_THREADS, "contadores");
    INV(rt->msg_focus >= -1 && (rt->msg_focus < (int16)rt->msg_count || rt->msg_focus <= 0), "foco %d de %u", rt->msg_focus, rt->msg_count);
    INV(rt->list_sel >= -1 && (rt->list_sel < (int16)rt->list_count || rt->list_sel <= 0), "lista %d de %u", rt->list_sel, rt->list_count);
    INV(rt->pending_reply_len < SMSV2_MAX_MSG_CHARS && rt->cmp_body_len < SMSV2_MAX_MSG_CHARS, "largo de texto");
    INV(VOICE_REST_OK(rt), "resto dictado");
    INV(strlen(rt->cmp_to_num) < SMSV2_NUM_MAX && strlen(rt->cur_key) < SMSV2_KEY_MAX, "claves");
    if (host_win_open(WIN_SMSV2_THREAD)) for (uint16 i = 0; i < rt->msg_count; i++) {
        INV(rt->msgs[i].body_len < SMSV2_BODY_CHARS, "cuerpo");
        if (rt->msgs[i].node_ptr) { char k[SMSV2_KEY_MAX]; norm(rt->msgs[i].raw_num, k); INV(!strcmp(k, rt->cur_key), "en el hilo %s hay un mensaje de %s", rt->cur_key, k); }
    }

    int sent_before = g_sent0, del_before = g_del0;
    /* Que se envio y a quien */
    for (int i = g_sent0; i < host_sent_count(); i++) {
        char k[SMSV2_KEY_MAX], k2[SMSV2_KEY_MAX]; const char *b = host_sent_body(i);
        norm(host_sent_num(i), k);
        INV(user_key, "se envio un SMS sin que el usuario tocara nada (a %s)", k);
        INV(strlen(b) > 0, "envio vacio");
        int ok = 0;
        if (g_a.top == WIN_SMSV2_THREAD) ok = !strcmp(k, g_a.thr_key) && same_text(g_a.box, b);
        else if (g_a.top == WIN_SMSV2_COMPOSE) { norm(g_a.cmp_num, k2); ok = !strcmp(k, k2) && same_text(g_a.cmp_box, b); }
        else if (g_a.top == WIN_SMSV2_OPTIONS && g_a.opt_src == OPT_SRC_THREAD_MSG && g_a.opt_sel == 1) { norm(g_a.foc_num, k2); ok = !strcmp(k, g_a.thr_key) && !strcmp(k, k2) && same_text(g_a.foc_body, b); }
        else if (g_a.top == WIN_SMSV2_OPTIONS && g_a.opt_sel == 0 && g_a.opt_src == OPT_SRC_THREAD_INPUT) ok = !strcmp(k, g_a.thr_key) && same_text(g_a.box, b);
        else if (g_a.top == WIN_SMSV2_OPTIONS && g_a.opt_sel == 0 && g_a.opt_src == OPT_SRC_COMPOSE) { norm(g_a.cmp_num, k2); ok = !strcmp(k, k2) && same_text(g_a.cmp_box, b); }
        else if (g_a.top == WIN_SMSV2_DIALOG && g_a.dlg_kind == DLG_SIM_PICKER) {
            if (g_dlg.top == WIN_SMSV2_COMPOSE || (g_dlg.top == WIN_SMSV2_OPTIONS && g_dlg.opt_src == OPT_SRC_COMPOSE)) { norm(g_a.cmp_num, k2); ok = !strcmp(k, k2) && same_text(g_a.cmp_box, b); }
            else ok = !strcmp(k, g_a.thr_key) && same_text(g_a.box, b);
        } else if (g_a.top == WIN_SMSV2_DIALOG && g_a.dlg_kind == DLG_SEND_RETRY_SIM) { norm(g_a.last_num, k2); ok = !strcmp(k, k2) && same_text(g_a.last_body, b); }
        INV(ok, "envio a %s '%.60s' que no era lo que mostraba la pantalla (ventana 0x%x, hilo %s '%.60s', redactar %s '%.60s')", k, b, g_a.top, g_a.thr_key, g_a.box, g_a.cmp_num, g_a.cmp_box);
    }
    g_sent0 = host_sent_count();

    /* Que se borro */
    for (int i = g_del0; i < host_deleted_count(); i++) {
        int id = host_deleted_id(i); char k[SMSV2_KEY_MAX], k2[SMSV2_KEY_MAX]; norm(host_db_num(id), k);
        int ok = 0;
        int kind = g_a.dlg_kind == DLG_BUSY ? g_preg : g_a.dlg_kind; /* un borrado largo sigue solo, con lo que se confirmo */
        if ((user_key || g_a.dlg_kind == DLG_BUSY) && g_a.top == WIN_SMSV2_DIALOG) {
            if (kind == DLG_CONFIRM_DEL_THREAD) ok = !strcmp(k, (g_dlg.opt_src == OPT_SRC_LIST) ? g_dlg.sel_key : g_dlg.thr_key);
            else if (kind == DLG_CONFIRM_DEL_MSG) ok = (id == g_dlg.foc_id);
            else if (kind == DLG_CONFIRM_DEL_MULTI) for (int j = 0; j < g_dlg.nmark; j++) if (!strcmp(k, g_dlg.mark[j])) ok = 1;
        }
        /* un fallido se va cuando su reintento ya salio con el mismo texto y al mismo numero */
        if (!ok && host_db_failed(id)) for (int j = 0; j < host_sent_count(); j++) { norm(host_sent_num(j), k2); if (!strcmp(k, k2) && !strcmp(host_sent_body(j), host_db_text(id))) ok = 1; }
        INV(ok, "se borro el mensaje %d de %s sin confirmarlo (ventana 0x%x, pregunta %d sobre %s/%s/%d)", id, k, g_a.top, g_a.dlg_kind, g_dlg.sel_key, g_dlg.thr_key, g_dlg.foc_id);
    }
    g_del0 = host_deleted_count();
    if (host_top_win() == WIN_SMSV2_DIALOG && (g_a.top != WIN_SMSV2_DIALOG || g_a.dlg_kind != (int)rt->dlg_kind) && rt->dlg_kind != DLG_BUSY) { g_dlg = g_a; g_preg = (int)rt->dlg_kind; }
    INV(host_list_faults() == 0, "se rompio la lista de mensajes de Stock");
    INV(host_cnf_max() < 400, "%d confirmaciones en cola (con 500 se reinicia)", host_cnf_max());

    /* Lo escrito no se pierde: ni en un cierre que no pidio el usuario, ni al salir con "Atras" */
    int sent_now = host_sent_count() > sent_before, del_now = host_deleted_count() > del_before;
    if (!user_key && g_a.thr_open && g_a.box[0]) INV(text_saved(g_a.thr_key, g_a.box), "se perdio lo escrito a %s: '%.60s'%s", g_a.thr_key, g_a.box, alerted ? " (al tocar Leer)" : "");
    if (user_key && !g_long && !sent_now && !del_now && sms_v2_persist()->auto_draft && g_a.top != WIN_SMSV2_DIALOG && g_a.thr_open && g_a.box[0] &&
        (!host_win_open(WIN_SMSV2_THREAD) || strcmp(rt->cur_key, g_a.thr_key))) INV(text_saved(g_a.thr_key, g_a.box), "al salir se perdio lo escrito a %s: '%.60s'", g_a.thr_key, g_a.box);
    if (g_a.cmp_open && g_a.cmp_box[0] && !host_win_open(WIN_SMSV2_COMPOSE) && !sent_now && !g_long &&
        (!user_key || (sms_v2_persist()->auto_draft && !(g_a.top == WIN_SMSV2_OPTIONS && g_a.opt_src == OPT_SRC_COMPOSE && g_a.opt_sel == 8)))) {
        char k[SMSV2_KEY_MAX] = ""; norm(g_a.cmp_num, k);
        INV(in_some_draft(g_a.cmp_box) || text_saved(k, g_a.cmp_box), "se perdio lo escrito en Redactar ('%.60s')", g_a.cmp_box);
    }
}

static void type_something(void) {
    char t[400];
    int kind = (int)rnd(10);
    if (kind < 6) snprintf(t, sizeof(t), "texto%d ", g_serial++);
    else if (kind < 8) snprintf(t, sizeof(t), "\xC2\xBFQu\xC3\xA9 tal, ma\xC3\xB1" "ana%d?", g_serial++);
    else if (kind == 8) { int n = snprintf(t, sizeof(t), "largo%d ", g_serial++); while (n < 300) { t[n] = (char)('a' + n % 26); n++; } t[n] = 0; }
    else strcpy(t, "a");
    STEP("escribir '%.30s'", t);
    if (host_native_edit_active()) host_edit_type(t);
    else {
        SmsV2Runtime *rt = RT(); wchar w[400]; uint16 n = host_utf8_to_w(t, w, 400);
        if (host_top_win() == WIN_SMSV2_THREAD && rt->msg_focus < 0 && !host_native_edit_on(WIN_SMSV2_THREAD)) {
            for (uint16 i = 0; i < n && rt->pending_reply_len + 1u < SMSV2_MAX_MSG_CHARS; i++) rt->pending_reply[rt->pending_reply_len++] = w[i];
            rt->pending_reply[rt->pending_reply_len] = 0; host_key(MSG_FULL_PAINT);
        } else if (host_top_win() == WIN_SMSV2_COMPOSE && rt->cmp_focus_field == 1u && !host_native_edit_on(WIN_SMSV2_COMPOSE)) {
            for (uint16 i = 0; i < n && rt->cmp_body_len + 1u < SMSV2_MAX_MSG_CHARS; i++) rt->cmp_body[rt->cmp_body_len++] = w[i];
            rt->cmp_body[rt->cmp_body_len] = 0; host_key(MSG_FULL_PAINT);
        }
    }
}

static void incoming(void) {
    char num[32], t[900];
    if (rnd(10) == 0) snprintf(num, sizeof(num), "+54911%08u", 40000000u + rnd(300) * 7919u);
    else strcpy(num, k_nums[rnd(NNUMS)]);
    int k = (int)rnd(12);
    if (k == 0) { int n = snprintf(t, sizeof(t), "recibido%d ", g_serial++), top = 330 + (int)rnd(500); while (n < top) { t[n] = (n % 9) ? (char)('a' + n % 26) : ' '; n++; } t[n] = 0; }
    else if (k == 1) snprintf(t, sizeof(t), "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D %d", g_serial++);
    else snprintf(t, sizeof(t), "recibido%d", g_serial++);
    uint8 sim = (uint8)rnd(2);
    STEP("entra SMS de %s (SIM %u)", num, sim + 1u);
    host_incoming(num, t, sim);
}

static void step(void) {
    static const uint32 keys[] = { KEY_UP, KEY_UP, KEY_UP, KEY_DOWN, KEY_DOWN, KEY_DOWN, KEY_WEB, KEY_WEB, KEY_WEB, KEY_OK, KEY_OK, KEY_CANCEL, KEY_CANCEL, KEY_HASH, KEY_STAR, KEY_LEFT, KEY_RIGHT, KEY_1, KEY_2, KEY_5, KEY_0, KEY_9, KEY_GREEN };
    static const char *kn[] = { "Arriba", "Arriba", "Arriba", "Abajo", "Abajo", "Abajo", "Centro", "Centro", "Centro", "Izq(Opciones)", "Izq(Opciones)", "Der(Atras)", "Der(Atras)", "#", "*", "Izquierda", "Derecha", "1", "2", "5", "0", "9", "Verde" };
    snap(&g_a); g_long = 0;
    int user = 1, alert = 0;
    uint32 r = rnd(1000);
    if (host_top_win() == 0u || g_a.top == 0u) {
        STEP("abrir Mensajes"); user = 0;
        if (rnd(3) == 0) sms_v2_hook_enter_new_sms(); else sms_v2_open_list();
        host_pump();
    } else if (r < 620) {
        uint32 i = rnd(sizeof(keys) / sizeof(keys[0]));
        STEP("tecla %s en 0x%x", kn[i], g_a.top);
        host_press(keys[i]);
    } else if (r < 680) {
        uint32 i = rnd(sizeof(keys) / sizeof(keys[0]));
        STEP("mantener %s en 0x%x", kn[i], g_a.top);
        g_long = 1; host_press_long(keys[i], (int)rnd(12));
    } else if (r < 790) { type_something(); user = 0; g_a.box[0] = 0; g_a.cmp_box[0] = 0; }
    else if (r < 870) { incoming(); user = 0; }
    else if (r < 895) { STEP("tocar Leer en el aviso"); user = 0; alert = 1; sms_v2_hook_alert_read(); host_pump(); }
    else if (r < 900) { STEP("menu Mensajes desde afuera"); user = 0; sms_v2_hook_enter_main(); host_pump(); }
    else if (r < 904) { STEP("Nuevo SMS desde afuera"); user = 0; sms_v2_hook_enter_new_sms(); host_pump(); }
    else if (r < 960) { uint32 ms = 100u + rnd(1500); STEP("pasan %u ms", ms); user = 0;
        int rec = host_win_open(WIN_SMSV2_VOICE);
        host_tick(ms);
        if (rec) { g_a.box[0] = 0; g_a.cmp_box[0] = 0; } }
    else if (r < 975) { int m = (int)rnd(5); STEP("proximo envio: modo %d", m); user = 0; host_set_send_mode(m); host_set_send_latency((int)rnd(2), (int)rnd(2)); host_pump(); }
    else if (r < 990) { STEP("confirma la red"); user = 0; host_send_cnf(); host_pump(); }
    else if (r < 993) { STEP("informe de entrega"); user = 0; sms_v2_on_status_report(NULL); host_pump(); }
    else if (r < 997) { char t[900]; int n = snprintf(t, sizeof(t), "dictado%d", g_serial++); if (rnd(2)) while (n < 700) n += snprintf(t + n, sizeof(t) - (size_t)n, " palabra%d", n);
        static const uint8 errs[] = { 0, 0, 0, VOICE_ERR_NET, VOICE_ERR_SERVER, VOICE_ERR_MIC };
        uint8 e = errs[rnd(6)]; STEP("guion de voz (%d letras, error %u)", n, e); user = 0; host_voice_script(t, (uint16)rnd(8), e, (uint8)rnd(5)); }
    else { STEP("se tapa y vuelve la ventana"); user = 0; host_key(MSG_LOSE_FOCUS); host_key(MSG_GET_FOCUS); }
    check(user, alert);
    if (host_top_win() && !(host_top_win() == WIN_SMSV2_VOICE && RT()->voice_state != VOICE_UNAVAILABLE && RT()->voice_state != VOICE_ERROR) && !(host_top_win() == WIN_SMSV2_DIALOG && (RT()->dlg_kind == DLG_MEM_STATUS || RT()->dlg_kind == DLG_MSG_DETAILS)) && !g_bad) {      /* lo que se ve es la ventana que recibe las teclas */
        int b[4]; host_fb_mark();
        host_key(MSG_FULL_PAINT);
        int n = host_fb_diff(b);
        INV(n == 0, "la pantalla no mostraba la ventana de arriba (0x%x): %d pixeles, recuadro %d,%d a %d,%d", host_top_win(), n, b[0], b[1], b[2], b[3]);
    }
    host_set_now(host_now() + rnd(40));
    if (host_top_win()) host_key(MSG_FULL_PAINT);   /* al pasar la medianoche cambian las fechas */
}

static int run_seed(uint32 seed, int steps) {
    g_rng = seed * 2654435761u + 1u;
    host_set_native_edit((int)(seed & 1u)); host_set_sync_focus((int)((seed >> 1) & 1u));
    host_init(host_Tm2Second(0, 40, 18, 24, 12, 2026));
    host_set_sims(1, (uint8)((seed >> 2) & 1u));
    host_pb_add("Ana", "1155550001"); host_pb_add("Beto P\xC3\xA9rez de la Fuente", "1155550002"); host_pb_add(("T\xC3\xAD" "a"), "3414556677");
    uint16 next_idx[2] = { 0, 0 };      /* cada SIM numera sus registros: los indices se repiten entre SIM */
    for (int i = 0; i < ((seed & 3u) == 3u ? 1100 : 260); i++) {
        char t[64]; snprintf(t, sizeof(t), "historia%d", g_serial++);
        HostSmsSpec s = { k_nums[rnd(NNUMS)], (uint8)(1u + rnd(3)), 0, (uint8)rnd(2), host_now() - 86400u * rnd(40) - rnd(80000), t };
        if (s.box != 1 && s.num[0] >= 'A') s.box = 1;
        if (s.box == 1) s.unread = (uint8)(rnd(8) == 0);
        if (rnd(12) == 0) host_db_add_sim(&s, next_idx[s.sim]++); else host_db_add(&s);
    }
    sms_v2_cold_boot_init();
    if (seed % 3 == 0) sms_v2_persist()->pref_sim = SIM_PREF_1;
    if (seed % 5 == 0) sms_v2_persist()->char_encoding = 1u;
    if (seed % 7 == 0) sms_v2_persist()->font_size = FONT_SZ_LARGE;
    sms_v2_open_list(); host_pump();
    int i;
    for (i = 0; i < steps && !g_bad; i++) step();
    printf("  semilla %2u: %d pasos, %d enviados, %d borrados, %d conversaciones  %s\n", seed, i, host_sent_count(), host_deleted_count(), RT()->list_count, g_bad ? "FALLA" : "OK");
    if (g_bad) { printf("    ultimos pasos:\n"); for (int k = (g_hist_n > 24 ? g_hist_n - 24 : 0); k < g_hist_n; k++) printf("      %s\n", g_hist[k % 24]); }
    return g_bad ? 1 : 0;
}

int main(int argc, char **argv) {
    int seeds = argc > 1 ? atoi(argv[1]) : 8, steps = argc > 2 ? atoi(argv[2]) : 4000, first = argc > 3 ? atoi(argv[3]) : 1;
    g_verbose = argc > 4;
    int bad = 0, running = 0;
    long np = sysconf(_SC_NPROCESSORS_ONLN); if (np < 1) np = 1;
    setvbuf(stdout, NULL, _IOFBF, 65536);
    for (int s = first; s < first + seeds; s++) {
        if (running >= np) { int st; wait(&st); running--; if (!WIFEXITED(st) || WEXITSTATUS(st)) bad++; }
        fflush(stdout);
        if (fork() == 0) { alarm(120); int r = run_seed((uint32)s, steps); fflush(stdout); _exit(r); }
        running++;
    }
    while (running--) { int st; wait(&st); if (!WIFEXITED(st) || WEXITSTATUS(st)) { bad++; if (WIFSIGNALED(st)) printf("  una semilla termino con la senal %d\n", WTERMSIG(st)); } }
    printf("FUZZ: %d semillas x %d pasos, %d con fallas\n", seeds, steps, bad);
    return bad ? 1 : 0;
}
