/* =========================================================================
 * Regresion de Mensajes: una prueba por cada error encontrado en la revision
 * del 25/12/2026. Compila tambien contra el codigo anterior (-DCODIGO_ANTERIOR)
 * para demostrar que cada prueba fallaba antes del arreglo.
 * Uso: ./sim_regress [carpeta_capturas]
 * ========================================================================= */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "host_sdk.h"
#ifndef SMSV2_THREADS_BYTES /* versiones viejas: las conversaciones iban dentro de SmsV2Store */
#define SMSV2_THREADS_BYTES 0u
#endif

static int g_ok, g_bad, g_bugs_bad;
static int g_cur_bad, g_quiet;
static const char *g_cur = "";
static char g_out[256] = "";

#define CHECK(c, ...) do { if (c) g_ok++; else { g_bad++; g_cur_bad++; if (!g_quiet) { printf("      - "); printf(__VA_ARGS__); printf("  (linea %d)\n", __LINE__); } } } while (0)
#define KD(k) host_press(KEY_##k)

static uint32 T(int d, int h, int m) { return host_Tm2Second(0, (uint32)m, (uint32)h, (uint32)d, 12, 2026); }
static SmsV2Runtime *RT(void) { return sms_v2_rt(); }

static void shot(const char *n) {
    if (!g_out[0]) return;
    char p[400]; host_refresh_statusbar(); snprintf(p, sizeof(p), "%s/%s.png", g_out, n); host_save_png(p);
}

static int add(const char *num, int box, int unread, int sim, uint32 t, const char *txt) {
    HostSmsSpec s = { num, (uint8)box, (uint8)unread, (uint8)sim, t, txt };
    return host_db_add(&s);
}

static void wtext(const wchar *w, uint16 n, char *o) {
    int p = 0;
    for (uint16 i = 0; i < n; i++) { wchar c = w[i]; if (c < 0x80) o[p++] = (char)c; else { o[p++] = (char)(0xC0 | (c >> 6)); o[p++] = (char)(0x80 | (c & 63)); } }
    o[p] = 0;
}
static const char *reply_text(void) {
    static char u[2000];
    if (host_native_edit_active() || host_edit_text()[0]) return host_edit_text();
    wtext(RT()->pending_reply, RT()->pending_reply_len, u);
    return u;
}
static void type_reply(const char *u) {
    if (host_native_edit_active()) { host_edit_type(u); return; }
    SmsV2Runtime *rt = RT();
    rt->pending_reply_len = host_utf8_to_w(u, rt->pending_reply, SMSV2_MAX_MSG_CHARS);
    host_key(MSG_FULL_PAINT);
}
static const char *draft_of(const char *key) {
    static char u[2000];
    SmsV2Draft *d = sms_v2_find_draft(key);
    if (!d) return "";
    wtext(d->text, d->text_len, u);
    return u;
}
static int list_pos(const char *key) {
    SmsV2Runtime *rt = RT();
    for (uint16 i = 0; i < rt->list_count; i++) if (!strcmp(SMSV2_LT(rt, i).key, key)) return i;
    return -1;
}
static void select_pos(int pos) {
    SmsV2Runtime *rt = RT();
    for (int g = 0; g < 500 && rt->list_sel != pos; g++) { if (rt->list_sel < pos) KD(DOWN); else KD(UP); }
}
static void open_chat(const char *key) { select_pos(list_pos(key)); KD(WEB); }
static void pick_option(int idx) { KD(OK); for (int i = 0; i < idx; i++) KD(DOWN); KD(WEB); }

/* Cada prueba arranca con telefono limpio (proceso propio) */
typedef void (*TestFn)(void);
static void base(void) {
    host_init(T(24, 18, 40));
    host_pb_add("Ana", "1155550001");
    host_pb_add("Beto", "1155550002");
    add("+5491155550001", 1, 0, 0, T(24, 10, 0), "Hola soy Ana");
    add("1155550001", 2, 0, 0, T(24, 10, 5), "Hola Ana");
    add("+5491155550002", 1, 0, 0, T(24, 9, 0), "Hola soy Beto");
    sms_v2_cold_boot_init();
    sms_v2_open_list();
    host_pump();
}
/* Menu de un mensaje que no fallo: desde el arreglo 25 ya no trae "Reintentar" */
#ifdef CODIGO_ANTERIOR
#define OPT_MSG(i) (i)
#else
#define OPT_MSG(i) ((i) > 1 ? (i) - 1 : (i))
#endif
#define ANA  "1155550001"
#define BETO "1155550002"

/* 1. Un envio fallido no debe mover un mensaje enviado viejo al final del hilo */
static void t_fail_keeps_old_time(void) {
    int old = add("1155550001", 2, 0, 0, T(20, 8, 0), "Mensaje viejo enviado");
    (void)old;
    host_key(MSG_SMSV2_REFRESH);
    open_chat(ANA);
    host_set_send_mode(HOST_SEND_FAIL);
    type_reply("esto falla");
    KD(WEB);
    uint32 t = sms_v2_get_effective_time(host_db_node(1)->record_id, host_db_time_of(1), NULL);
    CHECK(t == T(24, 10, 5), "el ultimo enviado cambio de hora: %u != %u", t, T(24, 10, 5));
    SmsV2Runtime *rt = RT();
    CHECK(rt->msg_count >= 1 && rt->msgs[rt->msg_count - 1].mo_mt == MMISMS_MO_SEND_FAIL, "el ultimo del hilo es el fallido");
}
/* 1b. Ni un envio que no se guarda */
static void t_nosave_keeps_old_time(void) {
    open_chat(ANA);
    host_set_send_mode(HOST_SEND_OK_NOSAVE);
    type_reply("no se guarda");
    KD(WEB);
    uint32 t = sms_v2_get_effective_time(host_db_node(1)->record_id, host_db_time_of(1), NULL);
    CHECK(t == T(24, 10, 5), "el ultimo enviado cambio de hora");
}
/* 2. Borrar un SMS de la SIM 1 no debe tocar el de igual indice de la SIM 2 */
static void t_sim_index_collision(void) {
    host_set_sims(1, 1);
    HostSmsSpec a = { "1155550001", 1, 0, 0, T(24, 11, 0), "en SIM 1" }, b = { "1155550002", 1, 0, 1, T(24, 11, 1), "en SIM 2" };
    int ia = host_db_add_sim(&a, 5), ib = host_db_add_sim(&b, 5);
    host_key(MSG_SMSV2_REFRESH);
    sms_v2_delete_message(5, MN_SMS_STORAGE_SIM, 0);
    CHECK(!host_db_exists(ia), "el de la SIM 1 se borra");
    CHECK(host_db_exists(ib) && STATE_BOX(host_db_node(ib)->flag) == 0u, "el de la SIM 2 sigue vivo y visible");
    int ib2 = host_db_add_sim(&a, 7), ia2 = host_db_add_sim(&b, 7);
    sms_v2_delete_message(7, MN_SMS_STORAGE_SIM, 1);
    CHECK(host_db_exists(ib2) && STATE_BOX(host_db_node(ib2)->flag) == 0u && !host_db_exists(ia2), "al reves tambien");
}
/* 3. Un borrador no recorta lo escrito */
static void t_draft_not_cut(void) {
    char big[301]; for (int i = 0; i < 300; i++) big[i] = (char)('a' + i % 26); big[300] = 0;
    open_chat(ANA);
    type_reply(big);
    KD(UP);                      /* foco en mensajes: "Atras" cierra */
    host_key(MSG_KEYDOWN_CANCEL);
    CHECK(host_top_win() == WIN_SMSV2_LIST, "volvio a la lista");
    CHECK(strlen(draft_of(ANA)) == 300, "borrador guardado con %u letras de 300", (unsigned)strlen(draft_of(ANA)));
    open_chat(ANA);
    CHECK(!strcmp(reply_text(), big), "al reabrir esta entero");
}
/* 4. Escribiendo a Ana llega un SMS de Beto y se toca "Leer": lo escrito es de Ana */
static void t_switch_thread_text(void) {
    open_chat(ANA);
    type_reply("secreto para Ana");
    host_incoming("+5491155550002", "Hola, soy Beto de nuevo", 0);
    sms_v2_hook_alert_read();
    host_pump();
    CHECK(!strcmp(RT()->cur_key, BETO), "se abre Beto");
    CHECK(strcmp(reply_text(), "secreto para Ana") != 0, "el texto para Ana NO debe quedar en el hilo de Beto");
    KD(WEB);
    for (int i = 0; i < host_sent_count(); i++) CHECK(!strstr(host_sent_body(i), "secreto"), "se envio a %s el texto de Ana", host_sent_num(i));
    CHECK(!strcmp(draft_of(ANA), "secreto para Ana"), "queda como borrador de Ana ('%s')", draft_of(ANA));
}
/* 4b. Igual con el auto-borrador apagado: un cierre que no pidio el usuario no pierde texto */
static void t_switch_thread_no_autodraft(void) {
    sms_v2_persist()->auto_draft = 0;
    open_chat(ANA);
    type_reply("no me pierdas");
    host_incoming("+5491155550002", "Hola", 0);
    sms_v2_hook_alert_read();
    host_pump();
    CHECK(!strcmp(draft_of(ANA), "no me pierdas"), "borrador de Ana = '%s'", draft_of(ANA));
}
/* 5. Dialogo de borrar conversacion abierto y entra un SMS que reordena la lista */
static void t_delete_thread_dialog_race(void) {
    select_pos(list_pos(ANA));
    pick_option(2);              /* Eliminar conversacion */
    CHECK(host_top_win() == WIN_SMSV2_DIALOG, "dialogo abierto");
    shot("r05_dialogo_borrar");
    host_incoming("+5491155550002", "Beto pasa a ser el primero", 0);
    KD(WEB);                     /* Aceptar */
    CHECK(host_db_exists(2), "Beto NO se borra");
    CHECK(!host_db_exists(0) && !host_db_exists(1), "se borra Ana, que es lo confirmado");
}
/* 5b. Lo mismo con un mensaje suelto */
static void t_delete_msg_dialog_race(void) {
    for (int i = 0; i < 30; i++) add("1155550001", 1, 0, 0, T(24, 11, i), "relleno");
    host_key(MSG_SMSV2_REFRESH);
    open_chat(ANA);
    for (int i = 0; i < 3; i++) KD(UP);
    SmsV2Runtime *rt = RT();
    uint16 rec = rt->msgs[rt->msg_focus].record_id;
    int victim = -1;
    for (int i = 0; i < host_db_total(); i++) if (host_db_exists(i) && host_db_node(i)->record_id == rec) victim = i;
    pick_option(OPT_MSG(5));     /* Eliminar mensaje */
    host_incoming("+5491155550001", "llega otro", 0);
    host_incoming("+5491155550001", "y otro mas", 0);
    KD(WEB);
    CHECK(host_deleted_count() == 1 && host_deleted_id(0) == victim, "se borro el mensaje elegido (id %d, borrado %d)", victim, host_deleted_count() ? host_deleted_id(0) : -1);
}
/* 6. Borrador guardado desde Redactar con numero en otro formato = misma conversacion */
static void t_compose_draft_key(void) {
    sms_v2_open_compose("01115 5555-0002", NULL, 0); host_pump();
    if (host_native_edit_active()) host_edit_type("para Beto");
    else { SmsV2Runtime *rt = RT(); rt->cmp_body_len = host_utf8_to_w("para Beto", rt->cmp_body, 300); }
    pick_option(7);              /* Guardar borrador */
    CHECK(!strcmp(draft_of(BETO), "para Beto"), "borrador en la clave normalizada ('%s')", draft_of(BETO));
    host_key(MSG_SMSV2_REFRESH);
    CHECK(RT()->list_count == 2, "no se crea una conversacion duplicada (%u)", RT()->list_count);
}
/* 7. Enviar un mensaje nuevo no debe borrar un borrador sin destinatario ajeno */
static void t_send_keeps_orphan(void) {
    sms_v2_open_compose("", NULL, 0); host_pump();
    KD(DOWN);
    if (host_native_edit_active()) host_edit_type("idea suelta");
    else { SmsV2Runtime *rt = RT(); rt->cmp_body_len = host_utf8_to_w("idea suelta", rt->cmp_body, 300); }
    KD(DOWN);                    /* foco en Para: "Atras" cierra */
    host_key(MSG_KEYDOWN_CANCEL);
    CHECK(!strcmp(draft_of("_ORPHAN_"), "idea suelta"), "quedo guardado");
    sms_v2_open_compose("1155550002", NULL, 0); host_pump();
    if (host_native_edit_active()) host_edit_type("hola Beto");
    else { SmsV2Runtime *rt = RT(); rt->cmp_body_len = host_utf8_to_w("hola Beto", rt->cmp_body, 300); host_key(MSG_FULL_PAINT); }
    KD(WEB);
    CHECK(host_sent_count() == 1, "enviado");
    CHECK(!strcmp(draft_of("_ORPHAN_"), "idea suelta"), "la idea suelta sigue ('%s')", draft_of("_ORPHAN_"));
}
/* 7b. Dos mensajes sin destinatario: el segundo no pisa al primero */
static void t_two_orphans(void) {
    const char *txt[2] = { "primera idea", "segunda idea" };
    for (int k = 0; k < 2; k++) {
        sms_v2_open_compose("", NULL, 0); host_pump();
        KD(DOWN);
        if (host_native_edit_active()) host_edit_type(txt[k]);
        else { SmsV2Runtime *rt = RT(); rt->cmp_body_len = host_utf8_to_w(txt[k], rt->cmp_body, 300); }
        KD(DOWN);
        host_set_now(host_now() + 5);
        host_key(MSG_KEYDOWN_CANCEL);
    }
    int found = 0;
    for (int i = 0; i < (int)SMSV2_MAX_DRAFTS; i++) { char u[600]; SmsV2Draft *d = &RT()->drafts[i]; if (!d->used) continue; wtext(d->text, d->text_len, u); if (!strcmp(u, txt[0]) || !strcmp(u, txt[1])) found++; }
    CHECK(found == 2, "borradores conservados: %d de 2", found);
    shot("r07_borradores_sueltos");
}
/* 8. Eliminar la conversacion con texto escrito: no debe reaparecer como borrador */
static void t_delete_open_thread_with_text(void) {
    open_chat(ANA);
    type_reply("texto a medio escribir");
    pick_option(9);              /* Eliminar conversacion */
    KD(WEB);
    CHECK(host_top_win() == WIN_SMSV2_LIST, "vuelve a la lista");
    CHECK(list_pos(ANA) < 0, "Ana ya no aparece en la lista");
}
/* 9. Marcar como no leido: solo el ultimo recibido */
static void t_mark_unread_last(void) {
    for (int i = 0; i < 25; i++) add("+5491155550001", 1, 0, 0, T(24, 11, i), "m");
    host_key(MSG_SMSV2_REFRESH);
    select_pos(list_pos(ANA));
    pick_option(1);
    int un = 0; for (int i = 0; i < host_db_total(); i++) if (host_db_exists(i) && host_db_unread(i)) un++;
    CHECK(un == 1, "quedaron %d sin leer (esperado 1)", un);
    CHECK(host_db_unread(host_db_total() - 1), "es el mas nuevo");
}
/* 10. Leyendo historial cuando se confirma un envio: la vista no salta */
static void t_send_done_keeps_position(void) {
    for (int i = 0; i < 60; i++) add("1155550001", 1, 0, 0, T(23, 10, i), "historial");
    host_key(MSG_SMSV2_REFRESH);
    open_chat(ANA);
    host_set_send_latency(1, 1);
    type_reply("sale ahora");
    KD(WEB);
    for (int i = 0; i < 30; i++) KD(UP);
    SmsV2Runtime *rt = RT();
    MMISMS_STATE_T *n = rt->msgs[rt->msg_focus].node_ptr;
    host_send_cnf(); host_pump();
    CHECK(rt->msg_focus >= 0 && rt->msgs[rt->msg_focus].node_ptr == n, "se mantiene el mensaje que se estaba leyendo");
}
/* 11. Mensajes largos: se ven completos hasta 640 letras y se avisa si siguen */
static void t_long_messages(void) {
    char big[900]; int n = 0;
    while (n < 600) n += sprintf(big + n, "palabra%d ", n);
    big[600] = 0; n = 600;
    add("+5491155550001", 1, 0, 0, T(24, 12, 0), big);
    host_key(MSG_SMSV2_REFRESH);
    open_chat(ANA);
    SmsV2Runtime *rt = RT();
    CHECK(rt->msgs[rt->msg_count - 1].body_len == 600, "se leen %u letras de 600", rt->msgs[rt->msg_count - 1].body_len);
    for (int i = 0; i < 12; i++) KD(UP);
    shot("r11_mensaje_largo");
    while (n < 880) n += sprintf(big + n, "palabra%d ", n);
    host_incoming("+5491155550001", big, 0);
    const SmsV2Msg *m = &rt->msgs[rt->msg_count - 1];
    CHECK(m->body_len > 3 && m->body[m->body_len - 1] == '.' && m->body[m->body_len - 2] == '.' && m->body[m->body_len - 3] == '.', "el que no entra termina en '...' (%u letras)", m->body_len);
}
/* 11b. Reintentar un fallido muy largo no manda un mensaje cortado sin avisar */
static void t_retry_too_long(void) {
    char big[500]; for (int i = 0; i < 400; i++) big[i] = (char)('a' + i % 26); big[400] = 0;
    add("1155550001", 3, 0, 0, T(24, 12, 0), big);
    host_key(MSG_SMSV2_REFRESH);
    open_chat(ANA);
    KD(UP);
    pick_option(1);              /* Reintentar envio */
    if (host_sent_count() > 0) CHECK(strlen(host_sent_body(0)) == 400, "se envio cortado a %u letras", (unsigned)strlen(host_sent_body(0)));
    else CHECK(host_top_win() == WIN_SMSV2_DIALOG, "se avisa que no entra");
    shot("r11_aviso_largo");
}
/* 12. Reintentar: el numero apuntaba a la ventana que se corre */
static void t_retry_number(void) {
    for (int i = 0; i < 30; i++) add("1155550001", 1, 0, 0, T(24, 11, i), "relleno");
    add("+5491155550001", 3, 0, 0, T(24, 12, 0), "fallido");
    host_key(MSG_SMSV2_REFRESH);
    host_set_send_latency(1, 1);
    open_chat(ANA);
    KD(UP);
    SmsV2Runtime *rt = RT();
    SmsV2Msg before = rt->msgs[rt->msg_focus];
    sms_v2_dispatch_send(0, rt->msgs[rt->msg_focus].raw_num, rt->msgs[rt->msg_focus].body, rt->msgs[rt->msg_focus].body_len
#ifdef CODIGO_ANTERIOR
                         , 1
#endif
                         );
    const SmsV2Msg *m = &rt->msgs[rt->msg_count - 1];
    CHECK(!strcmp(m->raw_num, before.raw_num), "la burbuja nueva dice '%s' (esperado '%s')", m->raw_num, before.raw_num);
}
/* 13. Alfabeto GSM: griego y acentos raros que Stock manda en GSM-7 */
static void t_gsm_table(void) {
    wchar w[8]; uint8 ucs; uint16 a, b, c, d;
    const char *ok[] = { "Ü", "Ä", "Ç", "ò", "ì", "ß", "Å", "Ω", "@", "§" };
    for (unsigned i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
        uint16 n = host_utf8_to_w(ok[i], w, 8);
        sms_v2_count_segments(w, n, &ucs, &a, &b, &c, &d);
        CHECK(!ucs, "'%s' es GSM-7", ok[i]);
    }
    const char *red[] = { "\u201C", "\u2019", "\u2026", "\u2014", "ê" };
    for (unsigned i = 0; i < sizeof(red) / sizeof(red[0]); i++) {
        uint16 n = host_utf8_to_w(red[i], w, 8);
        sms_v2_count_segments(w, n, &ucs, &a, &b, &c, &d);
        sms_v2_normalize_gsm_reduced(w, n);
        CHECK(!ucs && w[0] < 0x80, "'%s' en modo reducido no debe duplicar el costo del SMS", red[i]);
    }
}
/* 14. Remitentes alfanumericos (SUBE, bancos) como los guarda Stock */
static void t_alnum_sender(void) {
    add("SUBE", 1, 0, 0, T(24, 12, 0), "Carga acreditada");
    host_key(MSG_SMSV2_REFRESH);
    CHECK(list_pos("SUBE") >= 0, "la conversacion se llama SUBE (primera: '%s')", RT()->list_count ? SMSV2_LT(RT(), 0).key : "");
    host_incoming("GALICIA", "Tu clave vence hoy", 0);
    sms_v2_hook_alert_read(); host_pump();
    CHECK(host_top_win() == WIN_SMSV2_THREAD && !strcmp(RT()->cur_key, "GALICIA"), "\"Leer\" abre GALICIA (abrio '%s')", RT()->cur_key);
}
/* 15. Seleccion multiple: entra un SMS mientras se elige y mientras se confirma */
static void t_multi_select_race(void) {
    select_pos(list_pos(ANA));
    pick_option(3);              /* Eliminar varias */
    CHECK(RT()->multi_del_mode, "modo seleccion");
    select_pos(list_pos(ANA));
    KD(WEB);                     /* marcar */
    host_incoming("+5491155550002", "Beto se mueve arriba", 0);
    host_key(MSG_KEYDOWN_CANCEL); /* Borrar -> dialogo */
    CHECK(host_top_win() == WIN_SMSV2_DIALOG, "pide confirmar (la marca sigue)");
    host_incoming("+5491155550002", "otro mas", 0);
    KD(WEB);
    CHECK(!host_db_exists(0) && !host_db_exists(1), "Ana borrada");
    CHECK(host_db_exists(2), "Beto intacto");
    CHECK(!RT()->multi_del_mode && list_pos(ANA) < 0 && list_pos(BETO) >= 0, "lista al dia");
}
/* 16. Tecla "Borrar" con el control de edicion nativo */
static void t_native_backspace(void) {
    open_chat(ANA);
    if (!host_native_edit_active()) { g_ok++; return; }
    host_edit_type("hola");
    KD(CANCEL);
    CHECK(host_top_win() == WIN_SMSV2_THREAD, "\"Borrar\" no debe cerrar el hilo");
    CHECK(!strcmp(host_edit_text(), "hol"), "borra una letra ('%s')", host_edit_text());
    KD(CANCEL); KD(CANCEL); KD(CANCEL);
    CHECK(host_top_win() == WIN_SMSV2_THREAD && !host_edit_text()[0], "caja vacia y el hilo sigue abierto");
    KD(CANCEL);
    CHECK(host_top_win() == WIN_SMSV2_LIST, "vacia: \"Atras\" vuelve a la lista");
}
/* 17. '#' cambia el modo de escritura del control nativo */
static void t_native_hash(void) {
    open_chat(ANA);
    if (!host_native_edit_active()) { g_ok++; return; }
    uint8 m0 = RT()->cur_input_mode;
    KD(HASH);
    CHECK(RT()->cur_input_mode != m0, "el cartel del modo cambia con el control (sigue en %u)", m0);
    KD(HASH);
    CHECK(RT()->cur_input_mode == IN_MODE_ABC, "y dice lo que el control hace (modo %u)", RT()->cur_input_mode);
}
/* 18. "Leer" con SMS de varios remitentes mientras se escribe: la lista queda a la vista */
static void t_alert_list_front(void) {
    open_chat(ANA);
    type_reply("a medio escribir");
    host_incoming("+5491155550002", "uno", 0);
    host_incoming("SUBE", "dos", 0);
    sms_v2_hook_alert_read(); host_pump();
    CHECK(host_top_win() == WIN_SMSV2_LIST, "arriba queda la lista (quedo 0x%x)", host_top_win());
    CHECK(!strcmp(draft_of(ANA), "a medio escribir"), "y lo escrito se guardo");
}
/* 19. Abrir una conversacion desde la lista cuando el hilo quedo tapado debajo */
static void t_open_thread_under_list(void) {
    host_close_all();
    sms_v2_open_thread(ANA, "1155550001"); host_pump();
    sms_v2_open_list(); host_pump();
    open_chat(BETO);
    CHECK(host_top_win() == WIN_SMSV2_THREAD && !strcmp(RT()->cur_key, BETO), "Beto queda a la vista (arriba 0x%x)", host_top_win());
}
/* 20. Copiar a respuesta no debe pisar lo ya escrito */
static void t_copy_appends(void) {
    open_chat(ANA);
    type_reply("Te cito:");
    KD(UP); KD(UP);
    pick_option(OPT_MSG(3));
    CHECK(strstr(reply_text(), "Te cito:") && strstr(reply_text(), "Hola"), "queda '%s'", reply_text());
}
/* 21. Abrir y cerrar un borrador viejo sin tocarlo no lo sube en la lista */
static void t_draft_no_touch(void) {
    open_chat(BETO); type_reply("algo"); KD(UP); host_key(MSG_KEYDOWN_CANCEL);
    uint32 t0 = sms_v2_find_draft(BETO)->updated_time;
    host_set_now(host_now() + 3600);
    open_chat(BETO); KD(UP); host_key(MSG_KEYDOWN_CANCEL);
    CHECK(sms_v2_find_draft(BETO)->updated_time == t0, "la hora del borrador no cambia");
}
/* 22. Informe de entrega visible */
static void t_delivery_mark(void) {
    open_chat(ANA);
    type_reply("llega?"); KD(WEB);
    sms_v2_on_status_report(NULL); host_pump();
    SmsV2Runtime *rt = RT();
    CHECK(rt->msgs[rt->msg_count - 1].status == 2, "la burbuja dice Entr (estado %u)", rt->msgs[rt->msg_count - 1].status);
}
/* 23. SMS en la SIM: el texto llega asincronico y se ve entero */
static void t_sim_async_body(void) {
    HostSmsSpec a = { "+5491155550001", 1, 0, 0, T(24, 12, 0), "Este mensaje esta guardado en la tarjeta SIM y es mas largo que la vista previa" };
    host_db_add_sim(&a, 3);
    host_key(MSG_SMSV2_REFRESH);
    open_chat(ANA);
    const SmsV2Msg *m = &RT()->msgs[RT()->msg_count - 1];
    CHECK(m->storage == MN_SMS_STORAGE_SIM && m->body_len == strlen(a.utf8), "largo %u de %u", m->body_len, (unsigned)strlen(a.utf8));
}
/* 24. Entra un SMS mientras se envia: la burbuja "enviando" no desaparece ni se duplica */
static void t_sending_bubble(void) {
    open_chat(ANA);
    host_set_send_latency(1, 1);
    type_reply("en viaje"); KD(WEB);
    host_incoming("+5491155550001", "mientras tanto", 0);
    SmsV2Runtime *rt = RT(); int n = 0;
    for (uint16 i = 0; i < rt->msg_count; i++) if (rt->msgs[i].status == 1u) n++;
    CHECK(n == 1, "burbujas enviando: %d", n);
    host_send_cnf(); host_pump();
    n = 0; for (uint16 i = 0; i < rt->msg_count; i++) { char u[1400]; wtext(rt->msgs[i].body, rt->msgs[i].body_len, u); if (!strcmp(u, "en viaje")) n++; }
    CHECK(n == 1, "despues de confirmar aparece %d vez", n);
}

/* 25. "Reintentar" sobre un mensaje recibido le mandaba al contacto su propio texto */
static void t_retry_on_received(void) {
    open_chat(ANA);
    KD(UP); KD(UP);
    CHECK(!RT()->msgs[RT()->msg_focus].is_outgoing, "hay un recibido enfocado");
    pick_option(1);
    CHECK(host_sent_count() == 0, "se envio '%s' a %s", host_sent_count() ? host_sent_body(0) : "", host_sent_count() ? host_sent_num(0) : "");
}
/* 26. Dos envios en viaje y falla el primero: "Probar con la SIM 2" mandaba el segundo otra vez */
static void t_retry_two_pending(void) {
    host_set_sims(1, 1);
    sms_v2_persist()->pref_sim = SIM_PREF_1;
    host_set_send_latency(1, 1);
    host_set_send_mode(HOST_SEND_FAIL);
    open_chat(ANA);
    type_reply("primero para Ana"); KD(WEB);
    KD(CANCEL);
    host_set_send_mode(HOST_SEND_OK);
    open_chat(BETO);
    type_reply("segundo para Beto"); KD(WEB);
    host_send_cnf();                /* falla el primero */
    host_pump();
    if (host_top_win() == WIN_SMSV2_DIALOG) KD(WEB);
    int n = 0; for (int i = 0; i < host_sent_count(); i++) if (!strcmp(host_sent_body(i), "segundo para Beto")) n++;
    CHECK(n == 1, "el segundo se envio %d veces", n);
}
/* 27. Un envio que falla no reemplaza la pregunta que el usuario esta leyendo */
static void t_fail_keeps_question(void) {
    host_set_sims(1, 1);
    sms_v2_persist()->pref_sim = SIM_PREF_1;
    host_set_send_latency(1, 1); host_set_send_mode(HOST_SEND_FAIL);
    open_chat(ANA);
    type_reply("va a fallar"); KD(WEB);
    pick_option(9);
    CHECK(RT()->dlg_kind == DLG_CONFIRM_DEL_THREAD, "pregunta si borra");
    host_send_cnf(); host_pump();
    CHECK(RT()->dlg_kind == DLG_CONFIRM_DEL_THREAD, "sigue la misma pregunta");
    KD(CANCEL);
    CHECK(host_sent_count() == 1 && host_deleted_count() == 0, "Cancelar no hace nada");
}
/* 28. El aviso de reintento dice a quien iba */
static void t_retry_says_who(void) {
    host_set_sims(1, 1);
    sms_v2_persist()->pref_sim = SIM_PREF_1;
    host_set_send_mode(HOST_SEND_FAIL);
    open_chat(ANA);
    type_reply("hola"); KD(WEB);
    char u[600]; uint16 n = 0; while (RT()->dlg_text[n]) n++;
    wtext(RT()->dlg_text, n, u);
    CHECK(host_top_win() == WIN_SMSV2_DIALOG && strstr(u, "Ana") != NULL, "dice '%s'", u);
    shot("r28_reintentar_otra_sim");
    host_set_send_mode(HOST_SEND_OK);
    KD(WEB);
    CHECK(host_sent_count() == 2 && !strcmp(host_sent_body(1), "hola"), "y reenvia por la otra SIM");
}

/* 29. Una pantalla tapada no debe dibujarse encima de la pregunta o el menu */
static int screen_ok(void) { int b[4]; host_fb_mark(); host_key(MSG_FULL_PAINT); return host_fb_diff(b) == 0; }
static void t_covered_never_paints(void) {
    host_set_sims(1, 1);
    sms_v2_persist()->pref_sim = SIM_PREF_1;
    open_chat(ANA);
    pick_option(9);
    CHECK(host_top_win() == WIN_SMSV2_DIALOG && screen_ok(), "la pregunta de borrar se ve");
    host_incoming("+5491155550001", "entra uno", 0);
    CHECK(host_top_win() == WIN_SMSV2_DIALOG && screen_ok(), "y se sigue viendo cuando entra un SMS");
    KD(CANCEL);
    KD(OK);
    host_incoming("+5491155550001", "entra otro", 0);
    CHECK(host_top_win() == WIN_SMSV2_OPTIONS && screen_ok(), "el menu no queda tapado por el hilo");
    KD(CANCEL);
    host_set_send_mode(HOST_SEND_FAIL);
    type_reply("falla"); KD(WEB);
    CHECK(host_top_win() == WIN_SMSV2_DIALOG && screen_ok(), "la pregunta de reintentar se ve");
}
/* 30. "Marcar como no leido" hace lo que dice aunque entre un SMS con el menu abierto */
static void t_mark_label_frozen(void) {
    select_pos(list_pos(ANA));
    KD(OK); KD(DOWN);               /* el renglon dice "Marcar como no leido" */
    host_incoming("+5491155550001", "nuevo", 0);
    KD(WEB);
    int un = 0; for (int i = 0; i < host_db_total(); i++) if (host_db_exists(i) && host_db_unread(i)) un++;
    CHECK(un >= 1, "decia 'no leido' y lo marco como leido");
}

/* 31. A SUBE o a un banco no se les puede mandar un SMS: avisar en vez de marcar letras */
static void t_no_reply_to_name(void) {
    add("SUBE", 1, 0, 0, T(24, 12, 0), "Carga acreditada");
    host_key(MSG_SMSV2_REFRESH);
    select_pos(0); KD(WEB);
    type_reply("hola?"); KD(WEB);
    CHECK(host_sent_count() == 0, "se intento enviar a '%s'", host_sent_count() ? host_sent_num(0) : "");
    CHECK(host_top_win() == WIN_SMSV2_DIALOG, "y se explica por que");
    shot("r31_sin_numero");
    KD(WEB);
    CHECK(!strcmp(reply_text(), "hola?"), "lo escrito sigue ahi");
}
/* 32. SMS sin remitente: fila con nombre, no en blanco */
static void t_unknown_sender(void) {
    add("", 1, 0, 0, T(24, 12, 0), "Mensaje sin numero");
    host_key(MSG_SMSV2_REFRESH);
    select_pos(0); shot("r32_desconocido");
    pick_option(2);
    char u[600]; uint16 n = 0; while (RT()->dlg_text[n]) n++;
    wtext(RT()->dlg_text, n, u);
    CHECK(host_top_win() == WIN_SMSV2_DIALOG && strstr(u, "Desconocido") != NULL, "dice '%s'", u);
    KD(WEB);
    CHECK(host_deleted_count() == 1 && RT()->list_count == 2, "y borra solo esa");
}

/* 33. Stock borra un SMS y guarda otro en el mismo registro: no hereda la hora del viejo */
static void t_reused_record_time(void) {
    host_incoming("+5491155550002", "viejo", 0);
    int old = host_db_total() - 1;
    uint16 rec = host_db_node(old)->record_id;
    host_set_now(host_now() + 3 * 86400);
    host_stock_delete(old);
    int id = add("1155550001", 2, 0, 0, host_now() - 60, "rechazar llamada: te llamo luego");
    CHECK(host_db_node(id)->record_id == rec, "se reutiliza el registro");
    host_key(MSG_SMSV2_REFRESH);
    CHECK(SMSV2_LT(RT(), 0).last_time == host_now() - 60, "hora %u, real %u", SMSV2_LT(RT(), 0).last_time, host_now() - 60);
}
/* 34. Si la red nunca confirma, la burbuja "..." no queda para siempre */
static void t_cnf_never_comes(void) {
    host_set_send_latency(1, 1);
    open_chat(ANA);
    type_reply("sin respuesta de la red"); KD(WEB);
    host_set_now(host_now() + 900);
    host_key(MSG_SMSV2_REFRESH);
    int n = 0; for (uint16 i = 0; i < RT()->msg_count; i++) if (RT()->msgs[i].status == 1u) n++;
    CHECK(n == 0 && RT()->send_in_progress == 0u, "a los 15 minutos sigue 'enviando' (%d)", n);
}
/* 35. Escribir desde otra app con un texto de mas de 319 letras: avisar que entro cortado */
static void t_prefill_too_long(void) {
    static wchar w[401]; for (int i = 0; i < 400; i++) w[i] = (wchar)('a' + i % 26);
    MMI_STRING_T s = { w, 400, 0 };
    sms_v2_hook_write_with_data(0, &s, 0, (const uint8 *)"1155550001", 10); host_pump();
    CHECK(host_top_win() == WIN_SMSV2_DIALOG, "avisa");
    KD(WEB);
    CHECK(host_top_win() == WIN_SMSV2_COMPOSE && RT()->cmp_body_len == 319, "queda lo que entra");
}

#ifndef CODIGO_ANTERIOR
/* ---------------- Dictado ---------------- */
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_SIMULATED
static void t_v_direct(void) {
    open_chat(ANA);
    shot("v01_caja_vacia_dictar");
    KD(WEB);                     /* caja vacia: Dictar */
    CHECK(host_top_win() == WIN_SMSV2_VOICE && RT()->voice_state == VOICE_RECORDING, "graba al instante");
    host_tick(2300); shot("v02_grabando");
    KD(WEB); host_tick(300); shot("v03_enviando");
    host_tick(200); shot("v04_escribiendo");
    host_tick(1500);
    CHECK(host_top_win() == WIN_SMSV2_THREAD, "vuelve solo al hilo");
    CHECK(!strcmp(reply_text(), "Hola, ya estoy saliendo para all\xC3\xA1. Llego en 20 minutos."), "texto en la caja: '%s'", reply_text());
    shot("v05_insertado");
    KD(WEB);
    CHECK(host_sent_count() == 1 && strstr(host_sent_num(0), ANA) != NULL, "y se envia a Ana");
}
static void t_v_long_hash(void) {
    open_chat(ANA);
    type_reply("Che,");
    uint8 m0 = RT()->cur_input_mode;
    host_press_long(KEY_HASH, 0);
    CHECK(host_top_win() == WIN_SMSV2_VOICE, "mantener # abre el dictado");
    CHECK(RT()->cur_input_mode == m0, "el modo de escritura queda igual (%u, era %u)", RT()->cur_input_mode, m0);
    host_tick(1000); KD(WEB); host_tick(2000);
    CHECK(!strncmp(reply_text(), "Che, Hola", 9), "se agrega a lo escrito: '%s'", reply_text());
    CHECK(host_sent_count() == 0, "no se envio nada");
}
static void t_v_central_long_never_sends_twice(void) {
    open_chat(ANA);
    type_reply("texto listo");
    host_press_long(KEY_WEB, 3);
    CHECK(host_sent_count() == 1 && host_top_win() == WIN_SMSV2_THREAD, "central larga con texto = un solo envio (%d)", host_sent_count());
}
static void t_v_overflow(void) {
    char big[2700]; int n = 0, w = 0;
    while (n < 2500) n += sprintf(big + n, "%spalabra%d", n ? " " : "", w++);
    host_voice_script(big, 3, 0, 0);
    open_chat(ANA);
    KD(WEB); host_tick(1000); KD(WEB); host_tick(1500);
    CHECK(strlen(reply_text()) <= 319 && strlen(reply_text()) > 250, "primer tramo de %u letras", (unsigned)strlen(reply_text()));
    CHECK(sms_v2_voice_rest_len(RT(), ANA) > 0, "queda resto en espera");
    shot("v06_falta_enviar");
    char all[2800] = ""; int guard = 0;
    while (reply_text()[0] && guard++ < 14) { host_set_now(host_now() + 2); KD(WEB); }
    for (int i = 0; i < host_sent_count(); i++) { if (i) strcat(all, " "); strcat(all, host_sent_body(i)); if (all[strlen(all) - 1] == ' ') all[strlen(all) - 1] = 0; }
    CHECK(!strcmp(all, big), "la suma de los %d SMS es el dictado completo (%u de %u letras)", host_sent_count(), (unsigned)strlen(all), (unsigned)strlen(big));
}
static void t_v_overflow_leave(void) {
    char big[1400]; int n = 0, w = 0;
    while (n < 500) n += sprintf(big + n, "%spalabra%d", n ? " " : "", w++);
    host_voice_script(big, 3, 0, 0);
    open_chat(ANA);
    KD(WEB); host_tick(1000); KD(WEB); host_tick(1500);
    KD(UP); host_key(MSG_KEYDOWN_CANCEL);
    open_chat(BETO);
    CHECK(!reply_text()[0], "en Beto no aparece nada del dictado de Ana");
    KD(CANCEL);
    open_chat(ANA);
    KD(WEB); KD(WEB);
    char all[1600] = "";
    for (int i = 0; i < host_sent_count(); i++) { if (i) strcat(all, " "); strcat(all, host_sent_body(i)); CHECK(strstr(host_sent_num(i), ANA) != NULL, "siempre a Ana"); }
    CHECK(!strcmp(all, big), "salir y volver no pierde palabras (%u de %u)", (unsigned)strlen(all), (unsigned)strlen(big));
}
static void t_v_auto_retry(void) {
    host_voice_script("Al tercer intento", 3, VOICE_ERR_SERVER, 2);
    open_chat(ANA);
    KD(WEB); host_tick(1000); KD(WEB); host_tick(4000);
    CHECK(!strcmp(reply_text(), "Al tercer intento"), "reintenta solo ('%s')", reply_text());
    CHECK(host_voice_starts() == 1 && host_voice_retries() == 2, "sin volver a grabar (%d grabaciones, %d reintentos)", host_voice_starts(), host_voice_retries());
}
static void t_v_manual_retry(void) {
    host_voice_script("Volvio el servidor", 3, VOICE_ERR_SERVER, 3);
    open_chat(ANA);
    KD(WEB); host_tick(1000); KD(WEB); host_tick(200);
    host_tick(4000);
    CHECK(RT()->voice_state == VOICE_ERROR && host_voice_has_audio(), "error con el audio guardado");
    shot("v08_error_red");
    KD(WEB); host_tick(2000);
    CHECK(!strcmp(reply_text(), "Volvio el servidor") && host_voice_starts() == 1, "Reintentar usa el mismo audio");
}
/* Sin señal no hay que tocar nada: la pantalla dice que se manda solo, y se manda solo */
static void t_v_net_waits(void) {
    host_voice_script("Volvio la red", 3, VOICE_ERR_NET, 40);
    open_chat(ANA);
    KD(WEB); host_tick(1000); KD(WEB); host_tick(200); shot("v07_sin_senal");
    host_tick(5000);
    CHECK(RT()->voice_state == VOICE_TRANSCRIBING && host_voice_has_audio(), "sigue esperando (%u)", RT()->voice_state);
    host_tick(30000);
    CHECK(!strcmp(reply_text(), "Volvio la red") && host_voice_starts() == 1, "llega solo");
}
static void t_v_repeat_key(void) {
    host_voice_script("x", 3, VOICE_ERR_SERVER, 200);
    open_chat(ANA);
    KD(WEB); host_tick(1000); KD(WEB); host_tick(4000);
    CHECK(RT()->voice_state == VOICE_ERROR, "error");
    KD(OK);                      /* tecla izquierda: Repetir */
    CHECK(RT()->voice_state == VOICE_RECORDING && host_voice_starts() == 2, "Repetir graba de nuevo");
    KD(CANCEL);
    CHECK(host_top_win() == WIN_SMSV2_THREAD && !host_voice_has_audio(), "Cancelar vuelve y descarta");
}
static void t_v_no_speech(void) {
    host_voice_script("", 3, 0, 0);
    open_chat(ANA);
    KD(WEB); host_tick(1000); KD(WEB); host_tick(2000);
    CHECK(RT()->voice_state == VOICE_ERROR && RT()->voice_err == VOICE_ERR_NO_SPEECH, "avisa que no escucho");
    shot("v09_no_se_escucho");
}
static void t_v_mic_busy(void) {
    host_voice_script("x", 3, VOICE_ERR_MIC, 0);
    open_chat(ANA);
    KD(WEB);
    CHECK(RT()->voice_state == VOICE_ERROR && RT()->voice_err == VOICE_ERR_MIC, "microfono ocupado");
    shot("v10_mic_ocupado");
}
static void t_v_max_time(void) {
    open_chat(ANA);
    KD(WEB); host_tick(110500); shot("v11_quedan_10");
    host_tick(9400); CHECK(RT()->voice_state == VOICE_RECORDING, "a los 119,9 s sigue");
    host_tick(3000); CHECK(host_top_win() == WIN_SMSV2_THREAD && reply_text()[0], "a los 120 s corta y transcribe");
}
static void t_v_compose(void) {
    char big[1400]; int n = 0, w = 0;
    while (n < 450) n += sprintf(big + n, "%spalabra%d", n ? " " : "", w++);
    host_voice_script(big, 3, 0, 0);
    sms_v2_open_compose("1155550002", NULL, 0); host_pump();
    shot("v12_redactar_vacio");
    KD(WEB); host_tick(1000); KD(WEB); host_tick(1500);
    CHECK(host_top_win() == WIN_SMSV2_COMPOSE, "vuelve a Redactar");
    shot("v13_redactar_dictado");
    KD(WEB);
    CHECK(host_top_win() == WIN_SMSV2_THREAD && !strcmp(RT()->cur_key, BETO), "enviado y en el hilo de Beto");
    KD(WEB);
    char all[1600] = "";
    for (int i = 0; i < host_sent_count(); i++) { if (i) strcat(all, " "); strcat(all, host_sent_body(i)); }
    CHECK(!strcmp(all, big), "el resto pasa al hilo y se envia (%u de %u)", (unsigned)strlen(all), (unsigned)strlen(big));
}
static void t_v_alert_during(void) {
    open_chat(ANA);
    KD(WEB); host_tick(800);
    host_incoming("+5491155550002", "hola", 0);
    sms_v2_hook_alert_read(); host_pump();
    CHECK(host_top_win() == WIN_SMSV2_THREAD && !strcmp(RT()->cur_key, BETO) && !host_win_open(WIN_SMSV2_VOICE), "Leer cierra el dictado");
    host_tick(3000);
    CHECK(!reply_text()[0], "el dictado cortado no aparece en Beto");
}
#endif
static void t_v_unavailable(void) {
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_SIMULATED
    host_voice_set_available(0);
#endif
    open_chat(ANA);
    shot("v14_sin_dictado");
    KD(WEB);
    CHECK(host_top_win() == WIN_SMSV2_OPTIONS, "sin dictado la central abre Plantillas");
    KD(CANCEL);
    host_press_long(KEY_HASH, 0);
    CHECK(host_top_win() == WIN_SMSV2_THREAD, "mantener # no hace nada raro");
    pick_option(1);
    CHECK(host_top_win() == WIN_SMSV2_VOICE && RT()->voice_state == VOICE_UNAVAILABLE, "Opciones explica que falta");
    shot("v15_no_activo");
    KD(WEB);
    CHECK(host_top_win() == WIN_SMSV2_THREAD, "OK vuelve");
}
#endif

#ifndef CODIGO_ANTERIOR
/* Pantallas con los textos mas largos: letra grande, 2 SIM, nombres largos, hebreo, sin agenda */
static void screens(int font, const char *pre) {
    char n[64];
#define SH(x) do { snprintf(n, sizeof(n), "%s_%s", pre, x); shot(n); } while (0)
    host_set_sims(1, 1);
    sms_v2_persist()->font_size = (uint8)font;
    host_pb_add("Maximiliano Rodr\xC3\xADguez Etchegoyen", "1155550009");
    host_pb_add("\xD7\x90\xD7\x91\xD7\xA8\xD7\x94\xD7\x9D", "1155550010");
    add("+5491155550009", 1, 1, 1, T(23, 12, 0), "Nos vemos ma\xC3\xB1" "ana en la esquina de siempre, frente a la plaza");
    add("+5491155550009", 1, 1, 1, T(23, 12, 1), "Avisame");
    add("1155550009", 3, 0, 1, T(23, 12, 2), "No sali\xC3\xB3 este");
    add("+5491155550010", 1, 0, 0, T(21, 12, 0), "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D, \xD7\x9E\xD7\x94 \xD7\xA0\xD7\xA9\xD7\x9E\xD7\xA2?");
    add("+59899123456789", 1, 0, 0, T(3, 12, 0), "Numero de afuera sin agendar");
    add("GALICIA", 1, 0, 0, T(20, 12, 0), "Tu clave es 0000. No la compartas.");
    host_key(MSG_SMSV2_REFRESH); SH("lista");
    KD(OK); SH("lista_opciones"); KD(CANCEL);
    open_chat("1155550009"); SH("hilo_nombre_largo");
    KD(UP); SH("hilo_mensaje_elegido"); KD(OK); SH("mensaje_opciones");
    for (int i = 0; i < 4; i++) KD(DOWN);
    KD(WEB); SH("mensaje_detalles"); KD(CANCEL);
    pick_option(5); SH("mensaje_borrar"); KD(CANCEL);
    KD(DOWN); KD(OK); SH("hilo_opciones"); KD(CANCEL);
    type_reply("Texto de prueba para ver c\xC3\xB3mo queda la caja con la letra elegida, bastante largo");
    SH("hilo_escribiendo");
    KD(WEB); SH("elegir_sim"); KD(CANCEL);
    pick_option(9); SH("borrar_conversacion"); KD(CANCEL);
    KD(UP); host_key(MSG_KEYDOWN_CANCEL);
    open_chat("1155550010"); SH("hilo_hebreo"); KD(CANCEL);
    select_pos(-1); KD(WEB); SH("redactar"); KD(OK); SH("redactar_opciones"); KD(CANCEL); KD(CANCEL);
    pick_option(10); SH("ajustes"); KD(CANCEL);
    pick_option(9); SH("memoria"); KD(CANCEL);
    pick_option(3); KD(WEB); SH("borrar_varias"); KD(CANCEL); SH("borrar_varias_pregunta"); KD(CANCEL);
    host_key(MSG_KEYLONG_CANCEL);
    KD(OK); KD(DOWN); KD(WEB); SH("aviso_elegir"); KD(CANCEL);
    KD(STAR); KD(2); KD(2); SH("buscar");
    CHECK(1, "pantallas");
}
static void t_screens_normal(void) { screens(FONT_SZ_NORMAL, "p1"); }
static void t_screens_large(void) { screens(FONT_SZ_LARGE, "p2"); }
#endif

/* =========================================================================
 * Segunda revision (independiente, sobre el binario del V05): cosas que el telefono hace
 * y el simulador no hacia. Ahora el simulador las hace.
 * ========================================================================= */
#ifndef CODIGO_ANTERIOR
/* 36. Reintentar mandaba el ultimo SMS leido, no el que fallo */
static void t_reintento_texto(void) {
    int f = add(ANA, 3, 0, 0, T(24, 12, 0), "Esto es lo que fallo");
    host_key(MSG_SMSV2_REFRESH);
    open_chat(ANA); KD(UP);
    pick_option(1);
    CHECK(host_sent_count() == 1 && !strcmp(host_sent_body(0), "Esto es lo que fallo"), "salio '%s'", host_sent_count() ? host_sent_body(0) : "");
    CHECK(!host_db_exists(f) && !host_db_in_list(f), "el fallido viejo se va cuando el reintento sale");
    int n = 0;
    for (uint16 i = 0; i < RT()->msg_count; i++) if (RT()->msgs[i].mo_mt == MMISMS_MO_SEND_FAIL) n++;
    CHECK(n == 0, "no queda ninguno en rojo");
}
/* 36b. Si el reintento vuelve a fallar queda uno solo; y ofrecer la otra SIM manda el mismo texto */
static void t_reintento_otra_sim(void) {
    host_set_sims(1, 1); sms_v2_persist()->pref_sim = SIM_PREF_1;
    host_set_send_mode(HOST_SEND_FAIL);
    open_chat(ANA); type_reply("Llego a las 8"); KD(WEB);
    CHECK(host_top_win() == WIN_SMSV2_DIALOG && RT()->dlg_kind == DLG_SEND_RETRY_SIM, "ofrece la otra SIM");
    host_set_send_mode(HOST_SEND_OK);
    KD(WEB);
    CHECK(host_sent_count() == 2 && !strcmp(host_sent_body(1), "Llego a las 8"), "el segundo intento lleva el mismo texto");
    int rojos = 0, id = host_db_total() - 1;
    for (int i = 0; i < host_db_total(); i++) if (host_db_exists(i) && STATE_MO_MT(host_db_node(i)->flag) == MMISMS_MO_SEND_FAIL) rojos++;
    CHECK(rojos == 0 && host_db_sim(id) == 1, "salio por la SIM 2 y no quedan fallidos (%d)", rojos);
}
/* 37. Elegir SIM 2: PostMsg entrega una direccion, no el numero */
static void t_elegir_sim(void) {
    host_set_sims(1, 1); sms_v2_persist()->pref_sim = SIM_PREF_ASK;
    open_chat(ANA); type_reply("Por la dos"); KD(WEB);
    CHECK(RT()->dlg_kind == DLG_SIM_PICKER, "pregunta");
    KD(DOWN); KD(WEB);
    CHECK(host_sent_count() == 1 && host_db_sim(host_db_total() - 1) == 1, "hilo: sale por la SIM 2");
    type_reply("Por la uno"); KD(WEB); KD(WEB);
    CHECK(host_sent_count() == 2 && host_db_sim(host_db_total() - 1) == 0, "hilo: sale por la SIM 1");
    KD(UP); host_key(MSG_KEYDOWN_CANCEL);
    static wchar w[] = { 'H', 'o', 'l', 'a', 0 };
    sms_v2_open_compose(BETO, w, 4); host_pump();
    KD(WEB); CHECK(RT()->dlg_kind == DLG_SIM_PICKER, "redactar pregunta");
    KD(DOWN); KD(WEB);
    CHECK(host_sent_count() == 3 && host_db_sim(host_db_total() - 1) == 1, "redactar: sale por la SIM 2");
}
/* 38. Los SMS recibidos por la SIM 2 decian S1 y "Misma SIM" contestaba por la 1 */
static void t_sim_de_cada_sms(void) {
    host_set_sims(1, 1); sms_v2_persist()->pref_sim = SIM_PREF_SAME_ORIG;
    add(BETO, 1, 1, 1, T(24, 12, 0), "te escribo a la 2");
    host_key(MSG_SMSV2_REFRESH);
    CHECK(SMSV2_LT(RT(), list_pos(BETO)).last_sim == 1, "la lista sabe que entro por la SIM 2");
    sms_v2_mark_thread_unread(ANA);
    CHECK(MMISMS_UNREAD_MT_SIM(1) == 1 && MMISMS_UNREAD_MT_SIM(0) == 1, "no leidos por SIM: %u y %u", MMISMS_UNREAD_MT_SIM(0), MMISMS_UNREAD_MT_SIM(1));
    open_chat(BETO); type_reply("ok"); KD(WEB);
    CHECK(host_sent_count() == 1 && host_db_sim(host_db_total() - 1) == 1, "contesta por la SIM 2");
}
static void tics(int n) { for (int i = 0; i < n; i++) host_tick(100); }
/* 39. Borrar cientos llenaba la cola de confirmaciones y reiniciaba el telefono */
static void t_borrar_cientos(void) {
    int de_ana[900], otros = add(BETO, 1, 1, 0, T(24, 12, 0), "no me borres");
    char b[260];
    for (int i = 0; i < 900; i++) {
        snprintf(b, sizeof(b), i % 9 ? "mensaje %d" : "Este es largo, para que ocupe varias partes y se vea que se borran todas juntas, sin dejar pedazos sueltos en la memoria del telefono ni en la lista: 1234567890 1234567890, numero %d", i);
        de_ana[i] = add(ANA, 1 + (i % 4 == 0), i % 7 == 0 && i % 4, 0, T(1 + i / 60, i / 25 % 24, i % 60), b);
    }
    host_key(MSG_SMSV2_REFRESH);
    select_pos(list_pos(ANA)); pick_option(2); KD(WEB);
    CHECK(host_top_win() == WIN_SMSV2_DIALOG && RT()->dlg_kind == DLG_BUSY, "muestra el avance"); shot("r39_borrando");
    KD(WEB); CHECK(RT()->dlg_kind == DLG_BUSY, "aceptar no lo corta");
    for (int i = 0; i < 200 && host_top_win() == WIN_SMSV2_DIALOG; i++) tics(1);
    int vivos = 0, fantasmas = 0;
    for (int i = 0; i < 900; i++) { vivos += host_db_exists(de_ana[i]); fantasmas += host_db_in_list(de_ana[i]) != 0; }
    CHECK(vivos == 0 && fantasmas == 0, "quedan %d sin borrar y %d fantasmas en la lista de Stock", vivos, fantasmas);
    CHECK(host_db_exists(otros) && host_db_unread(otros), "Beto no se toca");
    CHECK(host_top_win() == WIN_SMSV2_LIST && list_pos(ANA) < 0 && list_pos(BETO) >= 0, "vuelve a la lista al dia");
    CHECK(RT()->job_kind == JOB_NONE && RT()->cnf_pend == 0, "sin trabajo pendiente");
}
/* 39b. "Detener" deja lo que falta como estaba; cerrar con la tecla roja tambien */
static void t_detener_borrado(void) {
    for (int i = 0; i < 400; i++) add(ANA, 1, 0, 0, T(1 + i / 60, 3, i % 60), "uno mas");
    host_key(MSG_SMSV2_REFRESH);
    select_pos(list_pos(ANA)); pick_option(2); KD(WEB); tics(2);
    KD(CANCEL);
    int n = host_db_count_msgs(); tics(20);
    CHECK(n > 50 && n < 390 && host_db_count_msgs() == n && RT()->job_kind == JOB_NONE, "se detuvo en %d", n);
    CHECK(list_pos(ANA) >= 0 && SMSV2_LT(RT(), list_pos(ANA)).total_msgs + 1 == n, "la lista cuenta lo que quedo");
}
/* 39c. Varias conversaciones grandes a la vez */
static void t_borrar_varias(void) {
    for (int i = 0; i < 600; i++) { char num[16]; snprintf(num, sizeof(num), "11444400%02d", i % 6); add(num, 1, i % 3 == 0, i & 1, T(1 + i / 60, 4, i % 60), "varias"); }
    host_key(MSG_SMSV2_REFRESH);
    pick_option(3);
    for (uint16 i = 0; i < RT()->list_count; i++) SMSV2_LT(RT(), i).selected = 1;
    host_key(MSG_KEYDOWN_CANCEL); /* Borrar */
    KD(WEB);
    for (int i = 0; i < 200 && host_top_win() == WIN_SMSV2_DIALOG; i++) tics(1);
    CHECK(host_db_count_msgs() == 0 && RT()->list_count == 0, "quedan %d", host_db_count_msgs());
}
/* 40. Leer una conversacion con cientos sin leer: en tandas, y pasan a la lista de leidos de Stock */
static void t_leer_cientos(void) {
    int id[300];
    for (int i = 0; i < 300; i++) id[i] = add(ANA, 1, 1, 0, T(2 + i / 60, 5, i % 60), "sin leer");
    host_key(MSG_SMSV2_REFRESH);
    open_chat(ANA); tics(120);
    int faltan = 0;
    for (int i = 0; i < 300; i++) faltan += host_db_unread(id[i]) || host_db_in_list(id[i]) != 2;
    CHECK(faltan == 0, "faltan %d", faltan);
    CHECK(MMISMS_UNREAD_MT_ALL == 0, "contador en %u", MMISMS_UNREAD_MT_ALL);
    KD(UP); host_key(MSG_KEYDOWN_CANCEL);
    for (int i = 0; i < 200; i++) id[i] = add(BETO, 1, 1, 0, T(8, 5, i % 60), "sin leer");
    host_key(MSG_SMSV2_REFRESH);
    select_pos(list_pos(BETO)); pick_option(1);
    for (int i = 0; i < 200 && host_top_win() == WIN_SMSV2_DIALOG; i++) tics(1);
    faltan = 0; for (int i = 0; i < 200; i++) faltan += host_db_unread(id[i]);
    CHECK(faltan == 0 && host_top_win() == WIN_SMSV2_LIST, "marcar desde la lista: faltan %d", faltan);
}
/* 41. Los borradores sobreviven a apagar el telefono */
static void t_borrador_apagar(void) {
    open_chat(ANA); type_reply("no me pierdas \xC3\xB1"); KD(UP); host_key(MSG_KEYDOWN_CANCEL);
    open_chat(BETO); type_reply("otro"); KD(UP); host_key(MSG_KEYDOWN_CANCEL);
    sms_v2_clear_draft(BETO);
    host_reiniciar();
    sms_v2_cold_boot_init(); sms_v2_open_list(); host_pump();
    CHECK(!strcmp(draft_of(ANA), "no me pierdas \xC3\xB1"), "quedo '%s'", draft_of(ANA));
    CHECK(!draft_of(BETO)[0], "el borrado no vuelve");
    CHECK(SMSV2_LT(RT(), list_pos(ANA)).has_draft, "la lista lo muestra");
    open_chat(ANA); CHECK(!strcmp(reply_text(), "no me pierdas \xC3\xB1"), "y vuelve a la caja");
}
/* 42. Entra un SMS con la pregunta "eliminar conversacion" abierta: ese no se borra */
static void t_borrar_y_entra(void) {
    select_pos(list_pos(ANA)); pick_option(2);
    host_incoming("+5491155550001", "recien llegado", 0); host_pump();
    int nuevo = host_db_total() - 1;
    KD(WEB);
    CHECK(host_db_exists(nuevo) && host_db_unread(nuevo), "el nuevo sigue, sin leer");
    CHECK(list_pos(ANA) >= 0 && SMSV2_LT(RT(), list_pos(ANA)).total_msgs == 1, "los viejos se borraron");
}
/* 43. Hilo abierto pero tapado: lo que entra no se marca leido hasta que se ve */
static void t_tapado_no_lee(void) {
    open_chat(ANA); KD(OK);
    CHECK(host_top_win() == WIN_SMSV2_OPTIONS, "menu encima");
    host_incoming("+5491155550001", "me viste?", 0); host_pump(); tics(20);
    int nuevo = host_db_total() - 1;
    CHECK(host_db_unread(nuevo), "sigue sin leer");
    KD(CANCEL); tics(10);
    CHECK(!host_db_unread(nuevo) && host_db_in_list(nuevo) == 2, "al destaparse, leido");
}
/* 44. Un registro que ya borro Stock no se vuelve a borrar: puede ser de otro SMS */
static void t_borrar_ajeno(void) {
    open_chat(ANA); KD(UP); KD(UP);
    pick_option(5 - 1);
    CHECK(RT()->dlg_kind == DLG_CONFIRM_DEL_MSG, "pregunta");
    uint16 rec = RT()->dlg_rec_id;
    int era = -1; for (int i = 0; i < host_db_total(); i++) if (host_db_exists(i) && host_db_node(i)->record_id == rec) era = i;
    host_stock_delete(era);
    KD(WEB);
    CHECK(host_deleted_count() == 0, "no se borro nada mas");
}
/* 45. 1500 mensajes: el tiempo no crece con el cuadrado */
/* 46. A un SMS largo le falta una parte: se dice donde, en vez de pegar lo de antes con lo de despues */
static const char *cuerpo(int k) { static char u[2000]; const SmsV2Msg *m = &RT()->msgs[k]; int o = 0;
    for (int i = 0; i < m->body_len; i++) { uint16 c = m->body[i]; if (c < 0x80) u[o++] = (char)c; else { u[o++] = (char)(0xC0 | (c >> 6)); u[o++] = (char)(0x80 | (c & 63)); } }
    u[o] = 0; return u; }
static void t_falta_parte(void) {
    char t[460]; for (int i = 0; i < 153; i++) { t[i] = 'a'; t[153 + i] = 'b'; t[306 + i] = 'c'; } t[459] = 0;
    for (int f = 0; f < 4; f++) {
        int id = add("1155550001", 1, 0, 0, T(24, 12, f), t);
        if (f < 3) host_db_perder_parte(id, f);
    }
    int dos = add("1155550001", 1, 0, 0, T(24, 12, 9), "ddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd");
    host_db_perder_parte(dos, 1);
    host_key(MSG_SMSV2_REFRESH); open_chat(ANA);
    SmsV2Runtime *rt = RT(); int k = rt->msg_count - 5;
    CHECK(!strncmp(cuerpo(k), "[falta una parte] bbb", 21), "la primera: %.30s", cuerpo(k));
    CHECK(strstr(cuerpo(k + 1), "aaa [falta una parte] ccc") != NULL, "la del medio");
    const char *u = cuerpo(k + 2); CHECK(strlen(u) == 324 && !strcmp(u + 306, " [falta una parte]"), "la ultima: %u", (unsigned)strlen(u));
    CHECK(!strcmp(cuerpo(k + 3), t) && rt->msgs[k + 3].part_count == 3, "completo, sin avisos");
    CHECK(strstr(cuerpo(k + 4), "ddd [falta una parte]") != NULL, "de dos partes llego una");
    shot("r46_falta_parte");
}
/* 47. Codificaciones raras: avisos de casilla de voz y clase de mensaje */
static void t_dcs(void) {
    static const struct { uint8 dcs; const char *t; } k[] = { { 0xC8, "Tiene 1 mensaje de voz" }, { 0xD8, "Tiene 2 mensajes de voz" }, { 0xE8, "Tenés 3 mensajes, señor Ñandú" }, { 0xF1, "clase 1" }, { 0x11, "flash" }, { 0x18, "Aviso ú" } };
    for (int i = 0; i < 6; i++) host_db_dcs(add("1155550001", 1, 0, 0, T(24, 12, i), k[i].t), k[i].dcs);
    host_key(MSG_SMSV2_REFRESH); open_chat(ANA);
    for (int i = 0; i < 6; i++) CHECK(!strcmp(cuerpo(RT()->msg_count - 6 + i), k[i].t), "DCS %02X: '%s'", k[i].dcs, cuerpo(RT()->msg_count - 6 + i));
}
/* 48. Primer arranque sobre el V05: los SMS bloqueados y las carpetas que ya habia siguen igual */
static void t_marcas_stock(void) {
    uint32 *n17 = (uint32 *)MMISMS_RAM_NV17_ADDR; uint8 n8[200] = { 0 };
    static const uint16 rec[] = { 0, 1, 7, 8, 100, 187, 188, 189, 199 };
    host_reiniciar();
    for (int malo = 0; malo < 2; malo++) {
        memset(n17, 0, 800); memset(n8, 0, 200);
        for (int i = 0; i < 9; i++) { n17[rec[i]] = (uint32)(i % 7 + 1); n8[rec[i]] = 1; }
        if (malo) n17[50] = 0x12345678; /* memoria de otra ROM */
        sdk_MMINV_Write(NV_SMS_LOCK_ITEM_ID, n8);
        sms_v2_cold_boot_init();
        for (int r = 0, i = 0; r < 1500; r++) {
            int esta = i < 9 && rec[i] == r;
            uint8 c = (esta && !malo) ? (uint8)(i % 7 + 1) : 0, b = (esta && !malo) ? 1 : 0;
            CHECK(sms_v2_nv17_get_nibble((uint16)r) == c && sms_v2_nv8_get_bit((uint16)r) == b, "SMS %d: carpeta %u bloqueo %u", r, sms_v2_nv17_get_nibble((uint16)r), sms_v2_nv8_get_bit((uint16)r));
            if (esta) i++;
        }
        sms_v2_nv17_set_nibble(1499, 5); sms_v2_persist_save(); sms_v2_cold_boot_init();
        CHECK(sms_v2_nv17_get_nibble(1499) == 5 && sms_v2_nv17_get_nibble(188) == (malo ? 0 : 7), "el segundo arranque ya no convierte");
    }
}
static void t_recorridos(void) {
    for (int i = 0; i < 1400; i++) { char num[16]; snprintf(num, sizeof(num), "11333300%02d", i % 40); add(num, 1, i % 50 == 0, 0, T(1 + i / 60, 6, i % 60), "lleno"); }
    host_key(MSG_SMSV2_REFRESH);
    uint32 a = host_box_calls(); host_key(MSG_SMSV2_REFRESH); uint32 lista = host_box_calls() - a;
    open_chat("1133330007"); a = host_box_calls(); host_key(MSG_SMSV2_REFRESH);
    CHECK(lista < 60 && host_box_calls() - a < 60, "GetOrderByBox: %u en la lista, %u en el hilo", lista, host_box_calls() - a);
}
#endif

typedef struct { const char *name; TestFn fn; int is_bug; } Test;
static const Test k_tests[] = {
    { "01 envio fallido no mueve mensajes viejos", t_fail_keeps_old_time, 1 },
    { "01b envio sin guardar no mueve mensajes viejos", t_nosave_keeps_old_time, 1 },
    { "02 indice repetido en SIM 1 y SIM 2", t_sim_index_collision, 1 },
    { "03 borrador de 300 letras entero", t_draft_not_cut, 1 },
    { "04 'Leer' otra conversacion con texto escrito", t_switch_thread_text, 1 },
    { "04b lo mismo sin auto-borrador", t_switch_thread_no_autodraft, 1 },
    { "05 confirmar borrar conversacion y entra un SMS", t_delete_thread_dialog_race, 1 },
    { "05b confirmar borrar mensaje y entran SMS", t_delete_msg_dialog_race, 1 },
    { "06 borrador de Redactar en su conversacion", t_compose_draft_key, 1 },
    { "07 enviar no borra un borrador ajeno", t_send_keeps_orphan, 1 },
    { "07b dos borradores sin destinatario", t_two_orphans, 1 },
    { "08 borrar conversacion con texto escrito", t_delete_open_thread_with_text, 1 },
    { "09 marcar no leido solo el ultimo", t_mark_unread_last, 1 },
    { "10 confirmacion de envio no mueve la lectura", t_send_done_keeps_position, 1 },
    { "11 mensajes de mas de 319 letras", t_long_messages, 1 },
    { "11b reintentar mensaje muy largo", t_retry_too_long, 1 },
    { "12 numero al reintentar", t_retry_number, 1 },
    { "13 alfabeto GSM y contador", t_gsm_table, 1 },
    { "14 remitentes alfanumericos", t_alnum_sender, 1 },
    { "15 seleccion multiple con SMS entrantes", t_multi_select_race, 1 },
    { "16 tecla Borrar con control nativo", t_native_backspace, 1 },
    { "17 tecla # con control nativo", t_native_hash, 1 },
    { "18 'Leer' con varios remitentes", t_alert_list_front, 1 },
    { "19 hilo tapado por la lista", t_open_thread_under_list, 1 },
    { "20 copiar a respuesta suma", t_copy_appends, 1 },
    { "21 borrador sin cambios no se mueve", t_draft_no_touch, 1 },
    { "22 informe de entrega", t_delivery_mark, 1 },
    { "23 SMS guardado en la SIM", t_sim_async_body, 0 },
    { "24 burbuja enviando", t_sending_bubble, 1 },
    { "25 'Reintentar' en un mensaje recibido", t_retry_on_received, 1 },
    { "26 falla el primero de dos envios", t_retry_two_pending, 1 },
    { "27 un fallo no tapa otra pregunta", t_fail_keeps_question, 1 },
    { "28 el aviso dice a quien iba", t_retry_says_who, 1 },
    { "29 menus y preguntas siempre a la vista", t_covered_never_paints, 1 },
    { "30 'Marcar' hace lo que decia el menu", t_mark_label_frozen, 1 },
    { "31 responder a un remitente con nombre", t_no_reply_to_name, 1 },
    { "32 SMS sin remitente", t_unknown_sender, 1 },
    { "33 registro reutilizado por Stock", t_reused_record_time, 1 },
    { "34 la red nunca confirma", t_cnf_never_comes, 0 },
    { "35 texto largo desde otra app", t_prefill_too_long, 1 },
#ifndef CODIGO_ANTERIOR
    { "36 reintentar manda el texto que fallo", t_reintento_texto, 1 },
    { "36b probar con la otra SIM", t_reintento_otra_sim, 1 },
    { "37 elegir SIM 1 o SIM 2", t_elegir_sim, 1 },
    { "38 SIM por la que entro cada SMS", t_sim_de_cada_sms, 1 },
    { "39 borrar 900 mensajes", t_borrar_cientos, 1 },
    { "39b detener un borrado largo", t_detener_borrado, 1 },
    { "39c borrar varias conversaciones grandes", t_borrar_varias, 1 },
    { "40 cientos sin leer", t_leer_cientos, 1 },
    { "41 borradores despues de apagar", t_borrador_apagar, 1 },
    { "42 entra un SMS mientras pregunta si borrar", t_borrar_y_entra, 1 },
    { "43 conversacion tapada no marca leido", t_tapado_no_lee, 1 },
    { "44 no borrar un registro reutilizado", t_borrar_ajeno, 1 },
    { "45 recorridos con 1400 mensajes", t_recorridos, 1 },
    { "46 falta una parte", t_falta_parte, 0 },
    { "47 codificaciones", t_dcs, 0 },
    { "48 marcas de Stock", t_marcas_stock, 0 },
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_SIMULATED
    { "V1 dictar con la caja vacia", t_v_direct, 0 },
    { "V2 mantener # agrega", t_v_long_hash, 0 },
    { "V3 central larga con texto", t_v_central_long_never_sends_twice, 0 },
    { "V4 dictado mas largo que un SMS", t_v_overflow, 0 },
    { "V5 salir y volver con resto", t_v_overflow_leave, 0 },
    { "V6 reintento automatico", t_v_auto_retry, 0 },
    { "V7 reintento manual", t_v_manual_retry, 0 },
    { "V7b sin señal espera sola", t_v_net_waits, 0 },
    { "V8 repetir y cancelar", t_v_repeat_key, 0 },
    { "V9 sin voz", t_v_no_speech, 0 },
    { "V10 microfono ocupado", t_v_mic_busy, 0 },
    { "V11 maximo 120 s", t_v_max_time, 0 },
    { "V12 dictado en Redactar", t_v_compose, 0 },
    { "V13 aviso durante el dictado", t_v_alert_during, 0 },
#endif
    { "V14 sin backend", t_v_unavailable, 0 },
    { "P1 pantallas con letra normal y 2 SIM", t_screens_normal, 0 },
    { "P2 pantallas con letra grande y 2 SIM", t_screens_large, 0 },
#endif
};

#include <sys/wait.h>
#include <unistd.h>
int main(int argc, char **argv) {
    if (argc > 1) { snprintf(g_out, sizeof(g_out), "%s", argv[1]); mkdir(g_out, 0755); }
    int total_ok = 0, total_bad = 0, runs = 0;
    static const char *modes[4] = { "propio", "nativo", "propio+foco sincronico", "nativo+foco sincronico" };
    for (unsigned i = 0; i < sizeof(k_tests) / sizeof(k_tests[0]); i++) {
        int bad_modes = 0; char which[128] = "";
        for (int m = 0; m < 4; m++) {
            int pfd[2]; if (pipe(pfd)) return 2;
            fflush(stdout);
            pid_t pid = fork();
            if (pid == 0) {
                alarm(30);
                if (m != 1) g_out[0] = 0;      /* capturas con el control nativo, como en el telefono */
                host_set_native_edit(m & 1); host_set_sync_focus(m >> 1);
                g_cur = k_tests[i].name;
                g_quiet = bad_modes > 0;       /* el detalle, solo la primera vez que falla */
                base();
                k_tests[i].fn();
                SmsV2Runtime *rt = RT();
                CHECK(host_statusbar_violations() == 0, "barra de estado escrita");
                CHECK(host_stats()->heap_bad_free == 0, "SCI_FREE invalido");
                CHECK(host_stats()->heap_live <= sizeof(SmsV2Runtime) + sizeof(SmsV2Store) + SMSV2_THREADS_BYTES + 256u, "fuga de memoria (%u vivos)", host_stats()->heap_live);
                CHECK(host_stats()->calls_unsimulated == 0, "API Stock inesperada");
#ifndef CODIGO_ANTERIOR
                CHECK(host_list_faults() == 0, "%d operaciones romperian la lista de Stock", host_list_faults());
                CHECK(host_cnf_max() < 400, "%d confirmaciones en cola (con 500 se reinicia)", host_cnf_max());
#endif
                CHECK(rt->msg_focus < (int16)rt->msg_count || rt->msg_count == 0, "foco fuera de rango");
                int r[2] = { g_ok, g_bad };
                if (write(pfd[1], r, sizeof(r)) != sizeof(r)) _exit(9);
                fflush(stdout);
                _exit(g_bad ? 1 : 0);
            }
            close(pfd[1]);
            int r[2] = { 0, 0 }, st = 0;
            if (read(pfd[0], r, sizeof(r)) != sizeof(r)) { r[1] = 1; printf("      - el proceso termino mal\n"); }
            close(pfd[0]);
            waitpid(pid, &st, 0);
            total_ok += r[0]; total_bad += r[1]; runs++;
            if (r[1] || !WIFEXITED(st) || WEXITSTATUS(st)) { bad_modes++; strcat(which, which[0] ? ", " : ""); strcat(which, modes[m]); }
        }
        printf("  %-48s %s%s%s\n", k_tests[i].name, bad_modes ? "FALLA en " : "OK", which, "");
        if (bad_modes && k_tests[i].is_bug) g_bugs_bad++;
    }
    printf("\nREGRESION: %d comprobaciones OK, %d fallas, %d ejecuciones, %d errores conocidos presentes\n", total_ok, total_bad, runs, g_bugs_bad);
    return total_bad ? 1 : 0;
}
