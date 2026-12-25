#include "sms_v2.h"

/* =========================================================================
 * Pantalla 3 (New Message + Phonebook Picker), Context Options Menu,
 * Pantalla 4 (Settings + Per-SIM), and Modal Dialogs (Dual SIM / Confirm /
 * Retry Other SIM / Memory Status / Message Details / Class 0 Flash SMS)
 * ========================================================================= */

static uint8 str_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (*a == *b) ? 1u : 0u;
}

static void sync_compose_body_from_ctrl(SmsV2Runtime *rt);
static void save_compose_draft(SmsV2Runtime *rt);

#define SMSV2_OPT_MAX 12u

static void draw_menu_rows(const GUI_LCD_DEV_INFO *dev, const char * const *labels, uint16 count,
                           int16 sel, int16 y0, int16 row_h, const SmsV2FontSizes *f) {
    int16 max_rows = (int16)((UI_BODY_Y1 - y0 + 1) / row_h);
    int16 scroll = 0;
    if (sel >= max_rows) scroll = (int16)(sel - max_rows + 1);
    if (count <= (uint16)max_rows) scroll = 0;
    int16 y = y0;
    for (uint16 i = (uint16)scroll; i < count && y + row_h <= UI_BODY_Y1 + 1; i++) {
        NokiaListItem item;
        sdk_SCI_MEMCLR(&item, sizeof(item));
        item.title_ascii  = labels[i];
        item.focused      = (sel == (int16)i) ? 1u : 0u;
        item.right_margin = 6u;
        nokia_draw_list_item(dev, y, row_h, &item, f);
        y += row_h;
    }
    nokia_draw_scrollbar(dev, y0, UI_BODY_Y1, scroll, max_rows, count);
}

static void get_quick_templates(const char * const **items_out, uint16 *cnt_out) {
    static const char * const templates[] = {
        "Ll\xC3\xA1" "mame cuando puedas.",
        "Estoy ocupado, te escribo luego.",
        "Llego en 10 minutos.",
        "\xC2\xBF" "D\xC3\xB3" "nde est\xC3\xA1" "s?",
        "Ok, perfecto.",
        "\xC2\xA1" "Muchas gracias!",
        "\xC2\xBF" "Todo bien?",
        "Voy en camino."
    };
    *items_out = templates;
    *cnt_out = 8u;
}

static void get_emoticons_list(const char * const **labels_out, const char * const **tokens_out, uint16 *cnt_out) {
    static const char * const labels[] = {
        ":)  Sonrisa",
        ":D  Alegre",
        ";)  Gui\xC3\xB1" "o",
        ":(  Triste",
        ":P  Broma",
        ":O  Sorpresa",
        ":|  Serio",
        "<3  Coraz\xC3\xB3" "n"
    };
    static const char * const tokens[] = {
        ":) ", ":D ", ";) ", ":( ", ":P ", ":O ", ":| ", "<3 "
    };
    if (labels_out) *labels_out = labels;
    if (tokens_out) *tokens_out = tokens;
    *cnt_out = 8u;
}

static void insert_ascii_phrase(SmsV2Runtime *rt, SmsV2OptSrc ret_src, const char *ascii, uint8 add_leading_space) {
    if (!rt || !ascii || !ascii[0]) return;
    wchar pbuf[64];
    uint16 plen = sms_v2_ascii_to_wstr(ascii, pbuf, 64u);
    if (plen == 0u) return;

    if (ret_src == OPT_SRC_THREAD_INPUT) {
        wchar *dst = rt->pending_reply;
        uint16 cur_len = rt->pending_reply_len;
        if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
            MMI_STRING_T str = { PNULL, 0u, 0u };
            msdk_edit_get_string(rt->edit_ctrl_handle, &str);
            if (str.wstr_ptr && str.wstr_len > 0u) {
                uint16 cp = (str.wstr_len < SMSV2_MAX_MSG_CHARS) ? str.wstr_len : (uint16)(SMSV2_MAX_MSG_CHARS - 1u);
                sdk_SCI_MEMCPY(dst, str.wstr_ptr, (uint32)cp * sizeof(wchar));
                cur_len = cp;
            } else {
                cur_len = 0u;
            }
        }
        if (add_leading_space && cur_len > 0u && dst[cur_len - 1u] != ' ' && dst[cur_len - 1u] != '\n' && cur_len + 1u < SMSV2_MAX_MSG_CHARS) {
            dst[cur_len++] = ' ';
        }
        for (uint16 i = 0u; i < plen && cur_len + 1u < SMSV2_MAX_MSG_CHARS; i++) {
            dst[cur_len++] = pbuf[i];
        }
        dst[cur_len] = 0u;
        rt->pending_reply_len = cur_len;
        if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
            msdk_edit_set_string(rt->edit_ctrl_handle, dst, cur_len);
            sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
        }
        rt->msg_focus = -1;
        msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_FULL_PAINT, PNULL, 0u);
    } else if (ret_src == OPT_SRC_COMPOSE) {
        sync_compose_body_from_ctrl(rt);
        uint16 cur_len = rt->cmp_body_len;
        if (add_leading_space && cur_len > 0u && rt->cmp_body[cur_len - 1u] != ' ' && rt->cmp_body[cur_len - 1u] != '\n' && cur_len + 1u < SMSV2_MAX_MSG_CHARS) {
            rt->cmp_body[cur_len++] = ' ';
        }
        for (uint16 i = 0u; i < plen && cur_len + 1u < SMSV2_MAX_MSG_CHARS; i++) {
            rt->cmp_body[cur_len++] = pbuf[i];
        }
        rt->cmp_body[cur_len] = 0u;
        rt->cmp_body_len = cur_len;
        rt->cmp_focus_field = 1u;
        if (mmi_ctrl_is_valid(rt->cmp_edit_handle)) {
            msdk_edit_set_string(rt->cmp_edit_handle, rt->cmp_body, cur_len);
            sms_v2_set_edit_active(rt->cmp_edit_handle, 1u);
        }
        msdk_mmk_post_win_msg(WIN_ID_SMSV2_COMPOSE, MSG_FULL_PAINT, PNULL, 0u);
    } else {
        sms_v2_open_compose("", pbuf, plen);
    }
}

/* =========================================================================
 * Options Menu (WIN_SMSV2_OPTIONS)
 * ========================================================================= */
static void get_options_list(SmsV2OptSrc src, const char * const **items_out, uint16 *cnt_out) {
    static const char * const list_opts[] = {
        "Nuevo mensaje",
        "Marcar le\xC3\xAD" "do / no le\xC3\xAD" "do",
        "Eliminar conversaci\xC3\xB3" "n",
        "Eliminar varias",
        "Buscar mensajes",
        "Plantillas r\xC3\xA1" "pidas",
        "Mensajes de la SIM",
        "Buz\xC3\xB3" "n de voz",
        "Difusi\xC3\xB3" "n celular",
        "Estado de memoria",
        "Ajustes de mensajes",
        "Vista cl\xC3\xA1" "sica (Carpetas)"
    };
    static const char * const thr_in_opts[] = {
        "Enviar mensaje",
        "Dictar por voz",
        "Insertar plantilla",
        "Insertar emoticono",
        "Insertar contacto",
        "Cambiar modo (#)",
        "Llamar contacto",
        "Marcar como no le\xC3\xAD" "do",
        "Ajustes de mensajes",
        "Eliminar conversaci\xC3\xB3" "n"
    };
    static const char * const thr_msg_opts[] = {
        "Reenviar",
        ("Reintentar env\xC3\xAD" "o"),
        "Llamar contacto",
        "Copiar a respuesta",
        "Detalles del mensaje",
        "Eliminar mensaje"
    };
    static const char * const thr_msg_ok_opts[] = {
        "Reenviar",
        "Llamar contacto",
        "Copiar a respuesta",
        "Detalles del mensaje",
        "Eliminar mensaje"
    };
    static const char * const thr_msg_cfg_opts[] = {
        "Activar dictado",
        "Reenviar",
        "Llamar contacto",
        "Copiar a respuesta",
        "Detalles del mensaje",
        "Eliminar mensaje"
    };
    static const char * const cmp_opts[] = {
        "Enviar ahora",
        "Dictar por voz",
        "Elegir de agenda",
        "Insertar contacto",
        "Guardar contacto",
        "Insertar plantilla",
        "Insertar emoticono",
        "Guardar borrador",
        "Descartar borrador"
    };

    if (src == OPT_SRC_THREAD_INPUT) { *items_out = thr_in_opts; *cnt_out = 10u; }
    else if (src == OPT_SRC_THREAD_MSG) { *items_out = thr_msg_opts; *cnt_out = 6u; }
    else if (src == OPT_SRC_THREAD_MSG_OK) { *items_out = thr_msg_ok_opts; *cnt_out = 5u; }
    else if (src == OPT_SRC_THREAD_MSG_CFG) { *items_out = thr_msg_cfg_opts; *cnt_out = 6u; }
    else if (src == OPT_SRC_COMPOSE) { *items_out = cmp_opts; *cnt_out = 9u; }
    else if (src == OPT_SRC_TEMPLATES) { get_quick_templates(items_out, cnt_out); }
    else if (src == OPT_SRC_EMOJIS) { get_emoticons_list(items_out, PNULL, cnt_out); }
    else { *items_out = list_opts; *cnt_out = 12u; }
}

/* Conversacion sobre la que se abrio el menu (por clave: la lista pudo reordenarse), o -1 */
static int16 opt_list_pos(const SmsV2Runtime *rt) {
    if (!rt->opt_key[0]) return -1;
    for (uint16 i = 0u; i < rt->list_count; i++) {
        if (str_eq(SMSV2_LT(rt, i).key, rt->opt_key)) return (int16)i;
    }
    return -1;
}

/* "Activar dictado": muestra a que servidor va a ir la voz y pide confirmar */
static const wchar w_dictado[] = { 'D','i','c','t','a','d','o',0 };
static void voice_cfg_toast(uint8 ok) {
    static const wchar b_ok[]  = { 'L','i','s','t','o','.',' ','C','o','n',' ','l','a',' ','c','a','j','a',' ','v','a','c',0x00ED,'a',',',' ','l','a',' ',
                                   't','e','c','l','a',' ','c','e','n','t','r','a','l',' ','d','i','c','t','a','.',0 };
    static const wchar b_mal[] = { 'E','s','e',' ','S','M','S',' ','e','s','t',0x00E1,' ','i','n','c','o','m','p','l','e','t','o',' ','o',' ',
                                   'c','a','m','b','i','a','d','o','.',' ','P','e','d',0x00ED,' ','o','t','r','o','.',0 };
    sms_v2_open_dialog(DLG_TOAST, w_dictado, ok ? b_ok : b_mal, 0u, 0u);
}
static void ask_voice_cfg(SmsV2Runtime *rt) {
    static const wchar q[] = { 0x00BF,'M','a','n','d','a','r',' ','t','u',' ','v','o','z',' ','a',' ',0 };
    if (rt->msg_focus < 0 || rt->msg_focus >= (int16)rt->msg_count) return;
    const SmsV2Msg *m = &rt->msgs[rt->msg_focus];
    wchar *b = rt->scratch_w2;
    uint16 n = 0u;
    while (q[n]) { b[n] = q[n]; n++; }
    if (!sms_v2_voice_cfg_apply(m->body, m->body_len, &b[n], 110u, 0u)) { voice_cfg_toast(0u); return; }
    while (b[n]) n++;
    static const wchar f[] = { ' ','p','a','r','a',' ','e','s','c','r','i','b','i','r','l','a','?',0 };
    for (uint16 i = 0u; f[i]; i++) b[n++] = f[i];
    b[n] = 0u;
    sms_v2_open_dialog(DLG_CONFIRM_VOICE_CFG, w_dictado, b, (uint16)rt->msg_focus, 0u);
}

/* "¿Borrar toda la conversación con X?": el nombre a la vista evita borrar otra por error */
static void ask_delete_thread(uint16 pos, const wchar *name, uint8 name_len, const char *num, uint8 is_draft) {
    SmsV2Runtime *rt = sms_v2_rt();
    static const wchar dt[] = { 'E','l','i','m','i','n','a','r',0 };
    wchar *w = rt->scratch_w2;
    if (!is_draft && !num[0]) num = "Desconocido";
    uint16 n = nokia_utf8_to_wstr(is_draft ? "\xC2\xBF" "Borrar este borrador"
                                           : "\xC2\xBF" "Borrar toda la conversaci\xC3\xB3" "n con ", w, 48u);
    if (is_draft) { num = ""; name_len = 0u; }
    if (name_len > 0u) {
        for (uint8 i = 0u; i < name_len; i++) w[n++] = name[i];
    } else {
        for (uint32 i = 0u; num[i] && i < SMSV2_NUM_MAX; i++) w[n++] = (wchar)(uint8)num[i];
    }
    w[n++] = '?';
    w[n] = 0u;
    sms_v2_open_dialog(DLG_CONFIRM_DEL_THREAD, dt, w, pos, 0u);
}

/* Con "+ Nuevo mensaje" elegido no hay conversacion: decirlo (antes la opcion no hacia nada) */
static void toast_pick_thread(void) {
    static const wchar t[] = { 'M','e','n','s','a','j','e','s',0 };
    static const wchar b[] = { 'P','r','i','m','e','r','o',' ','e','l','e','g',0x00ED,' ','u','n','a',' ','c','o','n','v','e','r','s','a','c','i',0x00F3,'n',' ','d','e',' ','l','a',' ','l','i','s','t','a','.',0 };
    sms_v2_open_dialog(DLG_TOAST, t, b, 0u, 0u);
}

static void toast_too_long(void) {
    static const wchar t[] = { 'M','e','n','s','a','j','e',' ','l','a','r','g','o',0 };
    static const wchar b[] = { 'N','o',' ','e','n','t','r','a',' ','e','n','t','e','r','o','.',' ','E','l',' ','m',0x00E1,'x','i','m','o',' ','p','a','r','a',' ','e','n','v','i','a','r',' ','e','s',' ','3','1','9',' ','l','e','t','r','a','s','.',0 };
    sms_v2_open_dialog(DLG_TOAST, t, b, 0u, 0u);
}

/* Por que no salio: SUBE, bancos y demas remitentes con nombre no tienen numero al que responder */
void sms_v2_toast_send_failed(const char *num) {
    static const wchar t[] = { 'E','n','v','i','a','r',0 };
    if (!num || !num[0] || sms_v2_is_alnum_sender(num)) {
        static const wchar n[] = { 'N','o',' ','s','e',' ','p','u','e','d','e',' ','r','e','s','p','o','n','d','e','r',':',' ','e','s','t','e',' ','r','e','m','i','t','e','n','t','e',' ','n','o',' ','t','i','e','n','e',' ','n',0x00FA,'m','e','r','o','.',0 };
        sms_v2_open_dialog(DLG_TOAST, t, n, 0u, 0u);
        return;
    }
    static const wchar b[] = { 'N','o',' ','s','e',' ','p','u','d','o',' ','e','n','v','i','a','r','.',' ','R','e','v','i','s',0x00E1,' ','l','a',' ','S','I','M','.',0 };
    sms_v2_open_dialog(DLG_TOAST, t, b, 0u, 0u);
}

static uint32 options_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    (void)param;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;
    const char * const *items = PNULL;
    uint16 cnt = 0u;
    get_options_list(rt->opt_src, &items, &cnt);

    switch (msg_id) {
        case MSG_OPEN_WINDOW:
        case MSG_FULL_PAINT:
        case MSG_GET_FOCUS: {
            if (sms_v2_is_covered(win_id)) return 1u;
            const GUI_LCD_DEV_INFO dev = { 0u, 0u };
            SmsV2FontSizes f;
            sms_v2_get_fonts(&f);
            sms_v2_draw_rect(&dev, 0, UI_BODY_Y0, LCD_W - 1, UI_BODY_Y1, S30_BG_565);
            static const wchar w_opt[] = { 'O','p','c','i','o','n','e','s',0 };
            static const wchar w_tpl[] = { 'P','l','a','n','t','i','l','l','a','s',0 };
            static const wchar w_emo[] = { 'E','m','o','t','i','c','o','n','o','s',0 };
            static const wchar w_sel[] = { 'E','l','e','g','i','r',0 };
            static const wchar w_bk[]  = { 'A','t','r',0x00E1,'s',0 };
            const wchar *hdr_w = (rt->opt_src == OPT_SRC_TEMPLATES) ? w_tpl :
                                 (rt->opt_src == OPT_SRC_EMOJIS)    ? w_emo : w_opt;
            sms_v2_draw_header(&dev, hdr_w, (rt->opt_src == OPT_SRC_TEMPLATES || rt->opt_src == OPT_SRC_EMOJIS) ? 10u : 8u, 0, PNULL, 0u);

            const char *disp_items[SMSV2_OPT_MAX];
            for (uint16 k = 0u; k < cnt && k < SMSV2_OPT_MAX; k++) disp_items[k] = items[k];
            if (rt->opt_src == OPT_SRC_LIST && rt->opt_key[0]) {
                disp_items[1] = rt->opt_unread ? "Marcar como le\xC3\xAD" "do" : "Marcar como no le\xC3\xAD" "do";
            }
            draw_menu_rows(&dev, disp_items, cnt, rt->opt_sel, UI_BODY_Y0, 31, &f);
            sms_v2_draw_softkeys(&dev, PNULL, w_sel, w_bk);
            sms_v2_flush_lcd();
            return 1u;
        }
        case MSG_KEYDOWN_UP:
        case MSG_KEYREPEAT_UP:
            rt->opt_sel = (rt->opt_sel <= 0) ? (int16)(cnt - 1u) : (int16)(rt->opt_sel - 1);
            msdk_mmk_send_win_msg(MMI_WIN_ID(win_id), MSG_FULL_PAINT, PNULL);
            return 1u;
        case MSG_KEYDOWN_DOWN:
        case MSG_KEYREPEAT_DOWN:
            rt->opt_sel = (rt->opt_sel + 1 >= (int16)cnt) ? 0 : (int16)(rt->opt_sel + 1);
            msdk_mmk_send_win_msg(MMI_WIN_ID(win_id), MSG_FULL_PAINT, PNULL);
            return 1u;
        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;
        case MSG_KEYDOWN_OK:
        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
        case MSG_NOTIFY_MIDSK: {
            int16 sel = rt->opt_sel;
            SmsV2OptSrc src = rt->opt_src;
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            if (src == OPT_SRC_THREAD_MSG_CFG) {
                if (sel == 0) { ask_voice_cfg(rt); return 1u; }
                src = OPT_SRC_THREAD_MSG_OK;
                sel--;
            }
            if (src == OPT_SRC_THREAD_MSG_OK) { /* mismo menu, sin "Reintentar" */
                src = OPT_SRC_THREAD_MSG;
                if (sel >= 1) sel++;
            }

            if (src == OPT_SRC_LIST) {
                int16 pos = opt_list_pos(rt);
                switch (sel) {
                    case 0: sms_v2_open_compose("", PNULL, 0u); break;
                    case 1:
                        if (pos >= 0) {
                            /* Lo que decia el renglon, aunque haya entrado un SMS con el menu abierto */
                            if (rt->opt_unread) { sms_v2_read_all(rt->opt_key); sms_v2_open_busy(); }
                            else sms_v2_mark_thread_unread(rt->opt_key);
                            msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_REFRESH, PNULL, 0u);
                        } else toast_pick_thread();
                        break;
                    case 2:
                        if (pos >= 0) {
                            SmsV2ThreadSummary *t = &SMSV2_LT(rt, pos);
                            sms_v2_thread_resolve(t);
                            ask_delete_thread((uint16)pos, t->name, t->name_len, t->raw_num, t->is_orphan_draft);
                        } else toast_pick_thread();
                        break;
                    case 3:
                        if (rt->list_count == 0u) break;
                        rt->multi_del_mode = 1u;
                        if (rt->list_sel < 0) rt->list_sel = 0;
                        for (uint16 i = 0u; i < rt->list_count; i++) SMSV2_LT(rt, i).selected = 0u;
                        msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_FULL_PAINT, PNULL, 0u);
                        break;
                    case 4:
                        rt->search_mode = (uint8)(!rt->search_mode);
                        rt->search_len  = 0u;
                        rt->search_query[0] = 0u;
                        rt->list_scroll = 0;
                        rt->search_pending = 0u;
                        rt->search_123 = 0u;
                        msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_REFRESH, PNULL, 0u);
                        break;
                    case 5:
                        rt->opt_return_src = OPT_SRC_LIST;
                        sms_v2_open_options(OPT_SRC_TEMPLATES);
                        break;
                    case 6: sdk_EnterSimMsgWin(); break;
                    case 7: sdk_EnterVoicemailWin(); break;
                    case 8: sdk_EnterCellBcastWin(); break;
                    case 9: {
                        static const wchar mt[] = { 'M','e','m','o','r','i','a',' ','S','M','S',0 };
                        sms_v2_open_dialog(DLG_MEM_STATUS, mt, PNULL, 0u, 0u);
                        break;
                    }
                    case 10: sms_v2_open_settings(0u); break;
                    case 11:
                        rt->allow_classic_once = 1u;
                        sdk_EnterClassicSms(0u);
                        break;
                    default: break;
                }
            } else if (src == OPT_SRC_THREAD_INPUT) {
                if (sel == 1) { sms_v2_open_voice(0u); return 1u; } /* Dictar por voz */
                if (sel > 1) sel--;
                switch (sel) {
                    case 0: msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_KEYDOWN_WEB, PNULL, 0u); break;
                    case 1:
                        rt->opt_return_src = OPT_SRC_THREAD_INPUT;
                        sms_v2_open_options(OPT_SRC_TEMPLATES);
                        break;
                    case 2:
                        rt->opt_return_src = OPT_SRC_THREAD_INPUT;
                        sms_v2_open_options(OPT_SRC_EMOJIS);
                        break;
                    case 3:
                        rt->pb_pick_mode = 2u;
                        sdk_OpenPBPicker(0u, 2u, 1u, 1u, WIN_SMSV2_THREAD, sms_v2_pb_callback);
                        break;
                    case 4: msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_KEYDOWN_HASH, PNULL, 0u); break; /* sin KEYLONG */
                    case 5: msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_KEYDOWN_GREEN, PNULL, 0u); break;
                    case 6:
                        msdk_mmk_close_win(WIN_ID_SMSV2_THREAD);
                        sms_v2_mark_thread_unread(rt->cur_key); /* al final: abierto, un refresco lo volveria a leer */
                        if (msdk_mmk_is_open_win(WIN_ID_SMSV2_LIST)) {
                            msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_REFRESH, PNULL, 0u);
                        }
                        break;
                    case 7: sms_v2_open_settings(0u); break;
                    case 8: {
                        ask_delete_thread(0xFFFFu, rt->cur_name, rt->cur_name_len, rt->cur_raw_num, 0u);
                        break;
                    }
                    default: break;
                }
            } else if (src == OPT_SRC_THREAD_MSG && rt->msg_focus >= 0 && rt->msg_focus < (int16)rt->msg_count) {
                const SmsV2Msg *m = &rt->msgs[rt->msg_focus];
                switch (sel) {
                    case 0: /* Reenviar */
                        sms_v2_open_compose("", m->body, m->body_len);
                        break;
                    case 1: { /* Reintentar */
                        if (m->body_len >= SMSV2_MAX_MSG_CHARS) { toast_too_long(); break; }
                        uint8 sim = m->dual_sys & 1u;
                        if (!sdk_IsSimOk(sim)) sim ^= 1u; /* esa SIM ya no esta: usar la otra */
                        if (m->node_ptr) sms_v2_retry_of(m->record_id, m->node_ptr->time);
                        if (m->raw_num[0] && sms_v2_dispatch_send(sim, m->raw_num, m->body, m->body_len)) {
                            rt->msg_focus = -1;
                            msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_REFRESH, PNULL, 0u);
                        } else {
                            sms_v2_toast_send_failed(m->raw_num);
                        }
                        break;
                    }
                    case 2:
                        msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_KEYDOWN_GREEN, PNULL, 0u);
                        break;
                    case 3: /* Copy to reply */
                        if (m->body_len > 0u) {
                            /* Se agrega a lo que ya estaba escrito (antes lo pisaba) */
                            uint16 cur = rt->pending_reply_len;
                            if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
                                cur = nokia_edit_get_text(rt->edit_ctrl_handle, rt->pending_reply, SMSV2_MAX_MSG_CHARS);
                            }
                            uint8 sp = sms_v2_needs_space(rt->pending_reply, cur, m->body, m->body_len);
                            uint16 took = sms_v2_append_text(rt->pending_reply, cur, SMSV2_MAX_MSG_CHARS, m->body, m->body_len, 1u);
                            uint8 cut = (took < m->body_len) ? 1u : 0u;
                            if (took > 0u) cur = (uint16)(cur + sp + took);
                            rt->pending_reply[cur] = 0u;
                            rt->pending_reply_len = cur;
                            if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
                                msdk_edit_set_string(rt->edit_ctrl_handle, rt->pending_reply, cur);
                            }
                            rt->msg_focus = -1;
                            sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
                            msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_FULL_PAINT, PNULL, 0u);
                            if (cut) toast_too_long();
                        }
                        break;
                    case 4: {
                        static const wchar dt[] = { 'D','e','t','a','l','l','e','s',0 };
                        sms_v2_open_dialog(DLG_MSG_DETAILS, dt, PNULL, (uint16)rt->msg_focus, 0u);
                        break;
                    }
                    case 5: {
                        static const wchar dt[] = { 'E','l','i','m','i','n','a','r',0 };
                        static const wchar db[] = { 0x00BF,'B','o','r','r','a','r',' ','e','s','t','e',' ','m','e','n','s','a','j','e','?',0 };
                        sms_v2_open_dialog(DLG_CONFIRM_DEL_MSG, dt, db, (uint16)rt->msg_focus, 0u);
                        break;
                    }
                    default: break;
                }
            } else if (src == OPT_SRC_COMPOSE) {
                if (sel == 1) { sms_v2_open_voice(1u); return 1u; } /* Dictar por voz */
                if (sel > 1) sel--;
                switch (sel) {
                    case 0: msdk_mmk_post_win_msg(WIN_ID_SMSV2_COMPOSE, MSG_KEYDOWN_WEB, PNULL, 0u); break;
                    case 1:
                        rt->pb_pick_mode = 0u;
                        sdk_OpenPBPicker(0u, 2u, 1u, 1u, WIN_SMSV2_COMPOSE, sms_v2_pb_callback);
                        break;
                    case 2:
                        rt->pb_pick_mode = 1u;
                        sdk_OpenPBPicker(0u, 2u, 1u, 1u, WIN_SMSV2_COMPOSE, sms_v2_pb_callback);
                        break;
                    case 3:
                        if (rt->cmp_to_num[0] && !sms_v2_is_alnum_sender(rt->cmp_to_num)) {
                            MMISMS_STATE_T dummy;
                            sdk_SCI_MEMCLR(&dummy, sizeof(dummy));
                            sdk_MMISMS_SaveNumToPB(&dummy, rt->cmp_to_num);
                        } else {
                            static const wchar dt[] = { 'A','g','e','n','d','a',0 };
                            static const wchar db[] = { 'N',0x00FA,'m','e','r','o',' ','n','o',' ','v',0x00E1,'l','i','d','o',0 };
                            sms_v2_open_dialog(DLG_TOAST, dt, db, 0u, 0u);
                        }
                        break;
                    case 4:
                        rt->opt_return_src = OPT_SRC_COMPOSE;
                        sms_v2_open_options(OPT_SRC_TEMPLATES);
                        break;
                    case 5:
                        rt->opt_return_src = OPT_SRC_COMPOSE;
                        sms_v2_open_options(OPT_SRC_EMOJIS);
                        break;
                    case 6:
                        save_compose_draft(rt);
                        rt->cmp_sent_or_discarded = 1u;
                        msdk_mmk_close_win(WIN_ID_SMSV2_COMPOSE);
                        break;
                    case 7:
                        /* Descarta lo que se esta escribiendo; un borrador previo de ese contacto no se toca */
                        if (rt->cmp_orphan_key[0]) sms_v2_clear_draft(rt->cmp_orphan_key);
                        sms_v2_voice_rest_move(rt, SMSV2_VOICE_KEY_COMPOSE, PNULL);
                        rt->cmp_body_len = 0u;
                        rt->cmp_sent_or_discarded = 1u;
                        msdk_mmk_close_win(WIN_ID_SMSV2_COMPOSE);
                        break;
                    default: break;
                }
            } else if (src == OPT_SRC_TEMPLATES) {
                const char * const *tpls = PNULL;
                uint16 tcnt = 0u;
                get_quick_templates(&tpls, &tcnt);
                if (sel >= 0 && (uint16)sel < tcnt) {
                    insert_ascii_phrase(rt, rt->opt_return_src, tpls[sel], 1u);
                }
            } else if (src == OPT_SRC_EMOJIS) {
                const char * const *toks = PNULL;
                uint16 ecnt = 0u;
                get_emoticons_list(PNULL, &toks, &ecnt);
                if (sel >= 0 && (uint16)sel < ecnt) {
                    insert_ascii_phrase(rt, rt->opt_return_src, toks[sel], 0u);
                }
            }
            return 1u;
        }
        default: break;
    }
    return 0u;
}

void sms_v2_open_options(SmsV2OptSrc src) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    /* "Reintentar" solo si ese mensaje fallo: antes se ofrecia tambien en los recibidos y le
     * mandaba al contacto su propio mensaje. */
    if (src == OPT_SRC_THREAD_MSG && !(rt->msg_focus >= 0 && rt->msg_focus < (int16)rt->msg_count &&
                                       rt->msgs[rt->msg_focus].status == 3u)) {
        src = OPT_SRC_THREAD_MSG_OK;
        if (rt->msg_focus >= 0 && rt->msg_focus < (int16)rt->msg_count &&
            sms_v2_voice_cfg_is(rt->msgs[rt->msg_focus].body, rt->msgs[rt->msg_focus].body_len)) {
            src = OPT_SRC_THREAD_MSG_CFG;
        }
    }
    rt->opt_src = src;
    rt->opt_sel = 0;
    if (src == OPT_SRC_LIST) {
        const char *k = (rt->list_sel >= 0 && rt->list_sel < (int16)rt->list_count) ? SMSV2_LT(rt, rt->list_sel).key : "";
        uint32 i = 0u;
        while (k[i] && i + 1u < SMSV2_KEY_MAX) { rt->opt_key[i] = k[i]; i++; }
        rt->opt_key[i] = '\0';
        rt->opt_unread = (k[0] && SMSV2_LT(rt, rt->list_sel).unread_cnt > 0u) ? 1u : 0u;
    }
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_OPTIONS)) msdk_mmk_close_win(WIN_ID_SMSV2_OPTIONS);
    static const uint32 opt_win_tab[] = {
        WIN_TAG_FUNC, (uint32)options_win_proc,
        WIN_TAG_ID,   WIN_SMSV2_OPTIONS,
        WIN_TAG_END
    };
    (void)msdk_mmk_create_win(opt_win_tab, 0u);
}

/* =========================================================================
 * Pantalla 3: Compose New Message (Para + Agenda + Cuerpo + Dual SIM)
 * ========================================================================= */
void sms_v2_pb_callback(uint32 pb_handle) {
    SmsV2Runtime *rt = sms_v2_rt();
    MmiWinId dst = (rt && rt->pb_pick_mode == 2u) ? WIN_ID_SMSV2_THREAD : WIN_ID_SMSV2_COMPOSE;
    msdk_mmk_send_win_msg(dst, MSG_SMSV2_PB_PICKED, (const void *)pb_handle);
}

static void sync_compose_body_from_ctrl(SmsV2Runtime *rt) {
    if (!rt || !mmi_ctrl_is_valid(rt->cmp_edit_handle)) return;
    MMI_STRING_T str = { PNULL, 0u, 0u };
    msdk_edit_get_string(rt->cmp_edit_handle, &str);
    if (str.wstr_ptr && str.wstr_len > 0u) {
        uint16 cp = (str.wstr_len < SMSV2_MAX_MSG_CHARS) ? str.wstr_len : (uint16)(SMSV2_MAX_MSG_CHARS - 1u);
        sdk_SCI_MEMCPY(rt->cmp_body, str.wstr_ptr, (uint32)cp * sizeof(wchar));
        rt->cmp_body_len = cp;
    } else {
        rt->cmp_body_len = 0u;
    }
    rt->cmp_body[rt->cmp_body_len] = 0u;
}

/* Guarda lo escrito con la MISMA clave que usan los hilos ("+54 9 11 ..." y "011 15 ..." = una sola
 * conversacion). Si venia de un borrador sin destinatario y ahora tiene uno, no deja el viejo.
 * Nunca pisa otro texto: si esa conversacion ya tenia algo escrito lo suma, y si no entra junto lo
 * deja como borrador sin destinatario. */
static void save_compose_draft(SmsV2Runtime *rt) {
    char k[SMSV2_KEY_MAX];
    sync_compose_body_from_ctrl(rt);
    sms_v2_compose_draft_key(rt, k);
    if (rt->cmp_orphan_key[0] && (rt->cmp_to_num[0] || rt->cmp_body_len == 0u)) {
        sms_v2_clear_draft(rt->cmp_orphan_key);
        rt->cmp_orphan_key[0] = '\0';
    }
    if (rt->cmp_body_len > 0u) {
        const wchar *txt = rt->cmp_body;
        uint16 len = rt->cmp_body_len;
        const SmsV2Draft *d = rt->cmp_to_num[0] ? sms_v2_find_draft(k) : PNULL;
        uint8 in_thread = (rt->cmp_to_num[0] && str_eq(k, rt->cur_key) && msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) ? 1u : 0u;
        if (in_thread) {
            if (sms_v2_thread_add_text(k, txt, len)) len = 0u;
        } else if (d && d->text_len > 0u) {
            uint8 sp = sms_v2_needs_space(d->text, d->text_len, txt, len);
            if ((uint32)d->text_len + sp + len < SMSV2_MAX_MSG_CHARS) {
                sdk_SCI_MEMCPY(rt->scratch_w, d->text, (uint32)d->text_len * sizeof(wchar));
                (void)sms_v2_append_text(rt->scratch_w, d->text_len, SMSV2_MAX_MSG_CHARS, txt, len, 1u);
                sms_v2_save_draft(k, d->raw_num, rt->scratch_w, (uint16)(d->text_len + sp + len));
                len = 0u;
            }
        } else {
            sms_v2_save_draft(k, rt->cmp_to_num, txt, len);
            len = 0u;
        }
        if (len > 0u) {
            sms_v2_new_orphan_key(k);
            sms_v2_save_draft(k, "", txt, len);
        }
    }
    sms_v2_voice_rest_move(rt, SMSV2_VOICE_KEY_COMPOSE, k);
}

/* Cierre que no pidio el usuario: guarda siempre lo escrito */
void sms_v2_close_compose_keep_text(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !msdk_mmk_is_open_win(WIN_ID_SMSV2_COMPOSE)) return;
    if (!rt->cmp_sent_or_discarded) save_compose_draft(rt);
    rt->cmp_sent_or_discarded = 1u;
    (void)msdk_mmk_close_win(WIN_ID_SMSV2_COMPOSE);
}

/* Envia lo escrito y abre el hilo. El borrador que se estaba editando (y solo ese) se borra. */
static void compose_send(SmsV2Runtime *rt, uint32 win_id, uint8 sim) {
    if (!sms_v2_dispatch_send(sim, rt->cmp_to_num, rt->cmp_body, rt->cmp_body_len)) {
        sms_v2_toast_send_failed(rt->cmp_to_num);
        return;
    }
    char k[SMSV2_KEY_MAX];
    sms_v2_normalize_number(rt->cmp_to_num, k, sizeof(k));
    if (rt->cmp_orphan_key[0]) sms_v2_clear_draft(rt->cmp_orphan_key);
    rt->cmp_orphan_key[0] = '\0';
    sms_v2_voice_rest_move(rt, SMSV2_VOICE_KEY_COMPOSE, k); /* lo que falta del dictado sigue en el hilo */
    rt->cmp_sent_or_discarded = 1u;
    msdk_mmk_close_win(MMI_WIN_ID(win_id));
    sms_v2_open_thread(k, rt->cmp_to_num);
}

static void draw_compose_screen_ex(uint32 win_id, uint8 fill_edit_bg) {
    if (sms_v2_is_covered(win_id)) return;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    sync_compose_body_from_ctrl(rt);
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);
    uint8 dual_sim = sms_v2_is_dual_sim_active();

    static const wchar w_hdr[] = { 'N','u','e','v','o',' ','m','e','n','s','a','j','e',0 };
    uint8 sim_ask = 0u;
    uint8 sim_s = sms_v2_resolve_send_sim("", &sim_ask);
    char sbadge[12];
    const char *bp = PNULL;
    if (sim_s == 0xFFu) {
        sdk_sprintf(sbadge, "NoSIM");
        bp = sbadge;
    } else if (dual_sim) {
        if (sim_ask) sdk_sprintf(sbadge, "SIM 1/2");
        else         sdk_sprintf(sbadge, "SIM %u", (unsigned)(sim_s + 1u));
        bp = sbadge;
    }
    sms_v2_draw_header(&dev, w_hdr, 13u, 0, bp, (sim_s != 0xFFu && dual_sim) ? 1u : 0u);

    uint8 keep_ctrl_interior = (!fill_edit_bg && mmi_ctrl_is_valid(rt->cmp_edit_handle) && rt->cmp_body_len > 0u) ? 1u : 0u;
    if (keep_ctrl_interior) {
        sms_v2_draw_rect(&dev, 0, UI_BODY_Y0, LCD_W - 1, 118, S30_BG_565);
        sms_v2_draw_rect(&dev, 0, 119, 9, 283, S30_BG_565);
        sms_v2_draw_rect(&dev, 230, 119, LCD_W - 1, 283, S30_BG_565);
        sms_v2_draw_rect(&dev, 0, 284, LCD_W - 1, UI_BODY_Y1, S30_BG_565);
        sms_v2_draw_rect(&dev, 7, 116, 232, 118, S30_CARD_565);
        sms_v2_draw_rect(&dev, 7, 284, 232, 286, S30_CARD_565);
        sms_v2_draw_rect(&dev, 7, 119, 9, 283, S30_CARD_565);
        sms_v2_draw_rect(&dev, 230, 119, 232, 283, S30_CARD_565);
    } else {
        sms_v2_draw_rect(&dev, 0, UI_BODY_Y0, LCD_W - 1, UI_BODY_Y1, S30_BG_565);
    }

    /* Field 0: Para (Recipient) */
    uint8 to_foc = (rt->cmp_focus_field == 0u) ? 1u : 0u;
    sms_v2_draw_ascii(&dev, 8, 46, 230, 60, "Para:", f.meta, to_foc ? S30_ACCENT_888 : S30_SEC_888, ALIGN_LEFT);
    sms_v2_draw_round_rect(&dev, 6, 61, 233, 92, S30_CARD_565, to_foc ? S30_ACCENT_565 : S30_SEP_565);
    if (rt->cmp_to_name_len > 0u) {
        sms_v2_draw_text(&dev, 12, 68, 226, 86, rt->cmp_to_name, rt->cmp_to_name_len, f.body, S30_WHITE_888, ALIGN_LEFT);
    } else if (rt->cmp_to_num[0]) {
        sms_v2_draw_ascii(&dev, 12, 68, 226, 86, rt->cmp_to_num, f.body, S30_WHITE_888, ALIGN_LEFT);
    } else {
        sms_v2_draw_ascii(&dev, 12, 68, 226, 86, "N\xC3\xBA" "mero, o Centro = Agenda", f.sub, S30_SEC_888, ALIGN_LEFT);
    }

    /* Field 1: Mensaje + [#mode pill] + [rem/parts] */
    uint8 bd_foc = (rt->cmp_focus_field == 1u) ? 1u : 0u;
    uint8 is_u = 0u;
    uint16 su = 0u, sl = 160u, sp = 1u, sr = 160u;
    sms_v2_count_segments(rt->cmp_body, rt->cmp_body_len, &is_u, &su, &sl, &sp, &sr);
    char mbuf[16], rhdr[32];
    uint16 rest = sms_v2_voice_rest_len(rt, SMSV2_VOICE_KEY_COMPOSE);
    sdk_sprintf(mbuf, "#:%s", sms_v2_input_mode_label(rt->cur_input_mode));
    if (rest > 0u) sdk_sprintf(rhdr, "Falta enviar +%u", (unsigned)rest);
    else sdk_sprintf(rhdr, "%s %u/%u", is_u ? "UCS2" : "GSM", (unsigned)sr, (unsigned)sp);
    sms_v2_draw_ascii(&dev, 8, 99, 68, 113, "Mensaje", f.meta, bd_foc ? S30_ACCENT_888 : S30_SEC_888, ALIGN_LEFT);
    sms_v2_draw_pill(&dev, 66, 98, 118, 113, bd_foc ? S30_FOCUS_565 : S30_PILL_BG_565,
                     bd_foc ? S30_ACCENT_565 : S30_SEP_565, mbuf, f.meta,
                     bd_foc ? S30_ACCENT_888 : S30_SEC_888);
    sms_v2_draw_ascii(&dev, 126, 99, 232, 113, rhdr, f.meta, (is_u || rest > 0u) ? S30_DRAFT_888 : S30_SEC_888, ALIGN_RIGHT);

    if (!keep_ctrl_interior) {
        sms_v2_draw_round_rect(&dev, 6, 116, 233, 286, S30_CARD_565, bd_foc ? S30_ACCENT_565 : S30_SEP_565);
    } else {
        Color565 bbdr = bd_foc ? S30_ACCENT_565 : S30_SEP_565;
        sms_v2_draw_hline(&dev, 7, 232, 116, bbdr);
        sms_v2_draw_hline(&dev, 7, 232, 286, bbdr);
        sms_v2_draw_vline(&dev, 6, 117, 285, bbdr);
        sms_v2_draw_vline(&dev, 233, 117, 285, bbdr);
    }
    if (rt->cmp_body_len == 0u) {
        sms_v2_draw_ascii(&dev, 12, 124, 224, 144, "Escribir mensaje...", f.sub, S30_SEC_888, ALIGN_LEFT);
    } else if (!mmi_ctrl_is_valid(rt->cmp_edit_handle)) {
        uint16 ls[10], ll[10];
        uint16 nl = sms_v2_wstr_wrap(rt->cmp_body, rt->cmp_body_len, f.body, 210, ls, ll, 10u);
        int16 y = 122;
        for (uint16 i = 0u; i < nl && y + 18 <= 284; i++) {
            sms_v2_draw_text(&dev, 12, y, 225, (int16)(y + 18), &rt->cmp_body[ls[i]], ll[i], f.body, S30_WHITE_888, ALIGN_LEFT);
            y += (int16)(f.body + 4);
        }
    } else if (fill_edit_bg) {
        sms_v2_repaint_edit(rt->cmp_edit_handle);
    }

    static const wchar w_lsk[]  = { 'O','p','c','i','o','n','e','s',0 };
    static const wchar w_ag[]   = { 'A','g','e','n','d','a',0 };
    static const wchar w_msg[]  = { 'T','e','x','t','o',0 };
    static const wchar w_env[]  = { 'E','n','v','i','a','r',0 };
    static const wchar w_tpl[]  = { 'P','l','a','n','t','i','l','l','a',0 };
    static const wchar w_dic[]  = { 'D','i','c','t','a','r',0 };
    static const wchar w_del[]  = { 'B','o','r','r','a','r',0 };
    static const wchar w_bk[]   = { 'A','t','r',0x00E1,'s',0 };
    uint8 has_del = (to_foc && rt->cmp_to_num[0]) || (bd_foc && rt->cmp_body_len > 0u);
    const wchar *csk_w = to_foc ? ((!rt->cmp_to_num[0]) ? w_ag : ((rt->cmp_body_len == 0u) ? w_msg : w_env))
                                : ((rt->cmp_body_len > 0u) ? w_env : (sms_v2_voice_ready() ? w_dic : w_tpl));
    sms_v2_draw_softkeys(&dev, w_lsk, csk_w, has_del ? w_del : w_bk);
    sms_v2_flush_lcd();
}

static void draw_compose_screen(uint32 win_id) {
    draw_compose_screen_ex(win_id, 1u);
}

static uint32 compose_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;
    switch (msg_id) {
        case MSG_OPEN_WINDOW: {
            rt->last_active_win = win_id;
            SmsV2FontSizes f;
            sms_v2_get_fonts(&f);
            rt->cmp_edit_handle = sms_v2_create_textedit_ctrl(
                MMI_WIN_ID(win_id), CTRL_SMSV2_COMPOSE_BODY, 10, 119, 229, 283,
                (uint16)(SMSV2_MAX_MSG_CHARS - 1u), f.body, rt->cmp_body, rt->cmp_body_len);
            if (mmi_ctrl_is_valid(rt->cmp_edit_handle)) {
                sms_v2_set_edit_active(rt->cmp_edit_handle, (rt->cmp_focus_field == 1u) ? 1u : 0u);
                sms_v2_sync_im_mode_from_ctrl(rt->cmp_edit_handle, rt);
            }
            draw_compose_screen(win_id);
            return 1u;
        }
        case MSG_CLOSE_WINDOW:
            if (!rt->cmp_sent_or_discarded && sms_v2_persist()->auto_draft) save_compose_draft(rt);
            rt->cmp_sent_or_discarded = 1u;
            rt->cmp_edit_handle = MMI_CTRL_HANDLE_NULL;
            return 1u;
        case MSG_FULL_PAINT:
        case MSG_GET_FOCUS:
            if (rt->cmp_to_num[0]) {
                sms_v2_lookup_contact_name(rt->cmp_to_num, rt->cmp_to_name, &rt->cmp_to_name_len, 30u);
            }
            if (mmi_ctrl_is_valid(rt->cmp_edit_handle)) {
                sms_v2_set_edit_active(rt->cmp_edit_handle, (rt->cmp_focus_field == 1u) ? 1u : 0u);
            }
            draw_compose_screen(win_id);
            return 1u;
        case MSG_EDIT_UPDATE:
        case MSG_EDIT_IMSYNC:
            sync_compose_body_from_ctrl(rt);
            sms_v2_sync_im_mode_from_ctrl(rt->cmp_edit_handle, rt);
            draw_compose_screen_ex(win_id, 0u);
            return 1u;
        case MSG_KEYLONG_HASH:
            if (rt->cmp_focus_field != 1u || !sms_v2_voice_ready()) return 1u;
            sms_v2_hash_long_undo(rt, rt->cmp_edit_handle);
            sms_v2_open_voice(1u);
            return 1u;
        case MSG_SMSV2_VOICE_TEXT:
            sync_compose_body_from_ctrl(rt);
            rt->cmp_body_len = sms_v2_voice_take(rt, rt->cmp_body, rt->cmp_body_len, SMSV2_VOICE_KEY_COMPOSE);
            rt->cmp_body[rt->cmp_body_len] = 0u;
            rt->cmp_focus_field = 1u;
            if (mmi_ctrl_is_valid(rt->cmp_edit_handle)) {
                msdk_edit_set_string(rt->cmp_edit_handle, rt->cmp_body, rt->cmp_body_len);
                sms_v2_set_edit_active(rt->cmp_edit_handle, 1u);
            }
            draw_compose_screen(win_id);
            return 1u;
        case MSG_SMSV2_PB_PICKED: {
            uint8 *dest = (uint8 *)sdk_SCI_ALLOCA(0x1034u, "cmp", 1u);
            if (dest) {
                sdk_SCI_MEMCLR(dest, 0x1034u);
                if (sdk_MMIPB_ExtractToDest(dest, (uint32)param, 0x500u) && dest[2] > 0u) {
                    const char *picked = (const char *)&dest[4];
                    if (rt->pb_pick_mode == 1u) {
                        wchar snip[72];
                        sms_v2_format_contact_snippet(picked, snip, 72u);
                        sync_compose_body_from_ctrl(rt);
                        uint16 cur_len = rt->cmp_body_len;
                        if (cur_len > 0u && rt->cmp_body[cur_len - 1u] != ' ' &&
                            rt->cmp_body[cur_len - 1u] != '\n' && cur_len + 1u < SMSV2_MAX_MSG_CHARS) {
                            rt->cmp_body[cur_len++] = ' ';
                        }
                        for (uint16 i = 0u; snip[i] && cur_len + 1u < SMSV2_MAX_MSG_CHARS; i++) {
                            rt->cmp_body[cur_len++] = snip[i];
                        }
                        rt->cmp_body[cur_len] = 0u;
                        rt->cmp_body_len = cur_len;
                        rt->cmp_focus_field = 1u;
                        if (mmi_ctrl_is_valid(rt->cmp_edit_handle)) {
                            msdk_edit_set_string(rt->cmp_edit_handle, rt->cmp_body, cur_len);
                            sms_v2_set_edit_active(rt->cmp_edit_handle, 1u);
                        }
                    } else {
                        uint32 i = 0u;
                        while (picked[i] && i + 1u < SMSV2_NUM_MAX) { rt->cmp_to_num[i] = picked[i]; i++; }
                        rt->cmp_to_num[i] = '\0';
                        rt->cmp_to_name_len = 0u;
                        if (rt->cmp_to_num[0]) {
                            sms_v2_lookup_contact_name(rt->cmp_to_num, rt->cmp_to_name, &rt->cmp_to_name_len, 30u);
                            rt->cmp_focus_field = 1u;
                            sms_v2_set_edit_active(rt->cmp_edit_handle, 1u);
                        }
                    }
                }
                sdk_SCI_FREE(dest, "cmp", 1u);
            }
            rt->pb_pick_mode = 0u;
            draw_compose_screen(win_id);
            return 1u;
        }
        case MSG_KEYDOWN_UP:
        case MSG_KEYDOWN_DOWN:
            sync_compose_body_from_ctrl(rt);
            rt->cmp_focus_field ^= 1u;
            sms_v2_set_edit_active(rt->cmp_edit_handle, (rt->cmp_focus_field == 1u) ? 1u : 0u);
            draw_compose_screen(win_id);
            return 1u;
        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_MIDSK:
            sync_compose_body_from_ctrl(rt);
            if (rt->cmp_focus_field == 0u && !rt->cmp_to_num[0]) {
                sdk_OpenPBPicker(0u, 2u, 1u, 1u, win_id, sms_v2_pb_callback);
            } else if (rt->cmp_focus_field == 0u && rt->cmp_body_len == 0u) {
                rt->cmp_focus_field = 1u;
                sms_v2_set_edit_active(rt->cmp_edit_handle, 1u);
                draw_compose_screen(win_id);
            } else if (rt->cmp_focus_field == 1u && rt->cmp_body_len == 0u && sms_v2_voice_ready()) {
                sms_v2_open_voice(1u);
            } else if (rt->cmp_focus_field == 1u && rt->cmp_body_len == 0u) {
                rt->opt_return_src = OPT_SRC_COMPOSE;
                sms_v2_open_options(OPT_SRC_TEMPLATES);
            } else if (rt->cmp_to_num[0] && rt->cmp_body_len > 0u) {
                uint8 ask = 0u;
                uint8 sim = sms_v2_resolve_send_sim("", &ask);
                if (sim == 0xFFu) {
                    static const wchar t[] = { 'S','i','n',' ','S','I','M',0 };
                    static const wchar b[] = { 'N','o',' ','h','a','y',' ','S','I','M',0 };
                    sms_v2_open_dialog(DLG_TOAST, t, b, 0u, 0u);
                } else if (ask) {
                    static const wchar t[] = { 'E','l','e','g','i','r',' ','S','I','M',0 };
                    sms_v2_open_dialog(DLG_SIM_PICKER, t, PNULL, 0u, win_id);
                } else {
                    compose_send(rt, win_id, sim);
                }
            } else if (!rt->cmp_to_num[0]) {
                rt->cmp_focus_field = 0u;
                sms_v2_set_edit_active(rt->cmp_edit_handle, 0u);
                draw_compose_screen(win_id);
            }
            return 1u;
        case MSG_SMSV2_SIM_PICKED: {
            sync_compose_body_from_ctrl(rt);
            if (rt->cmp_to_num[0] && rt->cmp_body_len > 0u) compose_send(rt, win_id, rt->sim_picked);
            return 1u;
        }
        case MSG_KEYDOWN_OK:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
            sync_compose_body_from_ctrl(rt);
            sms_v2_open_options(OPT_SRC_COMPOSE);
            return 1u;
        case MSG_KEYDOWN_CANCEL:
        case MSG_KEYREPEAT_CANCEL:
        case MSG_NOTIFY_CANCEL:
            sync_compose_body_from_ctrl(rt);
            if (rt->cmp_focus_field == 0u) {
                uint32 n = sdk_strlen(rt->cmp_to_num);
                if (n > 0u) {
                    rt->cmp_to_num[n - 1u] = '\0';
                    rt->cmp_to_name_len = 0u;
                    if (rt->cmp_to_num[0]) sms_v2_lookup_contact_name(rt->cmp_to_num, rt->cmp_to_name, &rt->cmp_to_name_len, 30u);
                    draw_compose_screen(win_id);
                    return 1u;
                }
            } else if (rt->cmp_body_len > 0u) {
                if (mmi_ctrl_is_valid(rt->cmp_edit_handle)) {
                    (void)sms_v2_edit_backspace(rt->cmp_edit_handle, rt->scratch_w, SMSV2_MAX_MSG_CHARS);
                    sync_compose_body_from_ctrl(rt);
                } else {
                    rt->cmp_body_len--;
                }
                draw_compose_screen_ex(win_id, 0u);
                return 1u;
            }
            if (msg_id == MSG_KEYREPEAT_CANCEL) return 1u;
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;
        case MSG_KEYLONG_CANCEL:
            if (rt->cmp_focus_field == 0u) {
                if (rt->cmp_to_num[0]) {
                    rt->cmp_to_num[0] = '\0';
                    rt->cmp_to_name_len = 0u;
                    draw_compose_screen(win_id);
                }
            } else {
                rt->cmp_body_len = 0u;
                rt->cmp_body[0] = 0u;
                if (mmi_ctrl_is_valid(rt->cmp_edit_handle)) (void)msdk_edit_clear_all_str(rt->cmp_edit_handle);
                sms_v2_voice_rest_move(rt, SMSV2_VOICE_KEY_COMPOSE, PNULL);
                draw_compose_screen(win_id);
            }
            return 1u;
        case MSG_KEYLONG_0:
            if (rt->cmp_focus_field == 0u) {
                uint32 l = sdk_strlen(rt->cmp_to_num);
                if (l > 0u && rt->cmp_to_num[l - 1u] == '0') {
                    rt->cmp_to_num[l - 1u] = '+';
                } else if (l + 1u < SMSV2_NUM_MAX) {
                    rt->cmp_to_num[l] = '+';
                    rt->cmp_to_num[l + 1u] = '\0';
                }
                rt->cmp_to_name_len = 0u;
                sms_v2_lookup_contact_name(rt->cmp_to_num, rt->cmp_to_name, &rt->cmp_to_name_len, 30u);
                draw_compose_screen(win_id);
                return 1u;
            }
            break;
        case MSG_KEYDOWN_HASH:
            if (rt->cmp_focus_field == 1u) {
                sms_v2_hash_down(rt, rt->cmp_edit_handle);
                draw_compose_screen_ex(win_id, 0u);
                return 1u;
            } else {
                uint32 l = sdk_strlen(rt->cmp_to_num);
                if (l + 1u < SMSV2_NUM_MAX) {
                    rt->cmp_to_num[l] = '#'; rt->cmp_to_num[l + 1u] = '\0';
                    draw_compose_screen(win_id);
                }
                return 1u;
            }
        case MSG_KEYDOWN_GREEN:
            if (rt->cmp_to_num[0] && !sms_v2_is_alnum_sender(rt->cmp_to_num)) {
                uint8 ask = 0u;
                uint8 sim = sms_v2_resolve_send_sim("", &ask);
                if (sim > 1u) sim = sdk_IsSimOk(0u) ? 0u : 1u;
                if (sdk_IsSimOk(sim)) {
                    sdk_MakeCall(sim, (const uint8 *)rt->cmp_to_num, (uint16)sdk_strlen(rt->cmp_to_num), 0u, 0u, 0u, 0u, 0u);
                }
            }
            return 1u;
        default:
            if (rt->cmp_focus_field == 0u &&
                ((msg_id >= MSG_KEYDOWN_1 && msg_id <= MSG_KEYDOWN_9) ||
                 msg_id == MSG_KEYDOWN_0 || msg_id == MSG_KEYDOWN_STAR)) {
                uint32 l = sdk_strlen(rt->cmp_to_num);
                if (l + 1u < SMSV2_NUM_MAX) {
                    char ch = '\0';
                    if (msg_id == MSG_KEYDOWN_0) {
                        ch = '0';
                    } else if (msg_id == MSG_KEYDOWN_STAR) {
                        if (l == 0u) ch = '+';
                        else if (rt->cmp_to_num[l - 1u] == '+') { rt->cmp_to_num[l - 1u] = '*'; ch = '\0'; }
                        else ch = '*';
                    } else {
                        ch = (char)('1' + (msg_id - MSG_KEYDOWN_1));
                    }
                    if (ch) {
                        rt->cmp_to_num[l] = ch; rt->cmp_to_num[l + 1u] = '\0';
                    }
                    rt->cmp_to_name_len = 0u;
                    sms_v2_lookup_contact_name(rt->cmp_to_num, rt->cmp_to_name, &rt->cmp_to_name_len, 30u);
                    draw_compose_screen(win_id);
                }
                return 1u;
            }
            break;
    }
    return 0u;
}

/* Reabre un borrador sin destinatario; al enviarlo o ponerle numero deja de estar como huerfano */
void sms_v2_open_orphan_draft(const char *orphan_key) {
    SmsV2Runtime *rt = sms_v2_rt();
    SmsV2Draft *dr = sms_v2_find_draft(orphan_key);
    if (!rt || !dr) return;
    char k[SMSV2_KEY_MAX];
    uint32 i = 0u;
    while (orphan_key[i] && i + 1u < SMSV2_KEY_MAX) { k[i] = orphan_key[i]; i++; }
    k[i] = '\0';
    sms_v2_open_compose("", dr->text, dr->text_len);
    for (i = 0u; i < SMSV2_KEY_MAX; i++) { rt->cmp_orphan_key[i] = k[i]; if (!k[i]) break; }
    sms_v2_voice_rest_move(rt, k, SMSV2_VOICE_KEY_COMPOSE);
    msdk_mmk_post_win_msg(WIN_ID_SMSV2_COMPOSE, MSG_FULL_PAINT, PNULL, 0u); /* "Falta enviar +N" */
}

void sms_v2_open_compose(const char *preset_num, const wchar *preset_body, uint16 preset_len) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    char nnum[SMSV2_NUM_MAX];
    uint32 ni = 0u;
    while (preset_num && preset_num[ni] && ni + 1u < SMSV2_NUM_MAX) { nnum[ni] = preset_num[ni]; ni++; }
    nnum[ni] = '\0';
    sms_v2_close_transient();
    sms_v2_close_compose_keep_text(); /* guarda lo que hubiera a medio escribir */
    sms_v2_voice_rest_move(rt, SMSV2_VOICE_KEY_COMPOSE, PNULL);
    rt->cmp_sent_or_discarded = 0u;
    rt->cmp_orphan_key[0] = '\0';
    rt->cmp_edit_handle = MMI_CTRL_HANDLE_NULL;
    rt->pb_pick_mode = 0u;
    for (ni = 0u; ni < SMSV2_NUM_MAX; ni++) { rt->cmp_to_num[ni] = nnum[ni]; if (!nnum[ni]) break; }
    rt->cmp_to_name_len = 0u;
    if (rt->cmp_to_num[0]) sms_v2_lookup_contact_name(rt->cmp_to_num, rt->cmp_to_name, &rt->cmp_to_name_len, 30u);

    rt->cmp_body_len = 0u;
    if (preset_body && preset_len > 0u) {
        uint16 cp = (preset_len < SMSV2_MAX_MSG_CHARS) ? preset_len : (uint16)(SMSV2_MAX_MSG_CHARS - 1u);
        sdk_SCI_MEMCPY(rt->cmp_body, preset_body, (uint32)cp * sizeof(wchar));
        rt->cmp_body_len = cp;
    }
    rt->cmp_body[rt->cmp_body_len] = 0u;
    rt->cmp_focus_field = rt->cmp_to_num[0] ? 1u : 0u;

    static const uint32 cmp_tab[] = {
        WIN_TAG_FUNC, (uint32)compose_win_proc,
        WIN_TAG_ID,   WIN_SMSV2_COMPOSE,
        WIN_TAG_END
    };
    (void)msdk_mmk_create_win(cmp_tab, 0u);
    if (preset_body && preset_len >= SMSV2_MAX_MSG_CHARS) toast_too_long(); /* entro cortado: avisar */
}

/* =========================================================================
 * Pantalla 4: Settings (WIN_SMSV2_SETTINGS) - Compact Nokia S30+ Switchboard
 * ========================================================================= */
static void draw_settings_screen(uint32 win_id) {
    if (sms_v2_is_covered(win_id)) return;
    SmsV2Runtime *rt = sms_v2_rt();
    SmsV2PersistNv *p = sms_v2_persist();
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);

    static const wchar w_hdr[] = { 'A','j','u','s','t','e','s',' ','S','M','S',0 };
    sms_v2_draw_header(&dev, w_hdr, 11u, 0, PNULL, 0u);
    sms_v2_draw_rect(&dev, 0, UI_BODY_Y0, LCD_W - 1, UI_BODY_Y1, S30_BG_565);

    static const char * const labels[5] = {
        "SIM de env\xC3\xAD" "o",
        "Tama\xC3\xB1" "o fuente",
        "Caracteres",
        "Auto-borrador",
        "Ajustes red/SMSC"
    };
    const char * const sim_vals[4]  = { "Preguntar", "SIM 1", "SIM 2", "Misma SIM" };
    const char * const font_vals[3] = { ("Peque\xC3\xB1" "a"), "Normal", "Grande" };
    const char * const enc_vals[2]  = { "Reducido", "Completo" };

    int16 y = UI_BODY_Y0;
    const int16 row_h = 36;
    for (uint8 i = 0u; i < 5u; i++) {
        uint8 foc = (rt->set_sel == i) ? 1u : 0u;
        const char *val = "";
        Color565 pbg = S30_PILL_BG_565;
        Color565 pbdr = S30_SEP_565;
        Color888 pcol = S30_OFFWHITE_888;
        switch (i) {
            case 0: val = sim_vals[p->pref_sim % 4u]; pbg = S30_FOCUS_565; pbdr = S30_ACCENT_565; break;
            case 1: val = font_vals[p->font_size % 3u]; pbg = S30_FOCUS_565; pbdr = S30_ACCENT_565; break;
            case 2: val = enc_vals[p->char_encoding & 1u]; break;
            case 3: val = p->auto_draft ? "S\xC3\xAD" : "No"; if (p->auto_draft) { pbg = S30_NOKIA_BLUE_565; pbdr = S30_ACCENT_565; } break;
            default: val = ">"; break;
        }

        NokiaListItem item;
        sdk_SCI_MEMCLR(&item, sizeof(item));
        item.title_ascii = labels[i];
        item.focused     = foc;
        if (i == 4u) {
            item.show_chevron = 1u;
        } else {
            item.right_pill  = val;
            item.pill_bg     = pbg;
            item.pill_border = pbdr;
            item.pill_text   = pcol;
        }
        nokia_draw_list_item(&dev, y, row_h, &item, &f);
        y += row_h;
    }

    static const wchar w_c[] = { 'C','a','m','b','i','a','r',0 };
    static const wchar w_b[] = { 'A','t','r',0x00E1,'s',0 };
    sms_v2_draw_softkeys(&dev, PNULL, w_c, w_b);
    sms_v2_flush_lcd();
}

static uint32 settings_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    (void)param;
    SmsV2Runtime *rt = sms_v2_rt();
    SmsV2PersistNv *p = sms_v2_persist();
    if (!rt) return 0u;
    switch (msg_id) {
        case MSG_OPEN_WINDOW:
        case MSG_FULL_PAINT:
        case MSG_GET_FOCUS:
            draw_settings_screen(win_id);
            return 1u;
        case MSG_KEYDOWN_UP:
        case MSG_KEYREPEAT_UP:
            rt->set_sel = (rt->set_sel == 0u) ? 4u : (uint8)(rt->set_sel - 1u);
            draw_settings_screen(win_id);
            return 1u;
        case MSG_KEYDOWN_DOWN:
        case MSG_KEYREPEAT_DOWN:
            rt->set_sel = (uint8)((rt->set_sel + 1u) % 5u);
            draw_settings_screen(win_id);
            return 1u;
        case MSG_KEYDOWN_LEFT:
            switch (rt->set_sel) {
                case 0: p->pref_sim = (uint8)((p->pref_sim + 3u) % 4u); break;
                case 1: p->font_size = (uint8)((p->font_size + 2u) % 3u); break;
                case 2: p->char_encoding ^= 1u; break;
                case 3: p->auto_draft ^= 1u; break;
                default: return 1u;
            }
            sms_v2_persist_save();
            draw_settings_screen(win_id);
            return 1u;
        case MSG_KEYDOWN_RIGHT:
        case MSG_KEYDOWN_OK:
        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
        case MSG_NOTIFY_MIDSK:
            switch (rt->set_sel) {
                case 0: p->pref_sim = (uint8)((p->pref_sim + 1u) % 4u); break;
                case 1: p->font_size = (uint8)((p->font_size + 1u) % 3u); break;
                case 2: p->char_encoding ^= 1u; break;
                case 3: p->auto_draft ^= 1u; break;
                case 4:
                    if (msg_id != MSG_KEYDOWN_RIGHT) sdk_EnterStockSetWin();
                    return 1u;
                default: break;
            }
            sms_v2_persist_save();
            draw_settings_screen(win_id);
            return 1u;
        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;
        default: break;
    }
    return 0u;
}

void sms_v2_open_settings(uint8 sub_sim) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_SETTINGS)) msdk_mmk_close_win(WIN_ID_SMSV2_SETTINGS);
    rt->set_sel     = 0u;
    rt->set_sub_sim = sub_sim;
    static const uint32 set_tab[] = {
        WIN_TAG_FUNC, (uint32)settings_win_proc,
        WIN_TAG_ID,   WIN_SMSV2_SETTINGS,
        WIN_TAG_END
    };
    (void)msdk_mmk_create_win(set_tab, 0u);
}

/* =========================================================================
 * Modal Dialogs (WIN_SMSV2_DIALOG): Confirm, Dual SIM Picker, Retry SIM, Mem, Details
 * ========================================================================= */
static void draw_dialog_screen(uint32 win_id) {
    (void)win_id;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);

    uint16 tlen = nokia_wstr_len(rt->dlg_title);
    static const wchar w_ok[] = { 'A','c','e','p','t','a','r',0 };
    static const wchar w_no[] = { 'C','a','n','c','e','l','a','r',0 };
    uint8 one_btn = (rt->dlg_kind == DLG_MEM_STATUS || rt->dlg_kind == DLG_MSG_DETAILS ||
                     rt->dlg_kind == DLG_TOAST || rt->dlg_kind == DLG_CLASS0_FLASH) ? 1u : 0u;

    if (rt->dlg_kind == DLG_SIM_PICKER || rt->dlg_kind == DLG_MEM_STATUS ||
        rt->dlg_kind == DLG_MSG_DETAILS) {
        nokia_draw_dialog_frame(&dev, 14, 72, 225, 250, rt->dlg_title, tlen, &f);

        if (rt->dlg_kind == DLG_SIM_PICKER) {
            const char *opts[2] = { "Enviar por SIM 1", "Enviar por SIM 2" };
            for (uint8 i = 0u; i < 2u; i++) {
                int16 y0 = (int16)(118 + i * 42);
                uint8 foc = (rt->dlg_sel == i) ? 1u : 0u;
                nokia_draw_round_rect(&dev, 24, y0, 215, (int16)(y0 + 32),
                                      foc ? S30_FOCUS_565 : S30_HEADER_565,
                                      foc ? S30_ACCENT_565 : S30_SEP_565);
                nokia_draw_ascii(&dev, 34, (int16)(y0 + 8), 208, (int16)(y0 + 26), opts[i], f.body,
                                 foc ? S30_WHITE_888 : S30_OFFWHITE_888, ALIGN_LEFT);
            }
        } else if (rt->dlg_kind == DLG_MEM_STATUS) {
            uint16 me_u=0u, me_m=1500u, s1_u=0u, s1_m=0u, s2_u=0u, s2_m=0u;
            sms_v2_get_me_usage(&me_u, &me_m);
            sms_v2_get_sim_usage(0u, &s1_u, &s1_m);
            sms_v2_get_sim_usage(1u, &s2_u, &s2_m);
            char line[40];
            sdk_sprintf(line, "Tel\xC3\xA9" "fono: %u / %u", (unsigned)me_u, (unsigned)me_m);
            nokia_draw_ascii(&dev, 24, 114, 215, 134, line, f.body, S30_WHITE_888, ALIGN_LEFT);
            nokia_draw_progress(&dev, 24, 138, 215, 146, me_u, me_m, S30_NOKIA_BLUE_565);
            sdk_sprintf(line, "SIM 1:    %u / %u", (unsigned)s1_u, (unsigned)s1_m);
            nokia_draw_ascii(&dev, 24, 160, 215, 180, line, f.sub, S30_SEC_888, ALIGN_LEFT);
            sdk_sprintf(line, "SIM 2:    %u / %u", (unsigned)s2_u, (unsigned)s2_m);
            nokia_draw_ascii(&dev, 24, 186, 215, 206, line, f.sub, S30_SEC_888, ALIGN_LEFT);
        } else {
            const SmsV2Msg *m = PNULL;
            for (uint16 i = 0u; i < rt->msg_count; i++) {
                const SmsV2Msg *c = &rt->msgs[i];
                if (c->record_id == rt->dlg_rec_id && c->storage == rt->dlg_storage && c->dual_sys == rt->dlg_dual_sys) { m = c; break; }
            }
            if (m) {
                char l1[44], l2[24], l3[44];
                sms_v2_format_smart_time(m->time, 0u, l2, sizeof(l2));
                sdk_sprintf(l1, "%s %s", m->is_outgoing ? "Para:" : "De:", m->raw_num[0] ? m->raw_num : "-");
                sdk_sprintf(l3, "SIM %u, guardado en %s", (unsigned)(m->dual_sys + 1u),
                            (m->storage == MN_SMS_STORAGE_ME) ? "el tel\xC3\xA9" "fono" : "la SIM");
                nokia_draw_ascii(&dev, 22, 112, 220, 130, l1, f.sub, S30_WHITE_888, ALIGN_LEFT);
                nokia_draw_ascii(&dev, 22, 136, 220, 154, l2, f.sub, S30_ACCENT_888, ALIGN_LEFT);
                nokia_draw_ascii(&dev, 22, 160, 220, 178, l3, f.sub, S30_SEC_888, ALIGN_LEFT);
                sdk_sprintf(l3, "%u letras, %u SMS", (unsigned)m->body_len, (unsigned)m->part_count);
                nokia_draw_ascii(&dev, 22, 184, 220, 202, l3, f.sub, S30_SEC_888, ALIGN_LEFT);
            } else {
                nokia_draw_ascii(&dev, 22, 140, 220, 158, "Ese mensaje ya no est\xC3\xA1" ".", f.sub, S30_SEC_888, ALIGN_LEFT);
            }
        }
        nokia_draw_softkeys(&dev, PNULL, w_ok, one_btn ? PNULL : w_no, &f);
    } else {
        uint16 blen = nokia_wstr_len(rt->dlg_text);
        static const wchar w_stop[] = { 'D','e','t','e','n','e','r',0 };
        if (rt->dlg_kind == DLG_BUSY) nokia_draw_dialog(&dev, rt->dlg_title, tlen, rt->dlg_text, blen, PNULL, PNULL, w_stop, &f);
        else nokia_draw_dialog(&dev, rt->dlg_title, tlen, rt->dlg_text, blen, PNULL, w_ok, one_btn ? PNULL : w_no, &f);
    }
    nokia_flush_lcd();
}

static void busy_text(SmsV2Runtime *rt) {
    char a[48];
    if (rt->job_total > 0u) sdk_sprintf(a, "%u de %u", (unsigned)rt->job_done, (unsigned)rt->job_total);
    else sdk_sprintf(a, "%u listos", (unsigned)rt->job_done);
    (void)sms_v2_ascii_to_wstr(a, rt->dlg_text, 48u);
}

/* Avance de un borrado (o marcado) largo. Si no quedo trabajo no hace nada. */
void sms_v2_open_busy(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || rt->job_kind == JOB_NONE) return;
    static const wchar t_del[]  = { 'E','l','i','m','i','n','a','n','d','o',0 };
    static const wchar t_read[] = { 'M','a','r','c','a','n','d','o',0 };
    sms_v2_open_dialog(DLG_BUSY, (rt->job_kind == JOB_DELETE) ? t_del : t_read, PNULL, 0u, 0u);
    busy_text(rt);
    if (!msdk_mmk_is_open_win(WIN_ID_SMSV2_DIALOG)) { sms_v2_job_end(); return; }
    rt->job_timer_id = msdk_mmk_start_win_timer(WIN_ID_SMSV2_DIALOG, 100u, 1u, __FILE__, __LINE__);
    draw_dialog_screen(WIN_SMSV2_DIALOG);
}

static uint32 dialog_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;
    switch (msg_id) {
        case MSG_OPEN_WINDOW:
        case MSG_FULL_PAINT:
        case MSG_GET_FOCUS:
            draw_dialog_screen(win_id);
            return 1u;
        case MSG_KEYDOWN_UP:
        case MSG_KEYDOWN_DOWN:
            if (rt->dlg_kind == DLG_SIM_PICKER) {
                rt->dlg_sel ^= 1u;
                draw_dialog_screen(win_id);
            }
            return 1u;
        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;
        case MSG_KEYDOWN_OK:
        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
        case MSG_NOTIFY_MIDSK: {
            SmsV2DlgKind kind = rt->dlg_kind;
            if (kind == DLG_BUSY) return 1u; /* solo se detiene con la tecla derecha */
            uint16 p16 = rt->dlg_param_u16;
            uint32 p32 = rt->dlg_param_u32;
            uint8 dsel = rt->dlg_sel;
            uint16 cfg_rec = rt->dlg_rec_id;
            uint8 cfg_st = rt->dlg_storage, cfg_sim = rt->dlg_dual_sys;

            /* Se actua sobre lo que decia el dialogo al abrirse (dlg_key / dlg_rec_id), no sobre una
             * posicion: si entro un SMS mientras tanto, la posicion ya es de otra conversacion. */
            if (kind == DLG_CONFIRM_DEL_MULTI) sms_v2_delete_selected_threads();
            else if (kind == DLG_CONFIRM_DEL_THREAD && rt->dlg_key[0]) sms_v2_delete_thread(rt->dlg_key);
            else if (kind == DLG_CONFIRM_DEL_MSG && rt->dlg_storage != MN_SMS_STORAGE_NONE) {
                sms_v2_delete_message(rt->dlg_rec_id, rt->dlg_storage, rt->dlg_dual_sys);
            }
            msdk_mmk_close_win(MMI_WIN_ID(win_id));

            if (kind == DLG_CONFIRM_DEL_THREAD) {
                if (p16 == 0xFFFFu && msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
                    rt->thread_text_handled = 1u; /* borrada: no volver a guardar lo escrito como borrador */
                    msdk_mmk_close_win(WIN_ID_SMSV2_THREAD);
                }
                if (msdk_mmk_is_open_win(WIN_ID_SMSV2_LIST)) {
                    msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_REFRESH, PNULL, 0u);
                }
            } else if (kind == DLG_CONFIRM_DEL_MULTI) {
                msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_REFRESH, PNULL, 0u);
            } else if (kind == DLG_CONFIRM_DEL_MSG) {
                msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_REFRESH, PNULL, 0u);
            } else if (kind == DLG_SIM_PICKER && p32) {
                rt->sim_picked = dsel; /* PostMsg copia lo que apunta el parametro: un numero suelto llega roto */
                msdk_mmk_post_win_msg(MMI_WIN_ID(p32), MSG_SMSV2_SIM_PICKED, PNULL, 0u);
            } else if (kind == DLG_CONFIRM_VOICE_CFG) {
                /* El mensaje que se confirmo, aunque la lista se haya movido */
                for (uint16 i = 0u; i < rt->msg_count; i++) {
                    const SmsV2Msg *m = &rt->msgs[i];
                    if (m->record_id != cfg_rec || m->storage != cfg_st || m->dual_sys != cfg_sim) continue;
                    voice_cfg_toast(sms_v2_voice_cfg_apply(m->body, m->body_len, PNULL, 0u, 1u));
                    break;
                }
            } else if (kind == DLG_SEND_RETRY_SIM) {
                if (rt->fail_rec != 0xFFFFu) sms_v2_retry_of(rt->fail_rec, rt->fail_time);
                if (!sms_v2_dispatch_send((uint8)p16, rt->last_send_num, rt->last_send_body, rt->last_send_len)) {
                    sms_v2_toast_send_failed(rt->last_send_num);
                }
                if (msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
                    msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_REFRESH, PNULL, 0u);
                }
            }
            if (kind == DLG_CONFIRM_DEL_THREAD || kind == DLG_CONFIRM_DEL_MULTI) sms_v2_open_busy();
            return 1u;
        }
        case MSG_TIMER:
            if (rt->dlg_kind != DLG_BUSY || !param || *(const uint8 *)param != rt->job_timer_id) break;
            if (!sms_v2_job_step()) {
                msdk_mmk_close_win(MMI_WIN_ID(win_id));
                return 1u;
            }
            busy_text(rt);
            if (msdk_mmk_is_focus_win(MMI_WIN_ID(win_id))) draw_dialog_screen(win_id);
            return 1u;
        case MSG_CLOSE_WINDOW:
            if (rt->dlg_kind != DLG_BUSY) break;
            if (rt->job_timer_id) msdk_mmk_stop_timer(rt->job_timer_id);
            rt->job_timer_id = 0u;
            rt->dlg_kind = DLG_TOAST;
            sms_v2_job_end(); /* "Detener", o lo cerro otra pantalla: lo que falta queda como estaba */
            if (msdk_mmk_is_open_win(WIN_ID_SMSV2_LIST)) msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_REFRESH, PNULL, 0u);
            return 1u;
        default: break;
    }
    return 0u;
}

void sms_v2_open_dialog(SmsV2DlgKind kind, const wchar *title, const wchar *text, uint16 p16, uint32 p32) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    /* Cerrar la que hubiera antes de pisar sus datos: si era DLG_BUSY, termina su trabajo */
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_DIALOG)) msdk_mmk_close_win(WIN_ID_SMSV2_DIALOG);
    if (kind == DLG_CONFIRM_DEL_THREAD || kind == DLG_CONFIRM_DEL_MULTI) rt->keep_n = 0u;
    rt->dlg_kind      = kind;
    rt->dlg_sel       = 0u;
    rt->dlg_param_u16 = p16;
    rt->dlg_param_u32 = p32;
    rt->dlg_title[0]  = 0u;
    rt->dlg_text[0]   = 0u;
    rt->dlg_key[0]    = '\0';
    rt->dlg_rec_id    = 0xFFFFu;
    rt->dlg_storage   = MN_SMS_STORAGE_NONE;
    rt->dlg_dual_sys  = 0u;
    if (kind == DLG_CONFIRM_DEL_THREAD) {
        const char *k = (p16 == 0xFFFFu) ? rt->cur_key : (p16 < rt->list_count) ? SMSV2_LT(rt, p16).key : "";
        uint32 i = 0u;
        while (k[i] && i + 1u < SMSV2_KEY_MAX) { rt->dlg_key[i] = k[i]; i++; }
        rt->dlg_key[i] = '\0';
    } else if ((kind == DLG_CONFIRM_DEL_MSG || kind == DLG_MSG_DETAILS || kind == DLG_CONFIRM_VOICE_CFG) && p16 < rt->msg_count) {
        const SmsV2Msg *m = &rt->msgs[p16];
        if (m->node_ptr) { /* la burbuja "enviando" todavia no es un registro: no se puede borrar */
            rt->dlg_rec_id   = m->record_id;
            rt->dlg_storage  = m->storage;
            rt->dlg_dual_sys = m->dual_sys;
        }
    }
    if (title) {
        uint16 i = 0u;
        while (title[i] && i + 1u < 32u) { rt->dlg_title[i] = title[i]; i++; }
        rt->dlg_title[i] = 0u;
    }
    if (text) {
        uint16 i = 0u;
        while (text[i] && i + 1u < 256u) { rt->dlg_text[i] = text[i]; i++; }
        rt->dlg_text[i] = 0u;
    }
    static const uint32 dlg_tab[] = {
        WIN_TAG_FUNC, (uint32)dialog_win_proc,
        WIN_TAG_ID,   WIN_SMSV2_DIALOG,
        WIN_TAG_END
    };
    (void)msdk_mmk_create_win(dlg_tab, 0u);
}
