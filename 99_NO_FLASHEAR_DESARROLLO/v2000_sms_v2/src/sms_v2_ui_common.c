#include "sms_v2.h"

/* =========================================================================
 * SMS V2 UI Bridge over Reusable Nokia S30+ Widget Library (nokia_ui.h)
 * Zero .data / zero .bss / stack <= 512 B compliant.
 * ========================================================================= */

void sms_v2_get_fonts(SmsV2FontSizes *out) {
    nokia_ui_get_default_fonts(sms_v2_persist()->font_size, out);
}

void sms_v2_draw_rect(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 color) {
    nokia_draw_rect(dev, x0, y0, x1, y1, color);
}

void sms_v2_draw_hline(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 x1, int16 y, Color565 color) {
    nokia_draw_hline(dev, x0, x1, y, color);
}

void sms_v2_draw_vline(const GUI_LCD_DEV_INFO *dev, int16 x, int16 y0, int16 y1, Color565 color) {
    nokia_draw_vline(dev, x, y0, y1, color);
}

void sms_v2_draw_frame(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 color) {
    nokia_draw_frame(dev, x0, y0, x1, y1, color);
}

void sms_v2_draw_round_rect(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                            Color565 fill565, Color565 border565) {
    nokia_draw_round_rect(dev, x0, y0, x1, y1, fill565, border565);
}

void sms_v2_draw_pill(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                      Color565 bg565, Color565 border565, const char *txt, uint16 font, Color888 col888) {
    nokia_draw_pill(dev, x0, y0, x1, y1, bg565, border565, txt, font, col888);
}

void sms_v2_flush_rect(int16 x0, int16 y0, int16 x1, int16 y1) {
    nokia_flush_rect(x0, y0, x1, y1);
}

void sms_v2_flush_lcd(void) {
    nokia_flush_lcd();
}

/* Todas las pantallas dibujan directo en el LCD. Un SMS que entra o un envio que termina le avisa al
 * hilo o a la lista aunque esten tapados: si dibujan, borran el menu o la pregunta de arriba, que
 * sigue recibiendo las teclas sin verse. Orden fijo de apilado, de abajo hacia arriba. */
uint8 sms_v2_is_covered(uint32 win_id) {
    static const uint32 order[] = { WIN_SMSV2_LIST, WIN_SMSV2_THREAD, WIN_SMSV2_COMPOSE, WIN_SMSV2_SETTINGS,
                                    WIN_SMSV2_OPTIONS, WIN_SMSV2_VOICE, WIN_SMSV2_DIALOG };
    uint8 above = 0u;
    for (uint32 i = 0u; i < sizeof(order) / sizeof(order[0]); i++) {
        if (above && msdk_mmk_is_open_win(MMI_WIN_ID(order[i]))) return 1u;
        if (order[i] == win_id) above = 1u;
    }
    return 0u;
}

uint16 sms_v2_ascii_to_wstr(const char *s, wchar *out, uint16 cap) {
    return nokia_ascii_to_wstr(s, out, cap);
}

void sms_v2_draw_text(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                      const wchar *wstr, uint16 len, uint16 font, Color888 color888, uint32 align) {
    nokia_draw_text(dev, x0, y0, x1, y1, wstr, len, font, color888, align);
}

void sms_v2_draw_ascii(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                       const char *s, uint16 font, Color888 color888, uint32 align) {
    nokia_draw_ascii(dev, x0, y0, x1, y1, s, font, color888, align);
}

void sms_v2_draw_header(const GUI_LCD_DEV_INFO *dev, const wchar *title, uint16 len, int16 scroll_px,
                        const char *right_badge, uint8 right_badge_accent) {
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);
    nokia_draw_header(dev, title, len, scroll_px, right_badge, right_badge_accent, &f);
}

void sms_v2_draw_softkeys(const GUI_LCD_DEV_INFO *dev, const wchar *lsk, const wchar *csk, const wchar *rsk) {
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);
    nokia_draw_softkeys(dev, lsk, csk, rsk, &f);
}

void sms_v2_draw_scrollbar(const GUI_LCD_DEV_INFO *dev, int16 y0, int16 y1, int32 pos, int32 visible, int32 total) {
    nokia_draw_scrollbar(dev, y0, y1, pos, visible, total);
}

/* Iconic Nokia Series 30+ (2020-2024) thin line + small speech tail pointing L or R */
void sms_v2_draw_speech_sep(const GUI_LCD_DEV_INFO *dev, int16 y, uint8 is_outgoing, Color565 color) {
    int16 tx = is_outgoing ? 204 : 24;
    nokia_draw_hline(dev, 8, tx, y, color);
    nokia_draw_hline(dev, (int16)(tx + 8), 230, y, color);
    if (is_outgoing) {
        for (int16 dy = 1; dy <= 4; dy++) {
            nokia_draw_rect(dev, (int16)(tx + dy), (int16)(y + dy), (int16)(tx + dy + 1), (int16)(y + dy), color);
            nokia_draw_hline(dev, (int16)(tx + 8), (int16)(tx + 8), (int16)(y + dy), color);
        }
        nokia_draw_rect(dev, (int16)(tx + 5), (int16)(y + 4), (int16)(tx + 8), (int16)(y + 4), color);
    } else {
        for (int16 dy = 1; dy <= 4; dy++) {
            nokia_draw_hline(dev, tx, tx, (int16)(y + dy), color);
            nokia_draw_rect(dev, (int16)(tx + 8 - dy), (int16)(y + dy), (int16)(tx + 9 - dy), (int16)(y + dy), color);
        }
        nokia_draw_rect(dev, tx, (int16)(y + 4), (int16)(tx + 3), (int16)(y + 4), color);
    }
}

void sms_v2_format_smart_time(uint32 ts, uint8 short_fmt, char *out, uint32 cap) {
    if (!out || cap < 8u) return;
    if (ts == 0u) {
        out[0] = '-'; out[1] = '-'; out[2] = '\0';
        return;
    }

    MMI_TM_T msg_tm, now_tm;
    sdk_SCI_MEMCLR(&msg_tm, sizeof(msg_tm));
    sdk_SCI_MEMCLR(&now_tm, sizeof(now_tm));
    sdk_Second2Tm(&msg_tm, ts);
    sdk_Second2Tm(&now_tm, sms_v2_now_rtc());

    uint8 same_day = (msg_tm.tm_year == now_tm.tm_year &&
                      msg_tm.tm_mon  == now_tm.tm_mon  &&
                      msg_tm.tm_mday == now_tm.tm_mday) ? 1u : 0u;

    if (short_fmt) {
        if (same_day) {
            sdk_sprintf(out, "%02u:%02u", msg_tm.tm_hour, msg_tm.tm_min);
        } else {
            uint32 now_sec = sms_v2_now_rtc();
            /* Segundos MOCOR = hora local desde 1980: dia = seg / 86400 (antes: "Ayer" para anteayer 23 h) */
            if (now_sec > ts && (now_sec / 86400u) == (ts / 86400u) + 1u) {
                sdk_sprintf(out, "Ayer");
            } else if (msg_tm.tm_year == now_tm.tm_year) {
                sdk_sprintf(out, "%02u/%02u", msg_tm.tm_mday, msg_tm.tm_mon);
            } else {
                sdk_sprintf(out, "%02u/%02u/%02u", msg_tm.tm_mday, msg_tm.tm_mon, (unsigned)(msg_tm.tm_year % 100u));
            }
        }
    } else {
        if (same_day) {
            sdk_sprintf(out, "%02u:%02u", msg_tm.tm_hour, msg_tm.tm_min);
        } else {
            sdk_sprintf(out, "%02u/%02u %02u:%02u", msg_tm.tm_mday, msg_tm.tm_mon, msg_tm.tm_hour, msg_tm.tm_min);
        }
    }
}

uint16 sms_v2_wstr_wrap(const wchar *text, uint16 len, uint16 font, int16 max_w,
                        uint16 *line_starts, uint16 *line_lens, uint16 max_lines) {
    return nokia_wstr_wrap(text, len, font, max_w, line_starts, line_lens, max_lines);
}

const char *sms_v2_input_mode_label(uint8 m) {
    switch (m % 5u) {
        case IN_MODE_T9:  return "T9";
        case IN_MODE_Abc: return "Abc";
        case IN_MODE_abc: return "abc";
        case IN_MODE_ABC: return "ABC";
        default:          return "123";
    }
}

/* Metodo y tipo de escritura actuales del control nativo (0 = no se pudo leer) */
static uint32 edit_im_state(MmiCtrlHandle ctrl_handle) {
    if (!mmi_ctrl_is_valid(ctrl_handle)) return 0u;
    uint32 obj = (uint32)msdk_mmk_get_ctrl_ptr(ctrl_handle).raw;
    if (obj < 0x80000000u || obj >= 0x84000000u || (obj & 3u) != 0u) return 0u;
    uint32 im = *(const volatile uint32 *)(obj + 0x88u);
    if (im < 0x80000000u || im >= 0x84000000u) return 0u;
    return 0x10000u | ((sdk_IM_GetMethod(im) & 0xFFu) << 8) | (sdk_IM_GetType(im) & 0xFFu);
}

void sms_v2_sync_im_mode_from_ctrl(MmiCtrlHandle ctrl_handle, SmsV2Runtime *rt) {
    uint32 st = rt ? edit_im_state(ctrl_handle) : 0u;
    if (st == 0u) return;
    uint32 itype = st & 0xFFu;
    if ((itype & 0x0Fu) == 2u) rt->cur_input_mode = IN_MODE_123;
    else if ((st & 0xFF00u) != 0u) {
        rt->cur_input_mode = ((itype & 0xF0u) == 0x20u) ? IN_MODE_ABC :
                             ((itype & 0xF0u) == 0x10u) ? IN_MODE_Abc : IN_MODE_abc;
    }
}

/* Tecla '#'. En Stock la ventana recibe la tecla ANTES que el control (MMK_DispatchMsg 0x88b2919e):
 * si la ventana la consume, el control nunca cambia de modo. Por eso se la pasamos nosotros. */
void sms_v2_hash_down(SmsV2Runtime *rt, MmiCtrlHandle ctrl_handle) {
    rt->hash_down = 1u;
    rt->mode_before_hash = rt->cur_input_mode;
    rt->im_before_hash = edit_im_state(ctrl_handle);
    if (mmi_ctrl_is_valid(ctrl_handle)) {
        (void)msdk_mmk_send_ctrl_msg(ctrl_handle, MSG_KEYDOWN_HASH, PNULL);
        sms_v2_sync_im_mode_from_ctrl(ctrl_handle, rt);
    } else {
        rt->cur_input_mode = (uint8)((rt->cur_input_mode + 1u) % 5u);
    }
    sms_v2_persist()->input_mode = rt->cur_input_mode;
}

/* Mantener '#' es dictar: volver al modo que habia antes de esta misma pulsacion */
void sms_v2_hash_long_undo(SmsV2Runtime *rt, MmiCtrlHandle ctrl_handle) {
    if (!rt->hash_down) return;
    rt->hash_down = 0u;
    if (mmi_ctrl_is_valid(ctrl_handle)) {
        for (uint32 i = 0u; i < 8u && rt->im_before_hash != 0u && edit_im_state(ctrl_handle) != rt->im_before_hash; i++) {
            (void)msdk_mmk_send_ctrl_msg(ctrl_handle, MSG_KEYDOWN_HASH, PNULL);
        }
    }
    rt->cur_input_mode = rt->mode_before_hash;
    sms_v2_persist()->input_mode = rt->cur_input_mode;
}

/* Tecla derecha con texto = borrar una letra. La ventana recibe la tecla primero, asi que hay que
 * pasarsela al control; si el control no borro nada, se quita la ultima letra. 0 = no habia texto. */
uint8 sms_v2_edit_backspace(MmiCtrlHandle ctrl_handle, wchar *tmp, uint16 cap) {
    uint16 before = nokia_edit_get_text(ctrl_handle, tmp, cap);
    if (before == 0u) return 0u;
    (void)msdk_mmk_send_ctrl_msg(ctrl_handle, MSG_KEYDOWN_CANCEL, PNULL);
    uint16 after = nokia_edit_get_text(ctrl_handle, tmp, cap);
    if (after >= before) {
        if (before > 1u) msdk_edit_set_string(ctrl_handle, tmp, (uint16)(before - 1u));
        else (void)msdk_edit_clear_all_str(ctrl_handle);
    }
    return 1u;
}

MmiCtrlHandle sms_v2_create_textedit_ctrl(MmiWinId win_id, uint32 ctrl_id, int16 x0, int16 y0, int16 x1, int16 y1,
                                          uint16 max_len, uint16 font, const wchar *init_text, uint16 init_len) {
    return nokia_edit_create(win_id, ctrl_id, x0, y0, x1, y1, max_len, font, init_text, init_len);
}

void sms_v2_set_edit_active(MmiCtrlHandle ctrl_handle, uint8 active) {
    nokia_edit_set_active(ctrl_handle, active);
}

void sms_v2_repaint_edit(MmiCtrlHandle ctrl_handle) {
    nokia_edit_repaint(ctrl_handle);
}

/* =========================================================================
 * Ayudas de diseno v3: avatar con inicial, linea con "..." y chip de fecha
 * ========================================================================= */
Color565 sms_v2_avatar_color(const char *key) {
    uint32 h = 0u;
    while (key && *key) h = (h * 31u) + (uint8)*key++;
    switch (h % 6u) {
        case 0u: return S30_NOKIA_BLUE_565;
        case 1u: return S30_TX_BDR_565;
        case 2u: return S30_OK_565;
        case 3u: return S30_SHABBAT_565;
        case 4u: return S30_ACCENT_DIM565;
        default: return S30_ERR_565;
    }
}

char sms_v2_avatar_initial(const SmsV2ThreadSummary *t) {
    if (!t) return '?';
    if (t->is_orphan_draft) return '+';
    if (t->name_len > 0u) {
        wchar c = t->name[0];
        if (c >= 'a' && c <= 'z') return (char)(c - ('a' - 'A'));
        if (c >= 'A' && c <= 'Z') return (char)c;
        if (c >= '0' && c <= '9') return (char)c;
        if (c == 0x00E1u || c == 0x00C1u) return 'A';
        if (c == 0x00E9u || c == 0x00C9u) return 'E';
        if (c == 0x00EDu || c == 0x00CDu) return 'I';
        if (c == 0x00F3u || c == 0x00D3u) return 'O';
        if (c == 0x00FAu || c == 0x00DAu) return 'U';
        if (c == 0x00F1u || c == 0x00D1u) return 'N';
        return '*'; /* hebreo u otros: simbolo neutro (la fuente ASCII no tiene el glifo) */
    }
    char c = t->raw_num[0];
    if (!c) return '?';
    if ((c >= 'a' && c <= 'z')) return (char)(c - ('a' - 'A'));
    if ((c >= 'A' && c <= 'Z')) return c;
    return '#';
}

static uint16 text_width(const wchar *w, uint16 n, uint16 font) {
    if (n == 0u) return 0u;
    GUISTR_STYLE_T st;
    sdk_SCI_MEMCLR(&st, sizeof(st));
    st.font = (uint32)font;
    MMI_STRING_T m;
    m.wstr_ptr = w;
    m.wstr_len = n;
    m._pad     = 0u;
    return sdk_GUISTR_Width(&st, &m, GUISTR_STATE_V05);
}

/* Copia la parte de 'src' que entra en max_w px; si no entra todo, termina en "..." */
uint16 sms_v2_fit_line(const wchar *src, uint16 len, uint16 font, int16 max_w, wchar *out, uint16 cap) {
    if (!out || cap < 4u) return 0u;
    out[0] = 0u;
    if (!src || len == 0u || max_w <= 0) return 0u;
    static const wchar dots[] = { '.', '.', '.' };
    uint16 lim = (len + 4u > cap) ? (uint16)(cap - 4u) : len;
    uint16 take = lim;
    uint16 full = text_width(src, len, font);
    if (full == 0u) full = (uint16)(len * (font / 2u + 1u)); /* sin medida: aproximar */
    uint8 cut = ((int32)full > max_w || lim < len) ? 1u : 0u;
    if (cut) {
        int32 room = (int32)max_w - text_width(dots, 3u, font);
        uint16 lo = 0u, hi = lim;
        while (lo < hi) { /* la mayor cantidad de letras que entra junto con "..." */
            uint16 mid = (uint16)((lo + hi + 1u) / 2u);
            uint16 w = text_width(src, mid, font);
            if (w == 0u) w = (uint16)(mid * (font / 2u + 1u));
            if ((int32)w <= room) lo = mid;
            else hi = (uint16)(mid - 1u);
        }
        take = lo;
        while (take > 0u && src[take - 1u] == ' ') take--;
    }
    for (uint16 i = 0u; i < take; i++) out[i] = src[i];
    uint16 o = take;
    if (cut) { out[o++] = '.'; out[o++] = '.'; out[o++] = '.'; }
    out[o] = 0u;
    return o;
}

/* Etiqueta del dia para el separador del hilo: "Hoy", "Ayer", "Lun 21/12" o "21/12/25" */
void sms_v2_format_day_label(uint32 ts, char *out, uint32 cap) {
    if (!out || cap < 12u) return;
    uint32 now = sms_v2_now_rtc();
    MMI_TM_T tm;
    sdk_SCI_MEMCLR(&tm, sizeof(tm));
    sdk_Second2Tm(&tm, ts);
    uint32 dn = now / 86400u, dt = ts / 86400u;
    if (dn == dt) { sdk_sprintf(out, "Hoy"); return; }
    if (dn == dt + 1u) { sdk_sprintf(out, "Ayer"); return; }
    MMI_TM_T nt;
    sdk_SCI_MEMCLR(&nt, sizeof(nt));
    sdk_Second2Tm(&nt, now);
    if (dn > dt && dn - dt < 7u) {
        static const char days[7][4] = { "Dom", "Lun", "Mar", "Mie", "Jue", "Vie", "Sab" };
        /* Epoch MOCOR 1980-01-01 fue martes (0 = domingo): no depende de tm_wday */
        sdk_sprintf(out, "%s %02u/%02u", days[(dt + 2u) % 7u], tm.tm_mday, tm.tm_mon);
    } else if (tm.tm_year == nt.tm_year) {
        sdk_sprintf(out, "%02u/%02u", tm.tm_mday, tm.tm_mon);
    } else {
        sdk_sprintf(out, "%02u/%02u/%02u", tm.tm_mday, tm.tm_mon, (unsigned)(tm.tm_year % 100u));
    }
}

void sms_v2_draw_date_chip(const GUI_LCD_DEV_INFO *dev, int16 y, int16 clip_y0, int16 clip_y1, uint32 ts) {
    if (y < clip_y0 || y + 15 > clip_y1) return;
    char lbl[16];
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);
    sms_v2_format_day_label(ts, lbl, sizeof(lbl));
    uint32 n = sdk_strlen(lbl);
    int16 half = (int16)(14 + (int16)n * 3);
    nokia_draw_hline(dev, 14, (int16)(120 - half - 4), (int16)(y + 7), S30_SEP_565);
    nokia_draw_hline(dev, (int16)(120 + half + 4), 226, (int16)(y + 7), S30_SEP_565);
    sms_v2_draw_pill(dev, (int16)(120 - half), y, (int16)(120 + half), (int16)(y + 15),
                     S30_SURFACE_565, S30_SEP_565, lbl, f.meta, S30_SEC_888);
}
