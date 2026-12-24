#include "sms_v2.h"

/* =========================================================================
 * Dictado por voz (WIN_SMSV2_VOICE): UI + maquina de estados + backends.
 * Ver include/sms_v2_voice.h para el porque de la arquitectura.
 * Cero .data / .bss: todo el estado vive en SmsV2Runtime (heap).
 * ========================================================================= */

/* ---------------- Backend NONE (ROM real por defecto) ---------------- */
static uint8 none_available(void) { return 0u; }
static uint8 none_start(void) { return 0u; }
static uint8 none_level(void) { return 0u; }
static uint8 none_stop(void) { return 0u; }
static uint8 none_poll(wchar *out, uint16 cap, uint16 *len_out) {
    (void)out; (void)cap;
    if (len_out) *len_out = 0u;
    return 2u;
}
static void none_cancel(void) { }

static const SmsV2VoiceBackend g_voice_none __attribute__((unused)) = {
    "ninguno", none_available, none_start, none_level, none_stop, none_poll, none_cancel
};

#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_SIMULATED
/* ---------------- Backend SIMULADO (solo simulador host) ----------------
 * Imita la latencia de un puente BT/servidor para probar toda la UI. */
static uint8 sim_available(void) { return 1u; }
static uint8 sim_start(void) { return 1u; }
static uint8 sim_level(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    return rt ? (uint8)((rt->voice_elapsed_ds * 5u + 3u) % 8u) : 0u;
}
static uint8 sim_stop(void) { return 1u; }
static uint8 sim_poll(wchar *out, uint16 cap, uint16 *len_out) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || rt->voice_elapsed_ds < 8u) return 0u; /* ~0.8 s "transcribiendo" */
    static const char txt[] = "Hola, ya estoy saliendo para alla. Llego en 20 minutos.";
    uint16 n = 0u;
    while (txt[n] && n + 1u < cap) { out[n] = (wchar)(uint8)txt[n]; n++; }
    out[n] = 0u;
    if (len_out) *len_out = n;
    return 1u;
}
static void sim_cancel(void) { }
static const SmsV2VoiceBackend g_voice_sim = {
    "simulado", sim_available, sim_start, sim_level, sim_stop, sim_poll, sim_cancel
};
#endif

const SmsV2VoiceBackend *sms_v2_voice_backend(void) {
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_SIMULATED
    return &g_voice_sim;
#else
    return &g_voice_none;
#endif
}

/* ---------------- Dibujo ---------------- */
static void draw_mic(const GUI_LCD_DEV_INFO *dev, int16 cx, int16 cy, uint8 active) {
    Color565 body = active ? S30_ERR_565 : S30_SEC_565;
    Color565 line = active ? S30_WHITE_565 : S30_SEP_565;
    sms_v2_draw_round_rect(dev, (int16)(cx - 11), (int16)(cy - 26), (int16)(cx + 11), (int16)(cy + 6), body, body);
    sms_v2_draw_rect(dev, (int16)(cx - 17), (int16)(cy - 6), (int16)(cx - 15), (int16)(cy + 8), line);
    sms_v2_draw_rect(dev, (int16)(cx + 15), (int16)(cy - 6), (int16)(cx + 17), (int16)(cy + 8), line);
    sms_v2_draw_rect(dev, (int16)(cx - 15), (int16)(cy + 8), (int16)(cx + 15), (int16)(cy + 10), line);
    sms_v2_draw_rect(dev, (int16)(cx - 1), (int16)(cy + 10), (int16)(cx + 1), (int16)(cy + 19), line);
    sms_v2_draw_rect(dev, (int16)(cx - 9), (int16)(cy + 19), (int16)(cx + 9), (int16)(cy + 21), line);
}

static void draw_voice_screen(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);

    static const wchar w_title[] = { 'D','i','c','t','a','r',' ','p','o','r',' ','v','o','z',0 };
    sms_v2_draw_header(&dev, w_title, 14u, 0, (rt->voice_state == VOICE_RECORDING) ? "REC" : PNULL,
                       (rt->voice_state == VOICE_RECORDING) ? 1u : 0u);
    sms_v2_draw_rect(&dev, 0, UI_BODY_Y0, LCD_W - 1, UI_BODY_Y1, S30_BG_565);

    uint8 rec = (rt->voice_state == VOICE_RECORDING) ? 1u : 0u;
    if (rec) {
        sms_v2_draw_round_rect(&dev, 84, 66, 156, 138, S30_SURFACE_565, S30_ERR_565);
    } else if (rt->voice_state == VOICE_READY || rt->voice_state == VOICE_DONE) {
        sms_v2_draw_round_rect(&dev, 84, 66, 156, 138, S30_SURFACE_565, S30_ACCENT_565);
    }
    draw_mic(&dev, 120, 104, (uint8)(rec || rt->voice_state == VOICE_READY));

    const char *l1 = "";
    const char *l2 = "";
    const wchar *lsk = PNULL, *csk = PNULL, *rsk = PNULL;
    static const wchar w_hablar[] = { 'H','a','b','l','a','r',0 };
    static const wchar w_listo[]  = { 'L','i','s','t','o',0 };
    static const wchar w_insert[] = { 'I','n','s','e','r','t','a','r',0 };
    static const wchar w_repet[]  = { 'R','e','p','e','t','i','r',0 };
    static const wchar w_cancel[] = { 'C','a','n','c','e','l','a','r',0 };
    static const wchar w_ok[]     = { 'O','K',0 };
    static const wchar w_back[]   = { 'A','t','r',0x00E1,'s',0 };
    static const wchar w_retry[]  = { 'R','e','i','n','t','e','n','t','a','r',0 };
    char tb[24];

    switch ((SmsV2VoiceState)rt->voice_state) {
        case VOICE_UNAVAILABLE:
            l1 = "Para dictar hace falta el puente";
            l2 = "Bluetooth o el servidor de voz.";
            sms_v2_draw_ascii(&dev, 8, 200, 231, 216, "Todavia no esta activado en", f.sub, S30_SEC_888, ALIGN_HMIDDLE);
            sms_v2_draw_ascii(&dev, 8, 218, 231, 234, "esta ROM. Escribi con el teclado.", f.sub, S30_SEC_888, ALIGN_HMIDDLE);
            csk = w_ok; rsk = w_back;
            break;
        case VOICE_READY:
            l1 = "Pulsa OK y habla claro";
            l2 = "Hasta 30 segundos";
            csk = w_hablar; rsk = w_cancel;
            break;
        case VOICE_RECORDING: {
            uint16 s = (uint16)(rt->voice_elapsed_ds / 10u);
            sdk_sprintf(tb, "Escuchando  %u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
            l1 = tb;
            l2 = "OK cuando termines";
            /* vumetro de 8 barras */
            for (uint8 b = 0u; b < 8u; b++) {
                int16 bx = (int16)(72 + b * 12);
                int16 bh = (int16)(4 + b * 3);
                Color565 c = (b < rt->voice_level) ? S30_ACCENT_565 : S30_CARD_565;
                sms_v2_draw_rect(&dev, bx, (int16)(196 - bh), (int16)(bx + 7), 196, c);
            }
            csk = w_listo; rsk = w_cancel;
            break;
        }
        case VOICE_TRANSCRIBING: {
            uint8 dots = (uint8)((rt->voice_elapsed_ds / 3u) % 4u);
            sdk_sprintf(tb, "Escribiendo%s", (dots == 0u) ? "" : (dots == 1u) ? "." : (dots == 2u) ? ".." : "...");
            l1 = tb;
            l2 = "Un momento";
            rsk = w_cancel;
            break;
        }
        case VOICE_DONE: {
            l1 = "Listo. OK lo inserta:";
            sms_v2_draw_round_rect(&dev, 8, 188, 231, 286, S30_CARD_565, S30_ACCENT_565);
            uint16 ls[5], ll[5];
            uint16 n = sms_v2_wstr_wrap(rt->voice_text, rt->voice_text_len, f.sub, 210, ls, ll, 5u);
            for (uint16 i = 0u; i < n; i++) {
                sms_v2_draw_text(&dev, 14, (int16)(192 + i * 18), 226, (int16)(209 + i * 18),
                                 &rt->voice_text[ls[i]], ll[i], f.sub, S30_WHITE_888, ALIGN_LEFT);
            }
            lsk = w_repet; csk = w_insert; rsk = w_cancel;
            break;
        }
        case VOICE_ERROR:
            l1 = "No se pudo transcribir";
            l2 = "Revisa el puente y reintenta";
            csk = w_retry; rsk = w_back;
            break;
        default:
            break;
    }
    sms_v2_draw_ascii(&dev, 8, 148, 231, 166, l1, f.body, S30_WHITE_888, ALIGN_HMIDDLE);
    if (l2[0]) sms_v2_draw_ascii(&dev, 8, 168, 231, 184, l2, f.sub, S30_SEC_888, ALIGN_HMIDDLE);
    sms_v2_draw_softkeys(&dev, lsk, csk, rsk);
    sms_v2_flush_lcd();
}

/* ---------------- Logica ---------------- */
static void voice_start_recording(uint32 win_id) {
    SmsV2Runtime *rt = sms_v2_rt();
    const SmsV2VoiceBackend *be = sms_v2_voice_backend();
    if (!rt) return;
    rt->voice_elapsed_ds = 0u;
    rt->voice_level = 0u;
    rt->voice_text_len = 0u;
    if (!be->available() || !be->start()) {
        rt->voice_state = be->available() ? VOICE_ERROR : VOICE_UNAVAILABLE;
        return;
    }
    rt->voice_state = VOICE_RECORDING;
    if (!rt->voice_timer_id) {
        rt->voice_timer_id = msdk_mmk_start_win_timer(MMI_WIN_ID(win_id), 100u, 1u, __FILE__, __LINE__);
    }
}

static void voice_stop_timer(SmsV2Runtime *rt) {
    if (rt && rt->voice_timer_id) {
        msdk_mmk_stop_timer(rt->voice_timer_id);
        rt->voice_timer_id = 0u;
    }
}

static void voice_finish_recording(SmsV2Runtime *rt) {
    const SmsV2VoiceBackend *be = sms_v2_voice_backend();
    if (be->stop_and_transcribe()) {
        rt->voice_state = VOICE_TRANSCRIBING;
        rt->voice_elapsed_ds = 0u;
    } else {
        rt->voice_state = VOICE_ERROR;
    }
}

static uint32 voice_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;
    const SmsV2VoiceBackend *be = sms_v2_voice_backend();

    switch (msg_id) {
        case MSG_OPEN_WINDOW:
            rt->voice_state = be->available() ? VOICE_READY : VOICE_UNAVAILABLE;
            rt->voice_timer_id = 0u;
            draw_voice_screen();
            return 1u;

        case MSG_FULL_PAINT:
        case MSG_GET_FOCUS:
            draw_voice_screen();
            return 1u;

        case MSG_TIMER:
            if (param && *(const uint8 *)param == rt->voice_timer_id) {
                if (rt->voice_elapsed_ds < 0xFFF0u) rt->voice_elapsed_ds++;
                if (rt->voice_state == VOICE_RECORDING) {
                    rt->voice_level = be->level();
                    if (rt->voice_elapsed_ds >= SMSV2_VOICE_MAX_DS) voice_finish_recording(rt);
                } else if (rt->voice_state == VOICE_TRANSCRIBING) {
                    uint16 n = 0u;
                    uint8 r = be->poll_result(rt->voice_text, SMSV2_VOICE_TEXT_MAX, &n);
                    if (r == 1u) { rt->voice_text_len = n; rt->voice_state = VOICE_DONE; voice_stop_timer(rt); }
                    else if (r == 2u || rt->voice_elapsed_ds > 150u) { rt->voice_state = VOICE_ERROR; voice_stop_timer(rt); }
                } else {
                    voice_stop_timer(rt);
                }
                draw_voice_screen();
                return 1u;
            }
            break;

        case MSG_KEYDOWN_WEB:
        case MSG_KEYDOWN_OK:
        case MSG_NOTIFY_MIDSK:
        case MSG_NOTIFY_OK:
            if (rt->voice_state == VOICE_READY || rt->voice_state == VOICE_ERROR) {
                voice_start_recording(win_id);
            } else if (rt->voice_state == VOICE_RECORDING) {
                voice_finish_recording(rt);
            } else if (rt->voice_state == VOICE_DONE) {
                uint32 target = rt->voice_target ? WIN_SMSV2_COMPOSE : WIN_SMSV2_THREAD;
                voice_stop_timer(rt);
                msdk_mmk_close_win(MMI_WIN_ID(win_id));
                if (msdk_mmk_is_open_win(MMI_WIN_ID(target))) {
                    msdk_mmk_post_win_msg(MMI_WIN_ID(target), MSG_SMSV2_VOICE_TEXT,
                                          (const void *)(uint32)rt->voice_text_len, 0u);
                }
                return 1u;
            } else if (rt->voice_state == VOICE_UNAVAILABLE) {
                msdk_mmk_close_win(MMI_WIN_ID(win_id));
                return 1u;
            }
            draw_voice_screen();
            return 1u;

        case MSG_KEYDOWN_LEFT:
            if (rt->voice_state == VOICE_DONE) { /* LSK/izquierda: repetir */
                rt->voice_state = VOICE_READY;
                draw_voice_screen();
            }
            return 1u;

        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
        case MSG_KEYDOWN_RED:
            if (rt->voice_state == VOICE_RECORDING || rt->voice_state == VOICE_TRANSCRIBING) be->cancel();
            voice_stop_timer(rt);
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;

        case MSG_CLOSE_WINDOW:
            if (rt->voice_state == VOICE_RECORDING || rt->voice_state == VOICE_TRANSCRIBING) be->cancel();
            voice_stop_timer(rt);
            rt->voice_state = VOICE_IDLE;
            return 1u;

        default:
            break;
    }
    return 0u;
}

void sms_v2_open_voice(uint8 target_compose) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    rt->voice_target = target_compose ? 1u : 0u;
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_VOICE)) return;
    static const uint32 voice_win_tab[] = {
        WIN_TAG_FUNC, (uint32)voice_win_proc,
        WIN_TAG_ID,   WIN_SMSV2_VOICE,
        WIN_TAG_END
    };
    (void)msdk_mmk_create_win(voice_win_tab, 0u);
}
