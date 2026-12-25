#include "sms_v2.h"

/* =========================================================================
 * Dictado por voz (WIN_SMSV2_VOICE): UI + maquina de estados + backends.
 * Ver include/sms_v2_voice.h. Cero .data / .bss: el estado vive en SmsV2Runtime.
 *
 * Uso: tecla central con la caja vacia ("Dictar"), mantener '#', u Opciones.
 * Graba al instante; al terminar el texto va directo a la caja de escritura.
 * ========================================================================= */

/* ---------------- Backend NONE (ROM real por defecto) ---------------- */
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_NONE
static uint8 none_u8(void) { return 0u; }
static void  none_void(void) { }
static uint8 none_poll(const wchar **txt, uint16 *len) {
    *txt = PNULL; *len = 0u;
    return VOICE_POLL_ERROR;
}
static const SmsV2VoiceBackend g_voice_none = {
    "ninguno", none_u8, none_u8, none_void, none_u8, none_u8, none_u8, none_poll, none_u8, none_u8, none_u8, none_void
};
#endif

#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_SIMULATED
/* ---------------- Backend SIMULADO (solo simulador host) ----------------
 * El guion (texto, demora, errores) lo pone la prueba desde host_sdk.c. */
#include "host_sdk.h"
static const SmsV2VoiceBackend g_voice_sim = {
    "simulado", host_voice_available, host_voice_start, host_voice_tick, host_voice_status, host_voice_level, host_voice_stop,
    host_voice_poll, host_voice_progress, host_voice_last_error, host_voice_retry, host_voice_cancel
};
#endif

const SmsV2VoiceBackend *sms_v2_voice_backend(void) {
#if SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_SIMULATED
    return &g_voice_sim;
#elif SMSV2_VOICE_BACKEND == SMSV2_VOICE_BACKEND_RED
    return sms_v2_voice_backend_red();
#else
    return &g_voice_none;
#endif
}

uint8 sms_v2_voice_ready(void) {
    return sms_v2_voice_backend()->available() ? 1u : 0u;
}

/* ---------------- Texto dictado: lo que no entra en un SMS espera ----------------
 * voice_text[voice_text_off..voice_text_len) es lo que falta insertar en la
 * conversacion voice_rest_key. Se carga solo despues de enviar lo anterior. */
static uint8 key_eq(const char *a, const char *b) {
    while (*a && *b) { if (*a++ != *b++) return 0u; }
    return (*a == *b) ? 1u : 0u;
}

uint8 sms_v2_voice_rest_pending(const SmsV2Runtime *rt, const char *key) {
    return (rt && key && key[0] && rt->voice_text_off < rt->voice_text_len && key_eq(rt->voice_rest_key, key)) ? 1u : 0u;
}

uint16 sms_v2_voice_rest_len(const SmsV2Runtime *rt, const char *key) {
    return sms_v2_voice_rest_pending(rt, key) ? (uint16)(rt->voice_text_len - rt->voice_text_off) : 0u;
}

void sms_v2_voice_rest_move(SmsV2Runtime *rt, const char *from, const char *to) {
    if (!sms_v2_voice_rest_pending(rt, from)) return;
    uint32 i = 0u;
    while (to && to[i] && i + 1u < SMSV2_KEY_MAX) { rt->voice_rest_key[i] = to[i]; i++; }
    rt->voice_rest_key[i] = '\0';
    if (!to) { rt->voice_text_off = 0u; rt->voice_text_len = 0u; }
}

/* Texto nuevo del backend: se suma a lo que ya esperaba en esta misma conversacion */
static void voice_store_text(SmsV2Runtime *rt, const char *key, const wchar *in, uint16 n) {
    uint16 o = 0u;
    if (sms_v2_voice_rest_pending(rt, key)) {
        while (rt->voice_text_off < rt->voice_text_len) rt->voice_text[o++] = rt->voice_text[rt->voice_text_off++];
    }
    if (o > 0u && o + 1u < SMSV2_VOICE_TEXT_MAX) rt->voice_text[o++] = ' ';
    for (uint16 i = 0u; i < n && o + 1u < SMSV2_VOICE_TEXT_MAX; i++) {
        wchar c = in[i];
        rt->voice_text[o++] = (c < 0x20u && c != '\n') ? (wchar)' ' : c;
        if (o + 1u >= SMSV2_VOICE_TEXT_MAX && i + 1u < n) { /* no entra mas: que se vea, no cortar en silencio */
            for (uint16 k = 1u; k <= 3u; k++) rt->voice_text[o - k] = '.';
        }
    }
    rt->voice_text[o] = 0u;
    rt->voice_text_len = o;
    rt->voice_text_off = 0u;
    uint32 k = 0u;
    while (key[k] && k + 1u < SMSV2_KEY_MAX) { rt->voice_rest_key[k] = key[k]; k++; }
    rt->voice_rest_key[k] = '\0';
}

/* Agrega a dst lo que entra del texto en espera. Devuelve el nuevo largo de dst. */
uint16 sms_v2_voice_take(SmsV2Runtime *rt, wchar *dst, uint16 dst_len, const char *key) {
    if (!sms_v2_voice_rest_pending(rt, key)) return dst_len;
    while (rt->voice_text_off < rt->voice_text_len && rt->voice_text[rt->voice_text_off] == ' ') rt->voice_text_off++;
    uint16 left = (uint16)(rt->voice_text_len - rt->voice_text_off);
    if (left == 0u) return dst_len;
    uint8 space = (dst_len > 0u && dst[dst_len - 1u] != ' ' && dst[dst_len - 1u] != '\n') ? 1u : 0u;
    uint16 took = sms_v2_append_text(dst, dst_len, SMSV2_MAX_MSG_CHARS, &rt->voice_text[rt->voice_text_off], left, 1u);
    if (took == 0u) return dst_len;
    rt->voice_text_off = (uint16)(rt->voice_text_off + took);
    return (uint16)(dst_len + space + took);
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
    if (sms_v2_is_covered(WIN_SMSV2_VOICE)) return;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);
    uint8 rec = (rt->voice_state == VOICE_RECORDING) ? 1u : 0u;

    static const wchar w_title[] = { 'D','i','c','t','a','r',' ','p','o','r',' ','v','o','z',0 };
    sms_v2_draw_header(&dev, w_title, 14u, 0, rec ? "REC" : PNULL, rec);
    sms_v2_draw_rect(&dev, 0, UI_BODY_Y0, LCD_W - 1, UI_BODY_Y1, S30_BG_565);

    if (rec) {
        sms_v2_draw_round_rect(&dev, 84, 66, 156, 138, S30_SURFACE_565, S30_ERR_565);
    } else if (rt->voice_state == VOICE_TRANSCRIBING) {
        sms_v2_draw_round_rect(&dev, 84, 66, 156, 138, S30_SURFACE_565, S30_ACCENT_565);
    }
    draw_mic(&dev, 120, 104, rec);

    const char *l1 = "";
    const char *l2 = "";
    const char *l3 = "";
    const char *l4 = "";
    const wchar *lsk = PNULL, *csk = PNULL, *rsk = PNULL;
    static const wchar w_listo[]  = { 'L','i','s','t','o',0 };
    static const wchar w_cancel[] = { 'C','a','n','c','e','l','a','r',0 };
    static const wchar w_ok[]     = { 'O','K',0 };
    static const wchar w_back[]   = { 'A','t','r',0x00E1,'s',0 };
    static const wchar w_retry[]  = { 'R','e','i','n','t','e','n','t','a','r',0 };
    static const wchar w_again[]  = { 'R','e','p','e','t','i','r',0 };
    static const wchar w_force[]  = { 'I','n','s','i','s','t','i','r',0 };
    char tb[24], tc[48];

    switch ((SmsV2VoiceState)rt->voice_state) {
        case VOICE_UNAVAILABLE:
            l1 = "El dictado no est\xC3\xA1" " activo";
            l2 = "Falta configurar el servidor.";
            l3 = "Mientras tanto, us\xC3\xA1" " el teclado.";
            csk = w_ok; rsk = w_back;
            break;
        case VOICE_RECORDING: {
            uint16 s = (uint16)(rt->voice_elapsed_ds / 10u);
            sdk_sprintf(tb, "Escuchando  %u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
            l1 = tb;
            /* vumetro de 8 barras */
            for (uint8 b = 0u; b < 8u; b++) {
                int16 bx = (int16)(74 + b * 12);
                int16 bh = (int16)(4 + b * 3);
                Color565 c = (b < rt->voice_level) ? S30_ACCENT_565 : S30_CARD_565;
                sms_v2_draw_rect(&dev, bx, (int16)(200 - bh), (int16)(bx + 7), 200, c);
            }
            if (rt->voice_elapsed_ds + 100u >= SMSV2_VOICE_MAX_DS) l3 = "Quedan menos de 10 segundos";
            else l3 = "Habl\xC3\xA1" " normal, cerca del tel\xC3\xA9" "fono";
            l4 = "Tecla central cuando termines";
            csk = w_listo; rsk = w_cancel;
            break;
        }
        case VOICE_TRANSCRIBING: {
            uint8 dots = (uint8)((rt->voice_elapsed_ds / 4u) % 4u);
            const char *ds = (dots == 0u) ? "" : (dots == 1u) ? "." : (dots == 2u) ? ".." : "...";
            if (rt->voice_progress == VOICE_PROGRESS_NO_NET) {
                sdk_sprintf(tb, "Sin se\xC3\xB1" "al%s", ds);
                l2 = "Tu audio est\xC3\xA1" " guardado.";
                l3 = "Se env\xC3\xAD" "a solo cuando vuelva.";
            } else if (rt->voice_progress >= VOICE_PROGRESS_SERVER) {
                sdk_sprintf(tb, "Escribiendo%s", ds);
                l2 = "Un momento";
            } else {
                sdk_sprintf(tb, "Enviando  %u%%", (unsigned)rt->voice_progress);
                l2 = "Un momento";
                nokia_draw_progress(&dev, 40, 196, 199, 204, rt->voice_progress, 100u, S30_NOKIA_BLUE_565);
            }
            l1 = tb;
            if (rt->voice_cut_ds) {
                uint16 s = (uint16)(rt->voice_cut_ds / 10u);
                sdk_sprintf(tc, "Se grab\xC3\xB3" " hasta %u:%02u: no entra m\xC3\xA1" "s", (unsigned)(s / 60u), (unsigned)(s % 60u));
                l4 = tc;
            }
            rsk = w_cancel;
            break;
        }
        case VOICE_ERROR:
            if (rt->voice_err == VOICE_ERR_NO_SPEECH) {
                l1 = "No se escuch\xC3\xB3" " tu voz";
                l2 = "Prob\xC3\xA1" " m\xC3\xA1" "s cerca del micr\xC3\xB3" "fono";
                l3 = "Si hablaste, toc\xC3\xA1" " Insistir.";
                lsk = w_force; csk = w_again;
            } else if (rt->voice_err == VOICE_ERR_LOST) {
                l1 = "Se perdi\xC3\xB3" " parte del audio";
                l2 = "Hay que decirlo de nuevo";
                csk = w_again;
            } else if (rt->voice_err == VOICE_ERR_MIC) {
                l1 = "El micr\xC3\xB3" "fono est\xC3\xA1" " ocupado";
                l2 = "Cerr\xC3\xA1" " la llamada o la grabaci\xC3\xB3" "n";
                csk = w_again;
            } else if (rt->voice_err == VOICE_ERR_KEY) {
                l1 = "El servidor no te reconoce";
                l2 = "Ped\xC3\xAD" " otro SMS de configuraci\xC3\xB3" "n";
                l3 = "y activ\xC3\xA1" " el dictado de nuevo.";
                lsk = w_again; csk = w_retry;
            } else if (rt->voice_err == VOICE_ERR_MEM) {
                l1 = "No hay memoria libre";
                l2 = "Apag\xC3\xA1" " y prend\xC3\xA9" " el tel\xC3\xA9" "fono";
                csk = w_again;
            } else {
                l1 = (rt->voice_err == VOICE_ERR_NET) ? "No hay conexi\xC3\xB3" "n" : "No se pudo transcribir";
                l2 = "Tu audio est\xC3\xA1" " guardado.";
                l3 = "Reintentar no pide hablar de nuevo.";
                lsk = w_again; csk = w_retry;
            }
            rsk = w_back;
            break;
        default:
            break;
    }
    sms_v2_draw_ascii(&dev, 4, 148, 235, 166, l1, f.body, S30_WHITE_888, ALIGN_HMIDDLE);
    if (l2[0]) sms_v2_draw_ascii(&dev, 4, 170, 235, 187, l2, f.sub, S30_SEC_888, ALIGN_HMIDDLE);
    if (l3[0]) sms_v2_draw_ascii(&dev, 4, 214, 235, 231, l3, f.sub, S30_SEC_888, ALIGN_HMIDDLE);
    if (l4[0]) sms_v2_draw_ascii(&dev, 4, 234, 235, 251, l4, f.sub, S30_SEC_888, ALIGN_HMIDDLE);
    sms_v2_draw_softkeys(&dev, lsk, csk, rsk);
    sms_v2_flush_lcd();
}

/* ---------------- Logica ---------------- */
static void voice_ensure_timer(SmsV2Runtime *rt, uint32 win_id) {
    if (!rt->voice_timer_id) {
        rt->voice_timer_id = msdk_mmk_start_win_timer(MMI_WIN_ID(win_id), 100u, 1u, __FILE__, __LINE__);
    }
}

static void voice_stop_timer(SmsV2Runtime *rt) {
    if (rt->voice_timer_id) {
        msdk_mmk_stop_timer(rt->voice_timer_id);
        rt->voice_timer_id = 0u;
    }
}

static void voice_fail(SmsV2Runtime *rt, uint8 err) {
    rt->voice_state = VOICE_ERROR;
    rt->voice_err = err ? err : (uint8)VOICE_ERR_SERVER;
    voice_stop_timer(rt);
}

static void voice_begin_wait(SmsV2Runtime *rt, uint32 win_id) {
    rt->voice_state = VOICE_TRANSCRIBING;
    rt->voice_elapsed_ds = 0u;
    rt->voice_idle_ds = 0u;
    rt->voice_progress = 0u;
    voice_ensure_timer(rt, win_id);
}

static void voice_start_recording(SmsV2Runtime *rt, uint32 win_id) {
    const SmsV2VoiceBackend *be = sms_v2_voice_backend();
    rt->voice_elapsed_ds = 0u;
    rt->voice_level = 0u;
    rt->voice_retries = 0u;
    rt->voice_wait_ds = 0u;
    rt->voice_cut_ds = 0u;
    rt->voice_err = VOICE_ERR_NONE;
    if (!be->available()) { rt->voice_state = VOICE_UNAVAILABLE; return; }
    if (!be->start()) { voice_fail(rt, be->last_error() ? be->last_error() : (uint8)VOICE_ERR_MIC); return; }
    rt->voice_state = VOICE_RECORDING;
    voice_ensure_timer(rt, win_id);
}

static void voice_finish_recording(SmsV2Runtime *rt, uint32 win_id) {
    const SmsV2VoiceBackend *be = sms_v2_voice_backend();
    if (be->stop()) voice_begin_wait(rt, win_id);
    else voice_fail(rt, be->last_error());
}

/* Reenvia el audio ya grabado. Devuelve 0 si no queda audio. */
static uint8 voice_resend(SmsV2Runtime *rt, uint32 win_id) {
    if (!sms_v2_voice_backend()->retry()) return 0u;
    voice_begin_wait(rt, win_id);
    return 1u;
}

static void voice_deliver(SmsV2Runtime *rt, uint32 win_id, const wchar *txt, uint16 n) {
    uint32 target = rt->voice_target ? WIN_SMSV2_COMPOSE : WIN_SMSV2_THREAD;
    voice_store_text(rt, rt->voice_target ? SMSV2_VOICE_KEY_COMPOSE : rt->cur_key, txt, n);
    sms_v2_voice_backend()->cancel(); /* ya esta copiado: soltar el audio y el texto */
    rt->voice_state = VOICE_IDLE;
    voice_stop_timer(rt);
    msdk_mmk_close_win(MMI_WIN_ID(win_id));
    if (msdk_mmk_is_open_win(MMI_WIN_ID(target))) {
        msdk_mmk_send_win_msg(MMI_WIN_ID(target), MSG_SMSV2_VOICE_TEXT, (const void *)(uint32)n);
    }
}

/* Devuelve 1 si la ventana se cerro (texto entregado) */
static uint8 voice_on_tick(SmsV2Runtime *rt, uint32 win_id) {
    const SmsV2VoiceBackend *be = sms_v2_voice_backend();
    if (rt->voice_elapsed_ds < 0xFFF0u) rt->voice_elapsed_ds++;
    be->tick();
    if (rt->voice_state == VOICE_RECORDING) {
        rt->voice_level = be->level();
        if (!(be->status() & VOICE_ST_GRABA)) {
            /* Se cerro solo (memoria llena sin señal, falla del microfono): no seguir diciendo "Escuchando" */
            rt->voice_cut_ds = rt->voice_elapsed_ds;
            voice_finish_recording(rt, win_id);
        } else if (rt->voice_elapsed_ds >= SMSV2_VOICE_MAX_DS) voice_finish_recording(rt, win_id);
        return 0u;
    }
    if (rt->voice_state != VOICE_TRANSCRIBING) {
        voice_stop_timer(rt);
        return 0u;
    }
    uint16 n = 0u;
    const wchar *txt = PNULL;
    uint8 res = be->poll(&txt, &n);
    if (res == VOICE_POLL_DONE) {
        if (n > 0u && txt) { voice_deliver(rt, win_id, txt, n); return 1u; }
        voice_fail(rt, VOICE_ERR_NO_SPEECH);
        return 0u;
    }
    uint8 pr = be->progress(), avanza = (uint8)(be->status() & VOICE_ST_AVANZA);
    if (rt->voice_wait_ds < 0xFFF0u) rt->voice_wait_ds++;
    /* Sin señal no es "sin avance": el audio esta guardado y sale cuando vuelva, como dice la pantalla.
     * Un servidor lento que sigue contestando tampoco. */
    if (pr != rt->voice_progress || avanza) rt->voice_idle_ds = 0u;
    else if (rt->voice_idle_ds < 0xFFF0u && pr != VOICE_PROGRESS_NO_NET) rt->voice_idle_ds++;
    rt->voice_progress = pr;
    uint8 err = VOICE_ERR_NONE;
    if (res == VOICE_POLL_ERROR) err = be->last_error() ? be->last_error() : (uint8)VOICE_ERR_SERVER;
    else if (rt->voice_idle_ds >= SMSV2_VOICE_IDLE_DS) err = VOICE_ERR_SERVER;
    else if (rt->voice_wait_ds >= SMSV2_VOICE_NET_DS && pr == VOICE_PROGRESS_NO_NET) {
        voice_fail(rt, VOICE_ERR_NET); /* 10 minutos: preguntar en vez de gastar bateria */
        return 0u;
    }
    if (err == VOICE_ERR_NONE) return 0u;
    if (err == VOICE_ERR_NET && rt->voice_wait_ds < SMSV2_VOICE_NET_DS) {
        if (voice_resend(rt, win_id)) { rt->voice_progress = VOICE_PROGRESS_NO_NET; return 0u; }
    } else if (err == VOICE_ERR_SERVER && rt->voice_retries < SMSV2_VOICE_AUTO_RETRY) {
        rt->voice_retries++;
        if (voice_resend(rt, win_id)) return 0u; /* mismo audio, sin molestar */
    }
    voice_fail(rt, err);
    return 0u;
}

static uint32 voice_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;

    switch (msg_id) {
        case MSG_OPEN_WINDOW:
            rt->voice_timer_id = 0u;
            voice_start_recording(rt, win_id);
            draw_voice_screen();
            return 1u;

        case MSG_FULL_PAINT:
        case MSG_GET_FOCUS:
            draw_voice_screen();
            return 1u;

        case MSG_TIMER:
            if (param && rt->voice_timer_id && *(const uint8 *)param == rt->voice_timer_id) {
                uint8 st = rt->voice_state;
                if (voice_on_tick(rt, win_id)) return 1u; /* texto entregado, ventana cerrada */
                if (st != rt->voice_state || (rt->voice_elapsed_ds & 1u) == 0u) draw_voice_screen(); /* 5 cuadros/s */
                return 1u;
            }
            break;

        case MSG_KEYDOWN_WEB:   /* tecla central */
        case MSG_NOTIFY_MIDSK:
            if (rt->voice_state == VOICE_RECORDING) {
                if (rt->voice_elapsed_ds < 5u) return 1u; /* rebote de la tecla que abrio la pantalla */
                voice_finish_recording(rt, win_id);
            } else if (rt->voice_state == VOICE_ERROR) {
                rt->voice_retries = 0u;
                rt->voice_wait_ds = 0u;
                if (rt->voice_err == VOICE_ERR_NO_SPEECH || rt->voice_err == VOICE_ERR_MIC ||
                    rt->voice_err == VOICE_ERR_LOST || rt->voice_err == VOICE_ERR_MEM ||
                    !voice_resend(rt, win_id)) {
                    voice_start_recording(rt, win_id);
                }
            } else if (rt->voice_state == VOICE_UNAVAILABLE) {
                msdk_mmk_close_win(MMI_WIN_ID(win_id));
                return 1u;
            }
            draw_voice_screen();
            return 1u;

        case MSG_KEYDOWN_OK:    /* tecla izquierda: "Repetir" = grabar de nuevo */
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
            if (rt->voice_state == VOICE_ERROR) {
                /* "No se escucho tu voz": la izquierda insiste con lo grabado; si no hay nada, graba */
                rt->voice_wait_ds = 0u;
                if (rt->voice_err != VOICE_ERR_NO_SPEECH || !voice_resend(rt, win_id)) {
                    sms_v2_voice_backend()->cancel();
                    voice_start_recording(rt, win_id);
                }
                draw_voice_screen();
            }
            return 1u;

        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
        case MSG_KEYDOWN_RED:
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;

        case MSG_LOSE_FOCUS:
            /* Entro una llamada, una alarma o un aviso: soltar el microfono ya y escribir lo que se dijo */
            if (rt->voice_state == VOICE_RECORDING) voice_finish_recording(rt, win_id);
            break;

        case MSG_CLOSE_WINDOW:
            if (rt->voice_state == VOICE_RECORDING || rt->voice_state == VOICE_TRANSCRIBING ||
                rt->voice_state == VOICE_ERROR) {
                sms_v2_voice_backend()->cancel();
            }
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
    if (!rt || msdk_mmk_is_open_win(WIN_ID_SMSV2_VOICE)) return;
    rt->voice_target = target_compose ? 1u : 0u;
    static const uint32 voice_win_tab[] = {
        WIN_TAG_FUNC, (uint32)voice_win_proc,
        WIN_TAG_ID,   WIN_SMSV2_VOICE,
        WIN_TAG_END
    };
    (void)msdk_mmk_create_win(voice_win_tab, 0u);
}
