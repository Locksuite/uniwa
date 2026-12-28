/* Mensajes completo con el backend de red de verdad (sms_v2_voice_red.c + vd_client.c) contra el servidor
 * de dictado real, por TCP. El telefono es host_dictado.c. Lo maneja dictado/pruebas/prueba_rom.py:
 *   sim_dictado PRUEBA SMS_CONFIG ARCHIVO_PCM TEXTO_ESPERADO FACTOR [CAPTURAS] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "host_dictado.h"
#include "voz/vd_client.h"

static int g_bad;
static double g_factor = 20;
static const char *g_sms, *g_esperado, *g_out = "";
static int16 *g_pcm; static uint32 g_pcm_n;
#define CHECK(c, ...) do { if (!(c)) { g_bad++; printf("      - "); printf(__VA_ARGS__); printf("  (linea %d)\n", __LINE__); } } while (0)
#define KD(k) host_press(KEY_##k)
#define RT() sms_v2_rt()
#define ANA "1155550001"

/* sin red no hay a quien esperar: pasa rapido */
static void ir(uint32 ms) { for (uint32 i = 0; i < ms; i += 100) { host_tick(100); usleep(g_hd.sin_red ? 200 : (useconds_t)(100000.0 / g_factor)); } }
static void shot(const char *n) { if (!*g_out) return; char p[300]; host_refresh_statusbar(); snprintf(p, sizeof(p), "%s/%s.png", g_out, n); host_save_png(p); }
static const char *caja(void) {
    static char u[8000]; int p = 0; SmsV2Runtime *rt = RT();
    if (host_native_edit_active() || host_edit_text()[0]) return host_edit_text();
    for (uint16 i = 0; i < rt->pending_reply_len; i++) { wchar c = rt->pending_reply[i]; if (c < 0x80) u[p++] = (char)c; else if (c < 0x800) { u[p++] = (char)(0xC0 | (c >> 6)); u[p++] = (char)(0x80 | (c & 63)); } else { u[p++] = (char)(0xE0 | (c >> 12)); u[p++] = (char)(0x80 | ((c >> 6) & 63)); u[p++] = (char)(0x80 | (c & 63)); } }
    u[p] = 0;
    return u;
}
static int pos_de(const char *key) { for (uint16 i = 0; i < RT()->list_count; i++) if (!strcmp(SMSV2_LT(RT(), i).key, key)) return i; return -1; }
static void abrir(const char *key) { int pos = pos_de(key); for (int g = 0; g < 100 && RT()->list_sel != pos; g++) { if (RT()->list_sel < pos) KD(DOWN); else KD(UP); } KD(WEB); }

/* El camino de una persona: abrir el SMS, Opciones, Activar dictado, Aceptar */
static void configurar(void) {
    abrir(ANA);
    CHECK(!sms_v2_voice_ready(), "sin configurar no se ofrece");
    KD(UP);
    CHECK(RT()->msg_focus >= 0, "foco en el SMS");
    KD(OK); shot("d1_opciones");
    CHECK(RT()->opt_src == OPT_SRC_THREAD_MSG_CFG, "ofrece Activar dictado");
    KD(WEB); shot("d2_confirmar");
    CHECK(RT()->dlg_kind == DLG_CONFIRM_VOICE_CFG, "pide confirmar");
    KD(WEB); shot("d3_listo");
    CHECK(host_top_win() == WIN_SMSV2_DIALOG && RT()->dlg_kind == DLG_TOAST, "avisa");
    KD(WEB);
    CHECK(sms_v2_voice_ready(), "quedo listo");
    CHECK(g_hd.activaciones == 0 && g_hd.bloques == 0, "configurar no toca red ni microfono");
    KD(CANCEL);
    if (host_top_win() == WIN_SMSV2_THREAD) KD(CANCEL);
    CHECK(host_top_win() == WIN_SMSV2_LIST, "de vuelta en la lista");
}
static void hablar(uint32 ms) { KD(WEB); CHECK(RT()->voice_state == VOICE_RECORDING, "grabando (estado %u error %u)", RT()->voice_state, RT()->voice_err); ir(ms); }
static int esperar(uint32 max) { for (uint32 t = 0; t < max && host_top_win() == WIN_SMSV2_VOICE && RT()->voice_state != VOICE_ERROR; t += 100) ir(100); return host_top_win() != WIN_SMSV2_VOICE; }
static void texto_bien(void) { CHECK(!strcmp(caja(), g_esperado), "texto: '%s' en vez de '%s'", caja(), g_esperado); }
static void limpio(void) {
    CHECK(!g_hd.sockets_abiertos && !g_hd.grabadores_abiertos && !g_hd.pdp_on && !g_hd.luz_fija, "queda algo abierto: sockets %d grabador %d datos %u luz %u", g_hd.sockets_abiertos, g_hd.grabadores_abiertos, g_hd.pdp_on, g_hd.luz_fija);
    CHECK(!RT()->voice_red, "memoria del dictado sin soltar");
    CHECK(!g_hd.faltas, "%d usos indebidos, el ultimo: %s", g_hd.faltas, g_hd.ultima);
}

static void p_normal(void) {
    configurar(); abrir(ANA); hablar(3000); shot("d4_grabando"); KD(WEB); shot("d5_enviando");
    CHECK(esperar(20000), "termino (error %u)", RT()->voice_err); texto_bien(); shot("d6_texto");
    CHECK(!strcmp(g_hd.apn, "internet.prueba"), "APN del perfil elegido: %s", g_hd.apn);
    CHECK(g_hd.conexiones == 1, "una sola conexion (%d)", g_hd.conexiones);
    limpio();
    KD(WEB); CHECK(host_sent_count() == 1, "enviado");
    hablar(2000); KD(WEB); CHECK(esperar(20000), "segundo dictado"); texto_bien();
}
static void p_largo(void) { /* dos minutos: corta solo y nada se pierde */
    configurar(); abrir(ANA); hablar(120500);
    CHECK(RT()->voice_state != VOICE_RECORDING, "a los 120 s corta");
    CHECK(esperar(30000), "termino (error %u)", RT()->voice_err);
    char todo[2000] = "";
    for (int g = 0; g < 9 && caja()[0]; g++) { if (*todo) strcat(todo, " "); strcat(todo, caja()); host_set_now(host_now() + 2); KD(WEB); }
    CHECK(!strcmp(todo, g_esperado), "llego entero: %u de %u letras", (unsigned)strlen(todo), (unsigned)strlen(g_esperado));
}
static void p_red_lenta(void) { g_hd.pdp_ms = 12000; g_hd.dns_falta = 2; g_hd.envio_max = 300; configurar(); abrir(ANA); hablar(3000); KD(WEB); ir(2500); CHECK(RT()->voice_progress != VOICE_PROGRESS_NO_NET, "no asusta enseguida"); CHECK(esperar(40000), "termino"); texto_bien(); }
static void p_en_el_acto(void) { g_hd.pdp_en_el_acto = 1; configurar(); abrir(ANA); hablar(2500); KD(WEB); CHECK(esperar(20000), "termino"); texto_bien(); }
static void p_otra_sim(void) {
    host_set_sims(1, 1); g_hd.pdp_res[0] = 6; g_hd.apn_vacio = 1;
    configurar(); abrir(ANA); hablar(3000); KD(WEB); CHECK(esperar(30000), "termino con la otra SIM"); texto_bien();
    CHECK(RT()->voice_sim == 1, "recuerda la SIM que anda");
    int a = g_hd.activaciones; KD(WEB); if (host_top_win() == WIN_SMSV2_DIALOG) KD(WEB); hablar(2000); KD(WEB); CHECK(esperar(20000), "otra vez"); CHECK(g_hd.activaciones == a + 1, "sin volver a probar la que no anda");
}
static void p_sim_con_un_rechazo(void) { /* un tropiezo no alcanza para gastar datos de la otra linea */
    host_set_sims(1, 1); g_hd.pdp_res[0] = 6; g_hd.pdp_en_el_acto = 1;
    configurar(); abrir(ANA); hablar(200); CHECK(g_hd.activaciones == 1, "un rechazo (%d)", g_hd.activaciones);
    g_hd.pdp_res[0] = 0; hablar(2500); KD(WEB); CHECK(esperar(20000), "termino"); texto_bien();
    CHECK(RT()->voice_sim == 0, "sigue en la misma SIM");
}
static void p_corte(void) { /* la red se cae mientras habla y otra vez mientras espera */
    configurar(); abrir(ANA); hablar(3000); host_dictado_cortar_datos(); ir(2500); KD(WEB); ir(300); host_dictado_cortar_datos();
    CHECK(esperar(40000), "se recupera solo (error %u)", RT()->voice_err); texto_bien();
}
static void p_sin_senal(void) { /* 100 s sin red con el audio guardado; vuelve y sale */
    configurar(); abrir(ANA); hablar(2000); g_hd.sin_red = 1; ir(2000); KD(WEB); ir(9000);
    CHECK(RT()->voice_state == VOICE_TRANSCRIBING && RT()->voice_progress == VOICE_PROGRESS_NO_NET, "avisa sin senal (%u)", RT()->voice_progress); shot("d7_sin_senal");
    ir(85000); CHECK(RT()->voice_state == VOICE_TRANSCRIBING, "sigue insistiendo"); g_hd.sin_red = 0;
    CHECK(esperar(40000), "sale cuando vuelve"); texto_bien();
}
static void p_error_y_reintento(void) {
    configurar(); g_hd.sin_red = 1; abrir(ANA); hablar(3000); KD(WEB); ir(590000);
    CHECK(RT()->voice_state == VOICE_TRANSCRIBING && RT()->voice_progress == VOICE_PROGRESS_NO_NET && !g_hd.luz_fija, "sigue esperando, con la pantalla libre de apagarse (%u/%u)", RT()->voice_state, RT()->voice_progress);
    ir(80000);
    CHECK(RT()->voice_state == VOICE_ERROR && RT()->voice_err == VOICE_ERR_NET, "al final avisa (%u/%u)", RT()->voice_state, RT()->voice_err); shot("d8_error");
    g_hd.sin_red = 0; ir(60000); KD(WEB); CHECK(esperar(40000), "Reintentar manda el mismo audio (error %u)", RT()->voice_err); texto_bien();
}
static void p_datos_apagados(void) {
    g_hd.pdp_res[0] = 1; g_hd.pdp_en_el_acto = 1; configurar(); abrir(ANA); hablar(2000); KD(WEB); ir(30000);
    CHECK(RT()->voice_progress == VOICE_PROGRESS_NO_NET, "sin senal"); CHECK(g_hd.activaciones < 20, "sin insistir de mas (%d)", g_hd.activaciones);
    g_hd.pdp_res[0] = 0; CHECK(esperar(40000), "sale al prender los datos"); texto_bien();
}
static void p_pdp_mudo(void) { g_hd.pdp_mudo = 1; configurar(); abrir(ANA); hablar(2000); KD(WEB); ir(43000); g_hd.pdp_mudo = 0; CHECK(esperar(60000), "vuelve a pedir datos si nadie contesta"); texto_bien(); }
static void p_cancelar(void) {
    configurar(); abrir(ANA);
    static const uint32 en[] = { 100, 700, 900, 1500, 3000 };
    for (int i = 0; i < 5; i++) { hablar(en[i]); KD(CANCEL); CHECK(host_top_win() == WIN_SMSV2_THREAD && !caja()[0], "cancelado"); limpio(); }
    hablar(1500); KD(WEB); ir(100); KD(CANCEL); limpio();
    ir(5000); CHECK(!caja()[0], "nada aparece despues");
}
static void p_llamada(void) { /* algo tapa la pantalla mientras se habla */
    configurar(); abrir(ANA); hablar(2500);
    sdk_MMK_SendMsg(WIN_SMSV2_VOICE, MSG_LOSE_FOCUS, NULL);
    CHECK(!g_hd.grabadores_abiertos, "suelta el microfono en el acto"); CHECK(esperar(20000), "y escribe lo que se dijo"); texto_bien();
}
static void p_microfono(void) {
    configurar(); abrir(ANA);
    g_hd.mic_ocupado = 1; KD(WEB); CHECK(RT()->voice_state == VOICE_ERROR && RT()->voice_err == VOICE_ERR_MIC, "ocupado"); KD(CANCEL); limpio(); g_hd.mic_ocupado = 0;
    g_hd.mic_sin_play = 1; KD(WEB); CHECK(RT()->voice_state == VOICE_ERROR && RT()->voice_err == VOICE_ERR_MIC, "no arranca"); KD(CANCEL); limpio(); g_hd.mic_sin_play = 0;
    g_hd.mic_mudo = 1; KD(WEB); ir(4000); CHECK(RT()->voice_state == VOICE_ERROR && RT()->voice_err == VOICE_ERR_MIC, "no entrega audio (%u/%u)", RT()->voice_state, RT()->voice_err); KD(CANCEL); limpio(); g_hd.mic_mudo = 0;
    hablar(2500); KD(WEB); CHECK(esperar(20000), "despues anda"); texto_bien();
}
static void p_memoria(void) {
    configurar(); abrir(ANA);
    uint32 base = host_stats()->heap_live;
    for (uint32 kb = 0; kb < 900; kb += 60) {
        host_heap_limit(base + kb * 1024u);
        KD(WEB);
        if (RT()->voice_state == VOICE_RECORDING) { CHECK(kb >= 400, "con %u KB no alcanza", kb); KD(CANCEL); }
        else { CHECK(RT()->voice_state == VOICE_ERROR && RT()->voice_err == VOICE_ERR_MEM, "avisa con %u KB (%u/%u)", kb, RT()->voice_state, RT()->voice_err); if (!kb) shot("d9_memoria"); KD(CANCEL); }
        CHECK(host_stats()->heap_live == base, "no queda memoria tomada (%u)", host_stats()->heap_live - base);
    }
    host_heap_limit(0); hablar(2500); KD(WEB); CHECK(esperar(20000), "despues anda"); texto_bien();
}
static void p_clave_mala(void) { configurar(); abrir(ANA); hablar(2000); KD(WEB); CHECK(!esperar(90000) && RT()->voice_err == VOICE_ERR_KEY, "avisa que la clave no sirve (%u)", RT()->voice_err); shot("d10_clave"); }
static void p_sin_voz(void) { g_hd.pcm_n = 0; configurar(); abrir(ANA); hablar(2500); KD(WEB); CHECK(!esperar(20000) && RT()->voice_err == VOICE_ERR_NO_SPEECH, "no se escucho (%u)", RT()->voice_err); }
/* El servidor tarda en resolver: antes congelaba las teclas 10 s y se perdia lo que se decia */
static void p_dns_lento(void) {
    g_hd.dns_falta = 70; configurar(); abrir(ANA); uint32 a = host_ms(); hablar(5000);
    CHECK(host_ms() - a < 5200, "las teclas no se traban"); CHECK(RT()->voice_state == VOICE_RECORDING && g_hd.luz_fija, "sigue grabando con la luz prendida");
    KD(WEB); VdClient *c = RT()->voice_red; CHECK(c->muestras == g_hd.bloques * 160u, "no se perdio voz: %u de %u", c->muestras, g_hd.bloques * 160u);
    CHECK(esperar(40000), "termino"); texto_bien();
}
/* El telefono se traba 1,8 s justo antes de "Listo": el final tambien va */
static void p_traba(void) {
    configurar(); abrir(ANA); hablar(2000); host_trabar(1800); KD(WEB);
    VdClient *c = RT()->voice_red; CHECK(c->muestras == g_hd.bloques * 160u, "se perdieron %d muestras del final", (int)(g_hd.bloques * 160u - c->muestras));
    CHECK(esperar(20000), "termino"); texto_bien();
}
/* Poca memoria y sin red: a los 12 s no entra mas. No puede seguir diciendo "Escuchando" */
static void p_lleno(void) {
    configurar(); abrir(ANA);
    host_heap_limit(host_stats()->heap_live + 560u * 1024u);
    g_hd.sin_red = 1; hablar(25000);
    CHECK(RT()->voice_state == VOICE_TRANSCRIBING && RT()->voice_cut_ds > 100 && !g_hd.grabadores_abiertos, "se corto a los %u y lo dice (estado %u)", RT()->voice_cut_ds, RT()->voice_state); shot("d12_cortado");
    ir(5000); shot("d12_cortado"); g_hd.sin_red = 0; CHECK(esperar(60000), "y escribe lo que entro"); texto_bien();
}
static void p_insistir(void) { /* "No se escucho tu voz" ya no tira el audio */
    static int16 suave[48000]; for (int i = 0; i < 48000; i++) suave[i] = (int16)((i * 7919) % 31 - 15);
    g_hd.pcm = suave; g_hd.pcm_n = 48000; configurar(); abrir(ANA); hablar(2500); KD(WEB);
    CHECK(!esperar(20000) && RT()->voice_err == VOICE_ERR_NO_SPEECH, "no se escucho (%u)", RT()->voice_err); shot("d13_insistir");
    uint32 b = g_hd.bloques; KD(OK); CHECK(esperar(20000) && g_hd.bloques == b, "Insistir transcribe lo grabado, sin hablar de nuevo"); texto_bien();
}
static void p_bloqueante(void) { g_hd.socket_bloqueante = 1; configurar(); abrir(ANA); hablar(2000); KD(WEB); ir(20000); CHECK(!g_hd.conexiones, "nunca llama a connect en un socket bloqueante"); KD(CANCEL); }
static void p_config_mala(void) {
    char t[200]; snprintf(t, sizeof(t), "%s", g_sms); t[12] = (t[12] == '9') ? '8' : '9';
    host_incoming("+5491155550001", t, 0); ir(100);
    abrir(ANA); KD(UP); KD(OK); CHECK(RT()->opt_src == OPT_SRC_THREAD_MSG_CFG, "parece de configuracion"); KD(WEB);
    CHECK(RT()->dlg_kind == DLG_TOAST, "avisa que esta mal"); shot("d11_sms_malo"); KD(WEB); CHECK(!sms_v2_voice_ready(), "no se activa");
    KD(CANCEL); if (host_top_win() == WIN_SMSV2_THREAD) KD(CANCEL);
    host_incoming("+5491155550001", g_sms, 0); ir(100); host_nv_falla = 1;
    abrir(ANA); KD(UP); KD(OK); KD(WEB); KD(WEB); CHECK(!sms_v2_voice_ready(), "si no se pudo guardar, no dice que si"); host_nv_falla = 0;
}
static void p_azar(void) { /* teclas y fallas al azar: que no quede nada abierto ni se use mal ninguna API */
    configurar(); abrir(ANA);
    for (int v = 0; v < 25; v++) {
        g_hd.pdp_ms = (uint32)(rand() % 3000); g_hd.pdp_res[0] = (uint8)(rand() % 4 ? 0 : 6); g_hd.pdp_en_el_acto = (uint8)(rand() % 2);
        g_hd.dns_falta = (uint8)(rand() % 3); g_hd.envio_max = (rand() % 2) ? (uint32)(rand() % 700 + 1) : 0; g_hd.mic_ocupado = !(rand() % 8); g_hd.mic_mudo = !(rand() % 8);
        if (host_top_win() == WIN_SMSV2_THREAD) { if (caja()[0]) { host_set_now(host_now() + 2); KD(WEB); } KD(WEB); }
        for (int k = 0; k < 8; k++) {
            ir((uint32)(rand() % 12) * 100u);
            switch (rand() % 9) {
                case 0: host_dictado_cortar_datos(); break;
                case 1: g_hd.sin_red ^= 1; break;
                case 2: case 3: case 4: if (host_top_win() == WIN_SMSV2_VOICE) KD(WEB); break;
                case 5: if (host_top_win() == WIN_SMSV2_VOICE) KD(OK); break;
                case 6: if (host_top_win() == WIN_SMSV2_VOICE) sdk_MMK_SendMsg(WIN_SMSV2_VOICE, MSG_LOSE_FOCUS, NULL); break;
                default: break;
            }
        }
        if (host_top_win() == WIN_SMSV2_VOICE) KD(CANCEL);
        g_hd.sin_red = 0;
        CHECK(host_top_win() == WIN_SMSV2_THREAD, "vuelta %d: quedo en %#x", v, host_top_win());
        limpio();
        if (g_bad) return;
    }
}

static void p_dos_servidores(void) {
    abrir(ANA); KD(UP); KD(OK);
    CHECK(RT()->opt_src == OPT_SRC_THREAD_MSG_CFG, "ofrece Activar dictado");
    KD(WEB);
    CHECK(RT()->dlg_kind == DLG_CONFIRM_VOICE_CFG, "pide confirmar");
    char txt[260]; int p = 0;
    for (int i = 0; i < 255 && RT()->dlg_text[i]; i++) {
        wchar c = RT()->dlg_text[i];
        txt[p++] = (c < 128) ? (char)c : '?';
    }
    txt[p] = '\0';
    CHECK(strstr(txt, "uno.ejemplo") && strstr(txt, "dos.ejemplo"), "muestra ambos servidores: '%s'", txt);
    KD(CANCEL);
    KD(CANCEL);
}

static const struct { const char *n; void (*f)(void); } k_p[] = {
    { "normal", p_normal }, { "largo", p_largo }, { "red_lenta", p_red_lenta }, { "en_el_acto", p_en_el_acto }, { "otra_sim", p_otra_sim }, { "sim_con_un_rechazo", p_sim_con_un_rechazo },
    { "corte", p_corte }, { "sin_senal", p_sin_senal }, { "error_y_reintento", p_error_y_reintento }, { "datos_apagados", p_datos_apagados },
    { "pdp_mudo", p_pdp_mudo }, { "cancelar", p_cancelar }, { "llamada", p_llamada }, { "microfono", p_microfono }, { "memoria", p_memoria },
    { "clave_mala", p_clave_mala }, { "sin_voz", p_sin_voz }, { "bloqueante", p_bloqueante }, { "dns_lento", p_dns_lento }, { "traba", p_traba }, { "lleno", p_lleno }, { "insistir", p_insistir }, { "config_mala", p_config_mala }, { "dos_servidores", p_dos_servidores }, { "azar", p_azar },
};

int main(int argc, char **argv) {
    if (argc < 6) return 2;
    g_sms = argv[2]; g_esperado = argv[4]; g_factor = atof(argv[5]);
    if (argc > 6) { g_out = argv[6]; mkdir(g_out, 0755); }
    if (getenv("SEMILLA")) srand((unsigned)atoi(getenv("SEMILLA")));
    FILE *f = fopen(argv[3], "rb"); if (!f) return 2;
    fseek(f, 0, SEEK_END); long z = ftell(f); fseek(f, 0, SEEK_SET);
    g_pcm = malloc((size_t)z + 2); g_pcm_n = (uint32)fread(g_pcm, 2, (size_t)z / 2, f); fclose(f);
    host_init(host_Tm2Second(0, 40, 18, 24, 12, 2026));
    host_dictado_reset(); g_hd.pcm = g_pcm; g_hd.pcm_n = g_pcm_n;
    host_set_native_edit(1);
    host_pb_add("Ana", ANA);
    HostSmsSpec a = { "+5491155550001", 1, 0, 0, host_Tm2Second(0, 0, 10, 24, 12, 2026), "Hola soy Ana" };
    host_db_add(&a);
    if (strcmp(argv[1], "config_mala")) { HostSmsSpec s = { "+5491155550001", 1, 0, 0, host_Tm2Second(0, 5, 10, 24, 12, 2026), g_sms }; host_db_add(&s); }
    sms_v2_cold_boot_init();
    sms_v2_open_list();
    host_pump();
    int hay = 0;
    for (unsigned i = 0; i < sizeof(k_p) / sizeof(k_p[0]); i++) if (!strcmp(argv[1], k_p[i].n)) { hay = 1; k_p[i].f(); }
    if (!hay) return 2;
    host_close_all();
    ir(300);
    limpio();
    CHECK(host_stats()->heap_bad_free == 0, "SCI_FREE invalido");
    CHECK(host_stats()->heap_live <= sizeof(SmsV2Runtime) + sizeof(SmsV2Store) + SMSV2_THREADS_BYTES + 256u, "fuga de memoria (%u vivos)", host_stats()->heap_live);
    CHECK(host_statusbar_violations() == 0, "barra de estado escrita");
    CHECK(host_stats()->calls_unsimulated == 0, "API Stock inesperada");
    printf("%s: %s\n", argv[1], g_bad ? "FALLA" : "OK");
    return g_bad ? 1 : 0;
}
