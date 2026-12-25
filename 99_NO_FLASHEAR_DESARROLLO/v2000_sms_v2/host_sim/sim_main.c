/* =========================================================================
 * Simulador host de Mensajes V2: 1500 SMS en hilos + dictado por voz.
 * Corre la logica real de src/<archivo>.c (store, UI, voz) contra host_sdk.c y
 * verifica comportamiento + guarda capturas PNG en out/sim/.
 * Uso: ./sim_v2 [carpeta_salida]
 * ========================================================================= */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "host_sdk.h"

static int g_fail = 0, g_pass = 0;
static char g_out[256] = "out/sim";

#define CHECK(cond, ...) do { if (cond) { g_pass++; } else { g_fail++; printf("  FALLA: "); printf(__VA_ARGS__); printf("  (%s:%d)\n", __FILE__, __LINE__); } } while (0)

static void shot(const char *name) {
    char p[400];
    host_refresh_statusbar();
    snprintf(p, sizeof(p), "%s/%s.png", g_out, name);
    host_save_png(p);
    printf("  captura: %s\n", p);
}

static uint32 T(int d, int h, int m) { return host_Tm2Second(0, (uint32)m, (uint32)h, (uint32)d, 12, 2026); }

static const char *mama_rx[] = {
    "Hola hijo! Cuando llegas a cenar hoy?", "Compraste el pan?", "Te llamo mas tarde", "Acordate de la reunion de manana",
    "Genial, te esperamos en casa con tu hermana!", "Llevas abrigo? Esta fresco", "Feliz dia! Te quiero mucho", "Avisame cuando llegues",
    "Que tal el trabajo hoy? Te noto cansado ultimamente, descansa un poco el fin de semana y veni a almorzar el domingo que hago ravioles.",
    "La abuela pregunta por vos", "Mañana voy al médico a las 10, ¿me acompañás?"
};
static const char *mama_tx[] = {
    "Salgo en 15 min, llevo empanadas!", "Si, ya lo compre", "Dale, hablamos", "Si, no me olvido", "Llegue bien",
    "Todo bien, mucho laburo nomas", "Gracias ma!", "El domingo voy seguro", "Perfecto, nos vemos", "Ahí voy"
};

static void seed_main_db(void) {
    host_pb_add("Mamá", "+5491155551234");
    host_pb_add("Laura", "1166667777");
    host_pb_add("Carlos Trabajo", "+5491144443333");
    host_pb_add("Rosario Tía Ana", "03414556677");
    /* Mama: 600 mensajes en 90 dias, recibidos y enviados intercalados, numero en 3 formatos */
    const char *mama_fmt[] = { "+5491155551234", "01115 5555-1234", "1155551234" };
    for (int i = 0; i < 600; i++) {
        int day_back = 89 - (i * 90) / 600;
        uint32 t = T(24, 9, 0) - (uint32)day_back * 86400u + (uint32)((i % 7) * 1500 + (i % 3) * 61);
        int out = (i % 3 == 1);
        HostSmsSpec s = { mama_fmt[i % 3], (uint8)(out ? 2 : 1), (uint8)(!out && i >= 597), 0, t,
                          out ? mama_tx[i % 10] : mama_rx[i % 11] };
        host_db_add(&s);
    }
    /* Laura: 300 */
    for (int i = 0; i < 300; i++) {
        uint32 t = T(24, 8, 0) - (uint32)(60 - i / 5) * 86400u + (uint32)(i % 5) * 900u;
        HostSmsSpec s = { (i % 2) ? "+54 9 11 6666-7777" : "1166667777", (uint8)((i % 2) ? 1 : 2), 0, 0, t,
                          (i % 2) ? "Paso a las 18 por tu casa?" : "Dale, te espero" };
        host_db_add(&s);
    }
    /* Carlos: 100 con multiparte (UDH) y acentos (UCS-2) */
    for (int i = 0; i < 100; i++) {
        uint32 t = T(23, 10, 0) - (uint32)(30 - i / 4) * 86400u + (uint32)(i % 4) * 600u;
        const char *body = (i % 10 == 0)
            ? "Recordatorio: mañana la reunión empieza 9:30 en la oficina de Corrientes. Traé el informe impreso, las planillas de stock y el presupuesto del cliente nuevo para revisarlo juntos antes del almuerzo."
            : (i % 10 == 5) ? "Este mensaje es largo a proposito para probar SMS multiparte en GSM-7: el telefono debe unir las partes en una sola burbuja sin perder texto ni repetir el encabezado UDH de concatenacion."
            : "Ok, lo vemos en la oficina";
        HostSmsSpec s = { "+5491144443333", (uint8)((i % 3 == 0) ? 2 : 1), 0, 0, t, body };
        host_db_add(&s);
    }
    HostSmsSpec fail = { "+5491144443333", 3, 0, 0, T(23, 18, 2), "No se pudo enviar este aviso" };
    host_db_add(&fail);
    /* SUBE (alfanumerico) y Tia Ana (Rosario, 0341 15 ...) */
    for (int i = 0; i < 20; i++) { HostSmsSpec s = { "SUBE", 1, 0, 0, T(20, 7, 0) - (uint32)i * 86400u, "Carga SUBE acreditada: $5000" }; host_db_add(&s); }
    for (int i = 0; i < 12; i++) { HostSmsSpec s = { (i % 2) ? "0341 15 455-6677" : "+5493414556677", (uint8)(1 + (i % 2 == 0)), 0, 0, T(22, 12, 0) - (uint32)i * 7200u, "Besos desde Rosario!" }; host_db_add(&s); }
    /* Relleno hasta 1500 registros NV con conversaciones cortas */
    int k = 0;
    while (host_db_count_records() < 1500) {
        char num[24];
        snprintf(num, sizeof(num), "+54911%08d", 30000000 + (k % 150) * 7919);
        HostSmsSpec s = { num, (uint8)(1 + (k % 4 == 3)), 0, 0, T(15, 10, 0) - (uint32)(k % 40) * 86400u + (uint32)k, "Hola! Confirmo el turno." };
        if (host_db_add(&s) < 0) break;
        k++;
    }
}

/* ---------------- Pruebas unitarias de funciones puras ---------------- */
static void test_normalize(void) {
    printf("\n[1] Normalizacion de numeros (Argentina)\n");
    struct { const char *in, *out; } v[] = {
        { "+54 9 11 5555-1234", "1155551234" }, { "+5491155551234", "1155551234" }, { "01115 5555-1234", "1155551234" },
        { "1155551234", "1155551234" }, { "15 5555 1234", "1155551234" }, { "+54 11 5555 1234", "1155551234" },
        { "0341 15 455-6677", "3414556677" }, { "+5493414556677", "3414556677" }, { "02944 15 123456", "2944123456" },
        { "911", "911" }, { "SUBE", "SUBE" }, { "Movistar", "MOVISTAR" }, { "0054 9 11 5555 1234", "1155551234" },
    };
    for (unsigned i = 0; i < sizeof(v) / sizeof(v[0]); i++) {
        char k[SMSV2_KEY_MAX];
        sms_v2_normalize_number(v[i].in, k, sizeof(k));
        CHECK(!strcmp(k, v[i].out), "'%s' -> '%s' (esperado '%s')", v[i].in, k, v[i].out);
    }
}

static void test_segments(void) {
    printf("\n[2] Contador GSM-7 / UCS-2\n");
    wchar w[400]; uint8 ucs; uint16 used, lim, parts, rem;
    uint16 n = host_utf8_to_w("Hola", w, 400);
    sms_v2_count_segments(w, n, &ucs, &used, &lim, &parts, &rem);
    CHECK(!ucs && rem == 156 && parts == 1, "Hola: ucs=%u rem=%u parts=%u", ucs, rem, parts);
    n = host_utf8_to_w("Mañana será", w, 400); /* ñ GSM basico, á reducido */
    sms_v2_count_segments(w, n, &ucs, &used, &lim, &parts, &rem);
    CHECK(!ucs && used == 11, "Mañana será (modo reducido): ucs=%u used=%u", ucs, used);
    n = host_utf8_to_w("שלום", w, 400);
    sms_v2_count_segments(w, n, &ucs, &used, &lim, &parts, &rem);
    CHECK(ucs && rem == 66, "hebreo: ucs=%u rem=%u", ucs, rem);
    for (int i = 0; i < 161; i++) w[i] = 'a';
    sms_v2_count_segments(w, 161, &ucs, &used, &lim, &parts, &rem);
    CHECK(parts == 2 && rem == 145, "161 chars: parts=%u rem=%u", parts, rem);
}

static void test_day_labels(void) {
    printf("\n[3] Etiquetas de fecha (fix 'Ayer')\n");
    char b[24];
    host_set_now(T(24, 1, 0)); /* 24/12 01:00 */
    sms_v2_format_smart_time(T(22, 23, 0), 1, b, sizeof(b));
    CHECK(strcmp(b, "Ayer") != 0, "anteayer 23 h no debe decir Ayer (dio '%s')", b);
    sms_v2_format_smart_time(T(23, 23, 0), 1, b, sizeof(b));
    CHECK(!strcmp(b, "Ayer"), "ayer 23 h -> '%s'", b);
    sms_v2_format_day_label(T(24, 0, 30), b, sizeof(b));
    CHECK(!strcmp(b, "Hoy"), "hoy -> '%s'", b);
    sms_v2_format_day_label(T(21, 9, 0), b, sizeof(b));
    CHECK(!strcmp(b, "Lun 21/12"), "21/12/2026 es lunes -> '%s'", b);
}

/* ---------------- Escenarios de UI ---------------- */
static int find_list_pos(const char *key) {
    SmsV2Runtime *rt = sms_v2_rt();
    for (uint16 i = 0; i < rt->list_count; i++) if (!strcmp(SMSV2_LT(rt, i).key, key)) return i;
    return -1;
}

static void open_list_pos(int pos) {
    SmsV2Runtime *rt = sms_v2_rt();
    while (rt->list_sel < pos) host_key(MSG_KEYDOWN_DOWN);
    while (rt->list_sel > pos) host_key(MSG_KEYDOWN_UP);
    host_key(MSG_KEYDOWN_WEB);
}

static void scenario_1500(void) {
    printf("\n[4] Indice con 1500 SMS\n");
    host_set_now(T(24, 18, 40));
    seed_main_db();
    int recs = host_db_count_records(), msgs = host_db_count_msgs();
    printf("  base simulada: %d registros NV, %d mensajes (multiparte = varios registros)\n", recs, msgs);
    CHECK(recs == 1500, "registros NV = %d (esperado 1500)", recs);
    HostSmsSpec extra = { "+5491100000000", 1, 0, 0, T(24, 18, 39), "no deberia entrar" };
    CHECK(host_db_add(&extra) < 0, "con 1500 registros el almacenamiento debe estar lleno");

    sms_v2_cold_boot_init();
    host_stats_reset_io();
    sms_v2_open_list();
    host_pump();
    SmsV2Runtime *rt = sms_v2_rt();
    HostStats *hs = host_stats();
    CHECK(rt && rt->store, "store reservado");
    CHECK(rt->idx_count == (uint16)msgs, "SMS indexados %u de %d", rt->idx_count, msgs);
    CHECK(rt->threads_dropped == 0, "conversaciones descartadas = %u", rt->threads_dropped);
    uint32 sum = 0; for (uint16 i = 0; i < rt->thread_count; i++) sum += rt->threads[i].total_msgs;
    CHECK(sum == rt->idx_count, "suma de mensajes por hilo %u == indice %u", sum, rt->idx_count);
    printf("  conversaciones: %u | lecturas NV de SMS al abrir: %u | lecturas EFS: %u | busquedas agenda: %u\n",
           rt->list_count, hs->nv_sms_reads, hs->efs_reads, hs->pb_lookups);
    CHECK(hs->nv_sms_reads <= 12, "abrir la lista no debe decodificar los 1500 (leyo %u)", hs->nv_sms_reads);
    int pm = find_list_pos("1155551234");
    CHECK(pm >= 0, "hilo de Mama presente (3 formatos de numero unificados)");
    if (pm >= 0) CHECK(SMSV2_LT(rt, pm).total_msgs == 600, "Mama tiene %u mensajes (esperado 600)", SMSV2_LT(rt, pm).total_msgs);
    CHECK(find_list_pos("3414556677") >= 0, "Tia Ana (0341 15 ... y +54 9 341 ...) unificada");
    CHECK(SMSV2_LT(rt, 0).last_time >= SMSV2_LT(rt, 1).last_time, "lista ordenada por fecha");
    shot("01_lista");
    host_stats_reset_io();
    host_key(MSG_SMSV2_REFRESH);
    CHECK(hs->efs_reads == 0, "volver a armar la lista no relee la memoria flash (lecturas EFS: %u)", hs->efs_reads);

    host_stats_reset_io();
    host_key(MSG_KEYDOWN_WEB); /* abre "Nuevo mensaje" (sel -1) -> volver */
    host_key(MSG_KEYDOWN_CANCEL);
    host_key(MSG_KEYDOWN_DOWN);
    host_key(MSG_KEYDOWN_DOWN);
    host_key(MSG_KEYDOWN_DOWN);
    host_key(MSG_KEYDOWN_DOWN);
    host_key(MSG_KEYDOWN_DOWN);
    host_key(MSG_KEYDOWN_DOWN);
    shot("02_lista_desplazada");
    printf("  lecturas NV extra al desplazar 6 filas: %u (solo filas nuevas visibles)\n", hs->nv_sms_reads);
}

static void scenario_thread_paging(void) {
    printf("\n[5] Hilo de 600 mensajes: ventana, orden cronologico y paginacion\n");
    SmsV2Runtime *rt = sms_v2_rt();
    host_stats_reset_io();
    open_list_pos(find_list_pos("1155551234"));
    CHECK(host_top_win() == WIN_SMSV2_THREAD, "hilo abierto");
    CHECK(rt->tmsg_count == 600, "mensajes del hilo %u", rt->tmsg_count);
    CHECK(rt->msg_count == SMSV2_WIN_MSGS && rt->win_start == 600 - SMSV2_WIN_MSGS, "ventana inicial = los %u mas nuevos (start %u)", rt->msg_count, rt->win_start);
    int ordered = 1, has_in = 0, has_out = 0;
    for (uint16 i = 1; i < rt->msg_count; i++) {
        if (rt->msgs[i].time < rt->msgs[i - 1].time) ordered = 0;
    }
    for (uint16 i = 0; i < rt->msg_count; i++) { if (rt->msgs[i].is_outgoing) has_out = 1; else has_in = 1; }
    CHECK(ordered, "ventana en orden cronologico");
    CHECK(has_in && has_out, "enviados y recibidos intercalados (antes: solo bandeja de entrada)");
    CHECK(host_stats()->nv_sms_reads <= SMSV2_WIN_MSGS + 4, "abrir hilo decodifica solo la ventana (%u lecturas)", host_stats()->nv_sms_reads);
    CHECK(host_statusbar_violations() == 0, "barra de estado intacta");
    shot("03_hilo_nuevos");

    /* Subir por TODO el historial y verificar que se visitan los 600 en orden inverso */
    SmsV2Store *st = rt->store;
    MMISMS_STATE_T *expect[600];
    for (int i = 0; i < 600; i++) expect[i] = st->idx[st->thread_msgs[i]].node;
    int visited = 0, ok_seq = 1;
    MMISMS_STATE_T *last = NULL;
    int saved_top_chip = 0;
    for (int press = 0; press < 4000; press++) {
        host_key(MSG_KEYDOWN_UP);
        if (rt->msg_focus >= 0) {
            MMISMS_STATE_T *n = rt->msgs[rt->msg_focus].node_ptr;
            if (n != last) {
                int want = 599 - visited;
                if (want < 0 || expect[want] != n) { ok_seq = 0; break; }
                visited++;
                last = n;
            }
        }
        if (!saved_top_chip && rt->win_start > 0 && rt->msg_focus == 0) { shot("04_hilo_aviso_anteriores"); saved_top_chip = 1; }
        if (rt->win_start == 0 && rt->msg_focus == 0) break;
    }
    CHECK(ok_seq && visited == 600, "Arriba recorre los 600 mensajes en orden (visitados %d)", visited);
    CHECK(rt->win_start == 0, "llego al principio del historial");
    shot("05_hilo_principio");
    /* Bajar todo de nuevo hasta el editor */
    for (int press = 0; press < 4000 && rt->msg_focus >= 0; press++) host_key(MSG_KEYDOWN_DOWN);
    CHECK(rt->msg_focus == -1 && rt->win_start == 600 - SMSV2_WIN_MSGS, "Abajo vuelve al final y al editor (start %u)", rt->win_start);
}

static void scenario_send_and_incoming(void) {
    printf("\n[6] Enviar, recibir mientras se lee historial\n");
    SmsV2Runtime *rt = sms_v2_rt();
    /* la memoria quedo llena (1500): como haria el usuario, se borra una conversacion vieja de relleno */
    int full_before = host_db_count_records();
    sms_v2_delete_thread("1130000000");
    host_key(MSG_SMSV2_REFRESH);
    CHECK(host_db_count_records() < full_before, "borrar una conversacion libera lugar (%d -> %d registros)", full_before, host_db_count_records());
    uint16 before = rt->tmsg_count;
    rt->pending_reply_len = host_utf8_to_w("Voy saliendo ya!", rt->pending_reply, SMSV2_MAX_MSG_CHARS);
    host_key(MSG_FULL_PAINT);
    shot("06_hilo_escribiendo");
    host_key(MSG_KEYDOWN_WEB); /* Enviar */
    host_pump();
    CHECK(host_stats()->sends == 1, "SendSmsWithData llamado");
    CHECK(!strcmp(host_last_sent_body_ascii(), "Voy saliendo ya!"), "texto enviado '%s'", host_last_sent_body_ascii());
    CHECK(rt->tmsg_count == before + 1, "hilo crece a %u", rt->tmsg_count);
    CHECK(rt->msg_count > 0 && rt->msgs[rt->msg_count - 1].is_outgoing, "ultima burbuja = enviada");
    shot("07_hilo_enviado");

    /* leer historial (10 arriba) y que llegue un SMS: la ventana no debe saltar */
    for (int i = 0; i < 10; i++) host_key(MSG_KEYDOWN_UP);
    MMISMS_STATE_T *anchor = rt->msgs[rt->msg_focus].node_ptr;
    host_set_now(host_now() + 30);
    host_incoming("+5491155551234", "Dale, te espero con la comida", 0);
    CHECK(rt->msg_focus >= 0 && rt->msgs[rt->msg_focus].node_ptr == anchor, "al llegar un SMS se mantiene el mensaje enfocado");
    CHECK(rt->tmsg_count == before + 2, "llego el SMS nuevo (%u)", rt->tmsg_count);
    host_key(MSG_KEYDOWN_CANCEL); /* volver a la lista */
    CHECK(host_top_win() == WIN_SMSV2_LIST, "volvio a la lista");
}

static void scenario_search(void) {
    printf("\n[7] Busqueda\n");
    SmsV2Runtime *rt = sms_v2_rt();
    rt->search_mode = 1;
    rt->search_len = host_utf8_to_w("rosario", rt->search_query, 24);
    host_key(MSG_SMSV2_REFRESH);
    CHECK(rt->list_count >= 1 && !strcmp(SMSV2_LT(rt, 0).key, "3414556677"), "buscar 'rosario' encuentra a Tia Ana (por nombre/vista previa), %u resultados", rt->list_count);
    shot("08_busqueda");
    rt->search_mode = 0; rt->search_len = 0;
    host_key(MSG_SMSV2_REFRESH);
}

static void scenario_voice(void) {
    printf("\n[8] Dictado por voz (backend %s)\n", sms_v2_voice_backend()->name);
    SmsV2Runtime *rt = sms_v2_rt();
    open_list_pos(find_list_pos("1166667777")); /* Laura */
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_SIMULATED
    host_press(KEY_WEB); /* caja vacia: la tecla central dice "Dictar" */
    CHECK(host_top_win() == WIN_SMSV2_VOICE && rt->voice_state == VOICE_RECORDING, "tecla central con la caja vacia: graba al instante");
    host_tick(2300);
    shot("09_voz_grabando");
    host_press(KEY_WEB);
    host_tick(200);
    CHECK(rt->voice_state == VOICE_TRANSCRIBING, "transcribiendo");
    shot("10_voz_transcribiendo");
    host_tick(1500);
    CHECK(host_top_win() == WIN_SMSV2_THREAD, "vuelve solo al hilo");
    CHECK(rt->pending_reply_len > 10, "texto insertado en la respuesta (%u car.)", rt->pending_reply_len);
    host_key(MSG_FULL_PAINT);
    shot("11_voz_insertado");
#else
    host_press(KEY_OK); host_press(KEY_DOWN); host_press(KEY_WEB); /* Opciones > Dictar */
    CHECK(host_top_win() == WIN_SMSV2_VOICE && rt->voice_state == VOICE_UNAVAILABLE, "sin backend: pantalla explicativa, sin llamadas de audio");
    CHECK(host_stats()->calls_unsimulated == 0, "ninguna API de audio invocada");
    shot("09_voz_no_disponible");
    host_press(KEY_WEB);
    CHECK(host_top_win() == WIN_SMSV2_THREAD, "OK vuelve al hilo");
#endif
    rt->pending_reply_len = 0;
    host_key(MSG_KEYDOWN_CANCEL);
}

static void scenario_compose_and_delete(void) {
    printf("\n[9] Redactar, opciones y borrar conversacion\n");
    SmsV2Runtime *rt = sms_v2_rt();
    host_key(MSG_KEYDOWN_OK); /* Opciones de la lista */
    shot("13_opciones_lista");
    host_key(MSG_KEYDOWN_CANCEL);
    int ps = find_list_pos("SUBE");
    CHECK(ps >= 0, "SUBE presente");
    uint16 before = rt->list_count;
    int recs_before = host_db_count_records();
    while (rt->list_sel < ps) host_key(MSG_KEYDOWN_DOWN);
    while (rt->list_sel > ps) host_key(MSG_KEYDOWN_UP);
    sms_v2_delete_thread("SUBE");
    while (sms_v2_job_step()) host_pump();
    host_key(MSG_SMSV2_REFRESH);
    CHECK(rt->list_count == before - 1 && find_list_pos("SUBE") < 0, "conversacion SUBE borrada (%u -> %u)", before, rt->list_count);
    CHECK(host_db_count_records() == recs_before - 20, "se liberan los 20 registros de SUBE (%d -> %d)", recs_before, host_db_count_records());
}

static void scenario_many_threads(void) {
    printf("\n[10] Mas de %u conversaciones\n", SMSV2_MAX_THREADS);
    SmsV2Runtime *rt = sms_v2_rt();
    sms_v2_delete_thread("1166667777"); /* Laura: libera lugar para 80 numeros nuevos */
    while (sms_v2_job_step()) host_pump(); /* en el telefono lo hace el dialogo de avance */
    host_key(MSG_SMSV2_REFRESH);
    uint16 distinct_before = (uint16)(rt->thread_count + rt->threads_dropped);
    CHECK(1500 - host_db_count_records() >= 80, "hay lugar para 80 SMS nuevos (%d libres)", 1500 - host_db_count_records());
    for (int i = 0; i < 80; i++) {
        char num[24]; snprintf(num, sizeof(num), "+54922%08d", 1000000 + i * 37);
        HostSmsSpec s = { num, 1, 1, 0, host_now() - 4000u + (uint32)i, "Promo" };
        if (host_db_add(&s) < 0) break;
    }
    host_key(MSG_SMSV2_REFRESH);
    printf("  conversaciones %u, sin mostrar %u\n", rt->thread_count, rt->threads_dropped);
    CHECK(rt->thread_count == SMSV2_MAX_THREADS, "tope de %u conversaciones", SMSV2_MAX_THREADS);
    CHECK(rt->threads_dropped > 0, "se informa cuantas no entran");
    CHECK(rt->thread_count + rt->threads_dropped == distinct_before + 80, "se cuentan conversaciones (no mensajes): %u mostradas + %u sin mostrar (antes %u)", rt->thread_count, rt->threads_dropped, distinct_before);
    CHECK(find_list_pos("1155551234") >= 0 && find_list_pos("1144443333") >= 0, "Mama y Carlos (recientes) siguen en la lista");
    {
        int promos_found = 0;
        for (int i = 0; i < 80; i++) {
            char k[24]; snprintf(k, sizeof(k), "22%08d", 1000000 + i * 37);
            if (find_list_pos(k) >= 0) promos_found++;
        }
        CHECK(promos_found == 80, "entran las 80 conversaciones nuevas; quedan afuera las mas viejas (%d/80)", promos_found);
    }
    while (rt->list_sel + 1 < (int16)rt->list_count) host_key(MSG_KEYDOWN_DOWN);
    shot("14_lista_final_aviso");
}

int main(int argc, char **argv) {
    if (argc > 1) snprintf(g_out, sizeof(g_out), "%s", argv[1]);
    mkdir("out", 0755);
    mkdir(g_out, 0755);
    host_init(T(24, 18, 40));
    printf("Simulador Mensajes V2 (1500 SMS en hilos + dictado) - backend de voz: %s\n", sms_v2_voice_backend()->name);
    test_normalize();
    test_segments();
    test_day_labels();
    scenario_1500();
    scenario_thread_paging();
    scenario_send_and_incoming();
    scenario_search();
    scenario_voice();
    scenario_compose_and_delete();
    scenario_many_threads();

    HostStats *hs = host_stats();
    SmsV2Runtime *rt = sms_v2_rt();
    printf("\n[11] Memoria y robustez\n");
    printf("  heap vivo %u B | pico %u B | reservas %u | liberaciones %u | runtime %u B | store %u B\n",
           hs->heap_live, hs->heap_peak, hs->heap_allocs, hs->heap_frees, (unsigned)sizeof(SmsV2Runtime), (unsigned)sizeof(SmsV2Store));
    CHECK(hs->heap_bad_free == 0, "sin SCI_FREE invalidos");
    CHECK(hs->heap_live <= sizeof(SmsV2Runtime) + sizeof(SmsV2Store) + SMSV2_THREADS_BYTES + 256u, "sin fugas: vivo %u B = runtime + store", hs->heap_live);
    CHECK(hs->calls_unsimulated == 0, "ninguna API Stock inesperada (%u)", hs->calls_unsimulated);
    CHECK(host_list_faults() == 0 && host_cnf_max() < 400, "la lista de Stock queda sana y su cola no se llena (%d, %d)", host_list_faults(), host_cnf_max());
    CHECK(host_statusbar_violations() == 0, "nunca se escribio en la barra de estado (y < 18)");
    (void)rt;
    printf("\nRESULTADO: %d pruebas OK, %d fallas\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
