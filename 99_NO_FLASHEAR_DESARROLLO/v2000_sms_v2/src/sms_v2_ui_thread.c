#include "sms_v2.h"

/* =========================================================================
 * Pantalla 2: Conversation Thread Chat View (Nokia Series 30+ 2020-2024)
 * - Initial focus on bottom inline reply box ("Escribir mensaje...")
 * - All previous messages readable inline (full word-wrapped body)
 * - Horizontal separator + L/R speech tails + non-overlapping meta footer
 * - Marquee header + live 160/1 counter + [T9/Abc/abc/ABC/123] via '#'
 * - Smart RSK (1-char delete / Clear / Back) + OK Send + Green Call
 * ========================================================================= */

#define CHAT_VIEW_Y0   UI_BODY_Y0        /* 44 (below 18px StatusBar + 26px Header) */
#define CHAT_VIEW_Y1   231               /* 188px tall viewport */
#define CHAT_VIEW_H    (CHAT_VIEW_Y1 - CHAT_VIEW_Y0 + 1)
#define COMP_BAR_Y0    232               /* 18px status bar: [# Mode] [GSM 160/1] */
#define COMP_EDIT_Y0   250               /* 41px inline reply card (250..290) */
#define COMP_EDIT_Y1   290
#define CHAT_WRAP_W    192               /* 240 - bubble indent - padding */
#define CHAT_MAX_LINES 24u

#define DAY_CHIP_H     20                /* separador de fecha "Hoy / Ayer / Lun 21/12" */
#define OLDER_CHIP_H   26                /* aviso "N mensajes anteriores" arriba de la ventana */

/* Alto de una burbuja (con cache: antes se re-envolvia cada mensaje 3 veces por tecla) */
static int32 measure_msg_height(SmsV2Msg *m, const SmsV2FontSizes *f) {
    uint16 key = (uint16)(f->body | ((uint16)f->meta << 8));
    if (m->h_cache != 0u && m->_pad0 == (uint8)(key ^ (key >> 8))) return (int32)m->h_cache;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 40;
    uint16 n = sms_v2_wstr_wrap(m->body, m->body_len, f->body, CHAT_WRAP_W, rt->meas_ls, rt->meas_ll, CHAT_MAX_LINES);
    int32 line_h = (int32)f->body + 3;
    int32 meta_h = (int32)f->meta + 4;
    int32 h = 6 + ((int32)n * line_h) + meta_h + 9; /* top pad + lines + meta + bubble gap */
    if (m->day_break) h += DAY_CHIP_H;
    m->h_cache = (uint16)h;
    m->_pad0 = (uint8)(key ^ (key >> 8));
    return h;
}

static int32 thread_top_pad(const SmsV2Runtime *rt) {
    return (rt->win_start > 0u) ? (4 + OLDER_CHIP_H) : 4;
}

static int32 thread_total_height(SmsV2Runtime *rt, const SmsV2FontSizes *f) {
    int32 h = thread_top_pad(rt);
    for (uint16 i = 0u; i < rt->msg_count; i++) h += measure_msg_height(&rt->msgs[i], f);
    return h;
}

static int32 thread_msg_top(SmsV2Runtime *rt, int16 idx, const SmsV2FontSizes *f) {
    int32 top = thread_top_pad(rt);
    for (int16 i = 0; i < idx && i < (int16)rt->msg_count; i++) top += measure_msg_height(&rt->msgs[i], f);
    return top;
}

static uint16 get_thread_edit_text(SmsV2Runtime *rt, wchar *buf, uint16 cap) {
    if (!rt) return 0u;
    if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
        MMI_STRING_T str = { PNULL, 0u, 0u };
        msdk_edit_get_string(rt->edit_ctrl_handle, &str);
        if (str.wstr_ptr && str.wstr_len > 0u) {
            uint16 cp = (str.wstr_len < cap) ? str.wstr_len : (uint16)(cap - 1u);
            sdk_SCI_MEMCPY(buf, str.wstr_ptr, (uint32)cp * sizeof(wchar));
            buf[cp] = 0u;
            return cp;
        }
        return 0u;
    }
    uint16 cp = (rt->pending_reply_len < cap) ? rt->pending_reply_len : (uint16)(cap - 1u);
    if (cp > 0u) sdk_SCI_MEMCPY(buf, rt->pending_reply, (uint32)cp * sizeof(wchar));
    buf[cp] = 0u;
    return cp;
}

static void thread_read_cb(void *param) {
    if (!param) return;
    uint32 ok  = *(const uint8 *)param;
    uint32 win = *(const uint32 *)((const uint8 *)param + 0x10u);
    (void)msdk_mmk_send_win_msg(MMI_WIN_ID(win), MSG_SMSV2_READ_DONE, (const void *)ok);
}

static void thread_request_next_body(SmsV2Runtime *rt, uint32 win_id) {
    if (!rt || rt->async_loading || rt->msg_count == 0u) return;
    /* Prioritize currently focused message or scan newest->oldest for incomplete SIM/long body */
    if (rt->msg_focus >= 0 && rt->msg_focus < (int16)rt->msg_count) {
        SmsV2Msg *m = &rt->msgs[rt->msg_focus];
        if (!m->body_full && m->node_ptr && ((uint32)m->node_ptr >> 28) == 8u) {
            rt->async_body_idx = (uint16)rt->msg_focus;
            rt->async_node     = m->node_ptr;
            rt->async_loading  = 1u;
            (void)sdk_SMS_ReadByOrder(m->node_ptr, thread_read_cb, 0u, win_id);
            return;
        }
    }
    for (int32 i = (int32)rt->msg_count - 1; i >= 0; i--) {
        SmsV2Msg *m = &rt->msgs[i];
        if (!m->body_full && m->node_ptr && ((uint32)m->node_ptr >> 28) == 8u) {
            rt->async_body_idx = (uint16)i;
            rt->async_node     = m->node_ptr;
            rt->async_loading  = 1u;
            (void)sdk_SMS_ReadByOrder(m->node_ptr, thread_read_cb, 0u, win_id);
            return;
        }
    }
}

static void draw_thread_header(uint32 win_id, const SmsV2Runtime *rt, const SmsV2FontSizes *f) {
    (void)win_id;
    (void)f;
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };

    const wchar *hdr_title = rt->cur_name_len ? rt->cur_name : PNULL;
    wchar num_w[SMSV2_NUM_MAX];
    uint16 hdr_len = rt->cur_name_len;
    if (!hdr_title || hdr_len == 0u) {
        hdr_len = sms_v2_ascii_to_wstr(rt->cur_raw_num[0] ? rt->cur_raw_num : rt->cur_key, num_w, SMSV2_NUM_MAX);
        hdr_title = num_w;
    }

    uint8 ask = 0u;
    uint8 sim_s = sms_v2_resolve_send_sim(rt->cur_key, &ask);
    uint8 dual_sim = sms_v2_is_dual_sim_active();
    char sbadge[12];
    const char *bp = PNULL;
    if (sim_s == 0xFFu) {
        sdk_sprintf(sbadge, "NoSIM");
        bp = sbadge;
    } else if (dual_sim) {
        if (ask) sdk_sprintf(sbadge, "SIM 1/2");
        else     sdk_sprintf(sbadge, "SIM %u", (unsigned)(sim_s + 1u));
        bp = sbadge;
    }

    sms_v2_draw_header(&dev, hdr_title, hdr_len, (int16)rt->marquee_off_px, bp, (sim_s != 0xFFu && dual_sim) ? 1u : 0u);
}

static void draw_thread_screen_ex(uint32 win_id, uint8 fill_edit_bg) {
    (void)win_id;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;

    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);
    uint8 dual_sim = sms_v2_is_dual_sim_active();

    /* 1. Header with contact name (marquee when scrolling) + SIM pill if dual-SIM */
    draw_thread_header(win_id, rt, &f);

    /* 2. Viewport Background */
    sms_v2_draw_rect(&dev, 0, CHAT_VIEW_Y0, LCD_W - 1, CHAT_VIEW_Y1, S30_BG_565);

    /* Measure total pixel height of messages */
    int32 total_h = thread_total_height(rt, &f);
    rt->thread_total_h = total_h;

    if (rt->msg_count == 0u) {
        static const wchar w_nomsg[] = { 'I','n','i','c','i','a',' ','l','a',' ','c','o','n','v','e','r','s','a','c','i',0x00F3,'n',0 };
        sms_v2_draw_text(&dev, 16, 126, 224, 148, w_nomsg, 22u, f.body, S30_SEC_888, ALIGN_HMIDDLE);
    } else {
        int32 max_scroll = (total_h > CHAT_VIEW_H) ? (total_h - CHAT_VIEW_H) : 0;
        if (rt->thread_scroll_y < 0) rt->thread_scroll_y = 0;
        if (rt->thread_scroll_y > max_scroll) rt->thread_scroll_y = max_scroll;

        int32 y = CHAT_VIEW_Y0 + thread_top_pad(rt) - rt->thread_scroll_y;
        int32 line_h = (int32)f.body + 3;
        int32 meta_h = (int32)f.meta + 4;

        /* Aviso de historial: hay mensajes anteriores fuera de la ventana (Arriba los carga) */
        if (rt->win_start > 0u) {
            int32 cy = CHAT_VIEW_Y0 + 4 - rt->thread_scroll_y;
            if (cy >= CHAT_VIEW_Y0 && cy + 20 <= CHAT_VIEW_Y1) {
                char ob[40];
                sdk_sprintf(ob, "%u mensajes anteriores", (unsigned)rt->win_start);
                sms_v2_draw_pill(&dev, 36, (int16)cy, 204, (int16)(cy + 19), S30_CARD_565,
                                 (rt->msg_focus == 0) ? S30_ACCENT_565 : S30_SEP_565, ob, f.meta, S30_ACCENT_888);
            }
        }

        for (uint16 i = 0u; i < rt->msg_count; i++) {
            SmsV2Msg *m = &rt->msgs[i];
            int32 mh = measure_msg_height(m, &f);
            int32 msg_bottom = y + mh - 1;
            int32 blk_y = y;

            if (m->day_break) {
                sms_v2_draw_date_chip(&dev, (int16)(y + 2), CHAT_VIEW_Y0, CHAT_VIEW_Y1, m->time);
                y += DAY_CHIP_H;
                mh -= DAY_CHIP_H;
            }

            if (msg_bottom >= CHAT_VIEW_Y0 && y <= CHAT_VIEW_Y1) {
                uint8 focused = (rt->msg_focus == (int16)i) ? 1u : 0u;
                uint8 outg = m->is_outgoing;
                int16 bx0 = outg ? 26 : 6;
                int16 bx1 = outg ? 232 : 212;
                int16 card_top = (int16)y;
                int16 sep_y    = (int16)(y + mh - 6);

                int16 draw_y0 = (card_top < CHAT_VIEW_Y0) ? CHAT_VIEW_Y0 : card_top;
                int16 draw_y1 = (sep_y - 1 > CHAT_VIEW_Y1) ? CHAT_VIEW_Y1 : (int16)(sep_y - 1);
                if (draw_y1 >= draw_y0) {
                    Color565 cbg  = focused ? S30_FOCUS_565 : (outg ? S30_TX_565 : S30_RX_565);
                    Color565 cbdr = focused ? S30_ACCENT_565 : (outg ? S30_TX_BDR_565 : S30_RX_BDR_565);
                    if (card_top >= CHAT_VIEW_Y0 && sep_y - 1 <= CHAT_VIEW_Y1) {
                        sms_v2_draw_round_rect(&dev, bx0, draw_y0, bx1, draw_y1, cbg, cbdr);
                    } else {
                        sms_v2_draw_rect(&dev, bx0, draw_y0, bx1, draw_y1, cbg);
                        sms_v2_draw_vline(&dev, bx0, draw_y0, draw_y1, cbdr);
                        sms_v2_draw_vline(&dev, bx1, draw_y0, draw_y1, cbdr);
                    }
                    if (focused) {
                        int16 bar_x = outg ? (int16)(bx1 - 2) : bx0;
                        sms_v2_draw_rect(&dev, bar_x, (int16)(draw_y0 + 1), (int16)(bar_x + 2), (int16)(draw_y1 - 1), S30_ACCENT_565);
                    }
                }

                /* Multi-line word-wrapped full text (never truncated) */
                uint16 *ls = rt->wrap_ls, *ll = rt->wrap_ll;
                uint16 nlines = sms_v2_wstr_wrap(m->body, m->body_len, f.body, CHAT_WRAP_W, ls, ll, CHAT_MAX_LINES);
                int32 ly = y + 4;
                for (uint16 li = 0u; li < nlines; li++) {
                    if (ly + line_h - 1 >= CHAT_VIEW_Y0 && ly <= CHAT_VIEW_Y1) {
                        nokia_draw_text_clipped(&dev, (int16)(bx0 + 7), (int16)ly, (int16)(bx1 - 7), (int16)(ly + line_h),
                                                CHAT_VIEW_Y0, CHAT_VIEW_Y1, &m->body[ls[li]], ll[li],
                                                f.body, S30_WHITE_888, ALIGN_LEFT);
                    }
                    ly += line_h;
                }

                /* Non-overlapping Metadata Footer */
                int32 my = ly + 1;
                if (my + meta_h >= CHAT_VIEW_Y0 && my <= CHAT_VIEW_Y1) {
                    char tbuf[20], meta[40];
                    sms_v2_format_smart_time(m->time, 0u, tbuf, sizeof(tbuf));
                    const char *st_txt = "";
                    Color888 meta_col = S30_SEC_888;
                    if (outg) {
                        if (m->status == 1u)      { st_txt = " ...";  meta_col = S30_ACCENT_888; }
                        else if (m->status == 2u) { st_txt = " Entr"; meta_col = S30_OK_888; }
                        else if (m->status == 3u) { st_txt = " ! Err";meta_col = S30_ERR_888; }
                        else if (m->status == 4u) { st_txt = " Borr"; meta_col = S30_DRAFT_888; }
                        else                      { st_txt = " Env"; }
                    }
                    if (dual_sim) {
                        sdk_sprintf(meta, "%s  S%u%s", tbuf, (unsigned)(m->dual_sys + 1u), st_txt);
                    } else {
                        sdk_sprintf(meta, "%s%s", tbuf, st_txt);
                    }
                    wchar *mw = rt->draw_w;
                    uint16 mlen = sms_v2_ascii_to_wstr(meta, mw, 44u);
                    nokia_draw_text_clipped(&dev, (int16)(bx0 + 7), (int16)my, (int16)(bx1 - 7), (int16)(my + meta_h),
                                            CHAT_VIEW_Y0, CHAT_VIEW_Y1, mw, mlen,
                                            f.meta, meta_col, outg ? ALIGN_RIGHT : ALIGN_LEFT);
                }

                /* Small Nokia speech-tail notch anchored under the bubble corner */
                if (sep_y >= CHAT_VIEW_Y0 && sep_y + 2 <= CHAT_VIEW_Y1) {
                    Color565 tcol = focused ? S30_ACCENT_565 : (outg ? S30_TX_BDR_565 : S30_RX_BDR_565);
                    int16 tx = outg ? (int16)(bx1 - 12) : (int16)(bx0 + 8);
                    sms_v2_draw_rect(&dev, tx, sep_y, (int16)(tx + 4), (int16)(sep_y + 1), tcol);
                    sms_v2_draw_rect(&dev, outg ? (int16)(tx + 2) : tx, (int16)(sep_y + 2),
                                     outg ? (int16)(tx + 4) : (int16)(tx + 2), (int16)(sep_y + 2), tcol);
                }
            }
            y = blk_y + measure_msg_height(m, &f);
        }
        /* Barra de desplazamiento proporcional al hilo COMPLETO (no solo a la ventana) */
        if (rt->tmsg_count > rt->msg_count && rt->msg_count > 0u) {
            int32 avg = total_h / (int32)rt->msg_count;
            int32 full_h = avg * (int32)rt->tmsg_count;
            int32 pos = avg * (int32)rt->win_start + rt->thread_scroll_y;
            sms_v2_draw_scrollbar(&dev, CHAT_VIEW_Y0, CHAT_VIEW_Y1, pos, CHAT_VIEW_H, full_h);
        } else {
            sms_v2_draw_scrollbar(&dev, CHAT_VIEW_Y0, CHAT_VIEW_Y1, rt->thread_scroll_y, CHAT_VIEW_H, total_h);
        }
    }

    /* 3. Bottom Inline Reply Strip + Edit Box (always anchored at bottom) */
    uint8 edit_focused = (rt->msg_focus < 0) ? 1u : 0u;
    uint16 dlen = get_thread_edit_text(rt, rt->scratch_w, SMSV2_MAX_MSG_CHARS);

    uint8 is_ucs2 = 0u;
    uint16 seg_used = 0u, seg_lim = 160u, seg_parts = 1u, seg_rem = 160u;
    sms_v2_count_segments(rt->scratch_w, dlen, &is_ucs2, &seg_used, &seg_lim, &seg_parts, &seg_rem);

    uint8 keep_edit = (!fill_edit_bg && mmi_ctrl_is_valid(rt->edit_ctrl_handle) && dlen > 0u) ? 1u : 0u;
    if (keep_edit) {
        sms_v2_draw_rect(&dev, 0, COMP_BAR_Y0, LCD_W - 1, (int16)(COMP_EDIT_Y0 - 1), S30_HEADER_565);
        sms_v2_draw_rect(&dev, 0, COMP_EDIT_Y0, 9, COMP_EDIT_Y1, S30_HEADER_565);
        sms_v2_draw_rect(&dev, 230, COMP_EDIT_Y0, LCD_W - 1, COMP_EDIT_Y1, S30_HEADER_565);
        sms_v2_draw_rect(&dev, 6, COMP_EDIT_Y0, 233, (int16)(COMP_EDIT_Y0 + 2), S30_CARD_565);
        sms_v2_draw_rect(&dev, 6, (int16)(COMP_EDIT_Y1 - 2), 233, COMP_EDIT_Y1, S30_CARD_565);
    } else {
        sms_v2_draw_rect(&dev, 0, COMP_BAR_Y0, LCD_W - 1, COMP_EDIT_Y1, S30_HEADER_565);
    }
    sms_v2_draw_hline(&dev, 0, LCD_W - 1, COMP_BAR_Y0, edit_focused ? S30_ACCENT_565 : S30_SEP_565);

    /* Left: Input Mode pill [#] | Right: Live counter GSM 160/1 or UCS2 70/1 */
    char mbuf[16];
    sdk_sprintf(mbuf, "#:%s", sms_v2_input_mode_label(rt->cur_input_mode));
    sms_v2_draw_pill(&dev, 6, (int16)(COMP_BAR_Y0 + 1), 62, (int16)(COMP_EDIT_Y0 - 2),
                     edit_focused ? S30_FOCUS_565 : S30_PILL_BG_565,
                     edit_focused ? S30_ACCENT_565 : S30_SEP_565,
                     mbuf, f.meta, edit_focused ? S30_ACCENT_888 : S30_SEC_888);

    /* Pista de dictado: microfono chico = mantener OK */
    if (edit_focused) {
        Color565 mc = S30_SEC_565;
        sms_v2_draw_round_rect(&dev, 70, (int16)(COMP_BAR_Y0 + 3), 76, (int16)(COMP_BAR_Y0 + 11), mc, mc);
        sms_v2_draw_rect(&dev, 68, (int16)(COMP_BAR_Y0 + 10), 78, (int16)(COMP_BAR_Y0 + 11), mc);
        sms_v2_draw_rect(&dev, 72, (int16)(COMP_BAR_Y0 + 12), 74, (int16)(COMP_BAR_Y0 + 15), mc);
    }

    char cbuf[24];
    sdk_sprintf(cbuf, "%s %u/%u", is_ucs2 ? "UCS2" : "GSM", (unsigned)seg_rem, (unsigned)seg_parts);
    sms_v2_draw_ascii(&dev, 92, (int16)(COMP_BAR_Y0 + 2), 232, (int16)(COMP_EDIT_Y0 - 1),
                      cbuf, f.meta, is_ucs2 ? S30_DRAFT_888 : S30_SEC_888, ALIGN_RIGHT);

    /* Input box container */
    if (!keep_edit) {
        sms_v2_draw_round_rect(&dev, 6, COMP_EDIT_Y0, 233, COMP_EDIT_Y1, S30_CARD_565,
                               edit_focused ? S30_ACCENT_565 : S30_SEP_565);
    } else {
        Color565 ebdr = edit_focused ? S30_ACCENT_565 : S30_SEP_565;
        sms_v2_draw_hline(&dev, 7, 232, COMP_EDIT_Y0, ebdr);
        sms_v2_draw_hline(&dev, 7, 232, COMP_EDIT_Y1, ebdr);
        sms_v2_draw_vline(&dev, 6, (int16)(COMP_EDIT_Y0 + 1), (int16)(COMP_EDIT_Y1 - 1), ebdr);
        sms_v2_draw_vline(&dev, 233, (int16)(COMP_EDIT_Y0 + 1), (int16)(COMP_EDIT_Y1 - 1), ebdr);
    }

    if (dlen == 0u) {
        static const wchar w_ph[] = { 'E','s','c','r','i','b','i','r',' ','m','e','n','s','a','j','e','.','.','.',0 };
        sms_v2_draw_text(&dev, 11, (int16)(COMP_EDIT_Y0 + 11), 228, (int16)(COMP_EDIT_Y1 - 8),
                         w_ph, 19u, f.sub, S30_SEC_888, ALIGN_LEFT);
    } else if (!mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
        /* Render live text in headless Unicorn/fallback when native edit ctrl isn't drawing to LCD */
        uint16 show_off = (dlen > 22u) ? (uint16)(dlen - 22u) : 0u;
        sms_v2_draw_text(&dev, 11, (int16)(COMP_EDIT_Y0 + 11), 228, (int16)(COMP_EDIT_Y1 - 8),
                         &rt->scratch_w[show_off], (uint16)(dlen - show_off), f.body, S30_WHITE_888, ALIGN_LEFT);
    } else if (fill_edit_bg) {
        sms_v2_repaint_edit(rt->edit_ctrl_handle);
    }

    /* 4. Context Softkey Bar: LSK Opciones | CSK Enviar/Plantilla/Acciones | RSK Borrar/Atras */
    static const wchar w_lsk[]  = { 'O','p','c','i','o','n','e','s',0 };
    static const wchar w_send[] = { 'E','n','v','i','a','r',0 };
    static const wchar w_tpl[]  = { 'P','l','a','n','t','i','l','l','a',0 };
    static const wchar w_act[]  = { 'A','c','c','i','o','n','e','s',0 };
    static const wchar w_delc[] = { 'B','o','r','r','a','r',0 };
    static const wchar w_back[] = { 'A','t','r',0x00E1,'s',0 };
    const wchar *csk_w = edit_focused ? ((dlen > 0u) ? w_send : w_tpl) : w_act;
    sms_v2_draw_softkeys(&dev, w_lsk, csk_w, (edit_focused && dlen > 0u) ? w_delc : w_back);
    sms_v2_flush_lcd();
}

static void draw_thread_screen(uint32 win_id) {
    draw_thread_screen_ex(win_id, 1u);
}

static void scroll_to_focused_msg(SmsV2Runtime *rt, const SmsV2FontSizes *f) {
    if (!rt) return;
    rt->thread_total_h = thread_total_height(rt, f);
    if (rt->msg_focus < 0 || rt->msg_focus >= (int16)rt->msg_count) {
        int32 max_s = (rt->thread_total_h > CHAT_VIEW_H) ? (rt->thread_total_h - CHAT_VIEW_H) : 0;
        rt->thread_scroll_y = max_s;
        return;
    }
    int32 top = thread_msg_top(rt, rt->msg_focus, f);
    int32 mh = measure_msg_height(&rt->msgs[rt->msg_focus], f);
    if (rt->msg_focus == 0 && rt->win_start > 0u) {
        top = 4; /* que se vea el aviso de "mensajes anteriores" */
        mh += thread_top_pad(rt) - 4;
    }
    if (top < rt->thread_scroll_y) rt->thread_scroll_y = top - 4;
    if (top + mh > rt->thread_scroll_y + CHAT_VIEW_H) {
        if (mh > CHAT_VIEW_H) rt->thread_scroll_y = top - 4;
        else rt->thread_scroll_y = (top + mh) - CHAT_VIEW_H + 4;
    }
    if (rt->thread_scroll_y < 0) rt->thread_scroll_y = 0;
}

static void thread_try_send(uint32 win_id, uint8 chosen_sim) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    uint16 len = get_thread_edit_text(rt, rt->scratch_w2, SMSV2_MAX_MSG_CHARS);
    if (len == 0u) return;

    uint8 sim = chosen_sim;
    if (sim == 0xFFu) {
        uint8 need_ask = 0u;
        sim = sms_v2_resolve_send_sim(rt->cur_key, &need_ask);
        if (sim == 0xFFu) {
            static const wchar t[] = { 'S','i','n',' ','S','I','M',0 };
            static const wchar b[] = { 'N','o',' ','h','a','y',' ','S','I','M',' ','a','c','t','i','v','a',0 };
            sms_v2_open_dialog(DLG_TOAST, t, b, 0u, 0u);
            return;
        }
        if (need_ask) {
            static const wchar t[] = { 'E','l','e','g','i','r',' ','S','I','M',0 };
            sms_v2_open_dialog(DLG_SIM_PICKER, t, PNULL, 0u, win_id);
            return;
        }
    }

    if (sms_v2_dispatch_send(sim, rt->cur_raw_num, rt->scratch_w2, len, 0u)) {
        sms_v2_clear_draft(rt->cur_key);
        rt->pending_reply_len = 0u;
        if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
            msdk_edit_clear_all_str(rt->edit_ctrl_handle);
        }
        rt->msg_focus = -1;
        sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
        SmsV2FontSizes f;
        sms_v2_get_fonts(&f);
        scroll_to_focused_msg(rt, &f);
        draw_thread_screen(win_id);
    }
}

static void create_thread_edit_ctrl(uint32 win_id) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);
    rt->edit_ctrl_handle = sms_v2_create_textedit_ctrl(
        MMI_WIN_ID(win_id), CTRL_SMSV2_THREAD_EDIT, 10, (int16)(COMP_EDIT_Y0 + 3), 229, (int16)(COMP_EDIT_Y1 - 3),
        (uint16)(SMSV2_MAX_MSG_CHARS - 1u), f.body, rt->pending_reply, rt->pending_reply_len);
    if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
        sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
        sms_v2_sync_im_mode_from_ctrl(rt->edit_ctrl_handle, rt);
    }
}

static uint32 thread_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;

    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);

    switch (msg_id) {
        case MSG_OPEN_WINDOW: {
            rt->last_active_win = win_id;
            sms_v2_mark_thread_read(rt->cur_key);
            sms_v2_load_thread(rt->cur_key, rt->cur_raw_num);

            /* Load existing draft into composer */
            SmsV2Draft *dr = sms_v2_find_draft(rt->cur_key);
            if (dr && dr->text_len > 0u) {
                sdk_SCI_MEMCPY(rt->pending_reply, dr->text, (uint32)dr->text_len * sizeof(wchar));
                rt->pending_reply_len = dr->text_len;
            } else {
                rt->pending_reply_len = 0u;
            }

            /* Initial focus straight onto inline bottom composer! */
            rt->msg_focus = -1;
            rt->marquee_off_px = 0u;
            scroll_to_focused_msg(rt, &f);

            create_thread_edit_ctrl(win_id);
            rt->thread_timer_id = msdk_mmk_start_win_timer(MMI_WIN_ID(win_id), 450u, 1u, __FILE__, __LINE__);
            thread_request_next_body(rt, win_id);
            draw_thread_screen(win_id);
            return 1u;
        }

        case MSG_GET_FOCUS:
            rt->last_active_win = win_id;
            sms_v2_lookup_contact_name(rt->cur_raw_num, rt->cur_name, &rt->cur_name_len, 30u);
            if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
                sms_v2_set_edit_active(rt->edit_ctrl_handle, (rt->msg_focus < 0) ? 1u : 0u);
            }
            draw_thread_screen(win_id);
            return 1u;

        case MSG_SMSV2_PB_PICKED: {
            uint8 *dest = (uint8 *)sdk_SCI_ALLOCA(0x1034u, __FILE__, __LINE__);
            if (dest) {
                sdk_SCI_MEMCLR(dest, 0x1034u);
                if (sdk_MMIPB_ExtractToDest(dest, (uint32)param, 0x500u) && dest[2] > 0u) {
                    const char *picked = (const char *)&dest[4];
                    wchar *snip = rt->scratch_w2; /* heap, no pila */
                    sms_v2_format_contact_snippet(picked, snip, 72u);
                    uint16 cur_len = get_thread_edit_text(rt, rt->pending_reply, SMSV2_MAX_MSG_CHARS);
                    if (cur_len > 0u && rt->pending_reply[cur_len - 1u] != ' ' &&
                        rt->pending_reply[cur_len - 1u] != '\n' && cur_len + 1u < SMSV2_MAX_MSG_CHARS) {
                        rt->pending_reply[cur_len++] = ' ';
                    }
                    for (uint16 i = 0u; snip[i] && cur_len + 1u < SMSV2_MAX_MSG_CHARS; i++) {
                        rt->pending_reply[cur_len++] = snip[i];
                    }
                    rt->pending_reply[cur_len] = 0u;
                    rt->pending_reply_len = cur_len;
                    rt->msg_focus = -1;
                    if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
                        msdk_edit_set_string(rt->edit_ctrl_handle, rt->pending_reply, cur_len);
                        sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
                    }
                }
                sdk_SCI_FREE(dest, __FILE__, __LINE__);
            }
            draw_thread_screen(win_id);
            return 1u;
        }

        case MSG_FULL_PAINT:
        case MSG_SMSV2_REFRESH:
        case MSG_SMSV2_CHAT_REFRESH:
            if (msg_id == MSG_SMSV2_REFRESH || msg_id == MSG_SMSV2_CHAT_REFRESH) {
                /* Si se esta leyendo historial, mantener la ventana anclada al mensaje enfocado */
                MMISMS_STATE_T *anchor = (rt->msg_focus >= 0 && rt->msg_focus < (int16)rt->msg_count)
                                         ? rt->msgs[rt->msg_focus].node_ptr : PNULL;
                sms_v2_mark_thread_read(rt->cur_key);
                sms_v2_load_thread_anchor(rt->cur_key, rt->cur_raw_num, anchor);
                if (anchor) {
                    rt->msg_focus = -1;
                    for (uint16 i = 0u; i < rt->msg_count; i++) {
                        if (rt->msgs[i].node_ptr == anchor) { rt->msg_focus = (int16)i; break; }
                    }
                    if (rt->msg_focus < 0) sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
                }
                scroll_to_focused_msg(rt, &f);
                thread_request_next_body(rt, win_id);
            }
            draw_thread_screen(win_id);
            return 1u;

        case MSG_EDIT_UPDATE:
        case MSG_EDIT_IMSYNC:
            rt->pending_reply_len = get_thread_edit_text(rt, rt->pending_reply, SMSV2_MAX_MSG_CHARS);
            sms_v2_sync_im_mode_from_ctrl(rt->edit_ctrl_handle, rt);
            draw_thread_screen_ex(win_id, 0u);
            return 1u;

        case MSG_SMSV2_READ_DONE: {
            rt->async_loading = 0u;
            /* La ventana pudo moverse mientras ReadByOrder trabajaba: buscar por nodo */
            rt->async_body_idx = 0xFFFFu;
            for (uint16 i = 0u; i < rt->msg_count && rt->async_node; i++) {
                if (rt->msgs[i].node_ptr == rt->async_node) { rt->async_body_idx = i; break; }
            }
            rt->async_node = PNULL;
            if ((uint32)param && rt->async_body_idx < rt->msg_count) {
                uint8 *blk = (uint8 *)sdk_SCI_ALLOCA(0x728u + 2048u, __FILE__, __LINE__);
                if (blk) {
                    sdk_SCI_MEMCLR(blk, 0x728u + 2048u);
                    wchar *w = (wchar *)(blk + 0x728u);
                    uint16 n = 0u;
                    sdk_SMS_GetReadContent(blk);
                    sdk_SMS_ExtractReadBody(blk, w, &n);
                    if (n >= SMSV2_MAX_MSG_CHARS) n = (uint16)(SMSV2_MAX_MSG_CHARS - 1u);
                    if (n > 0u) {
                        SmsV2Msg *m = &rt->msgs[rt->async_body_idx];
                        sdk_SCI_MEMCPY(m->body, w, (uint32)n * sizeof(wchar));
                        m->body[n] = 0u;
                        m->body_len = n;
                        m->h_cache = 0u;
                    }
                    rt->msgs[rt->async_body_idx].body_full = 1u;
                    sdk_SCI_FREE(blk, __FILE__, __LINE__);
                }
            } else if (rt->async_body_idx < rt->msg_count) {
                rt->msgs[rt->async_body_idx].body_full = 1u;
            }
            thread_request_next_body(rt, win_id);
            scroll_to_focused_msg(rt, &f);
            draw_thread_screen(win_id);
            return 1u;
        }

        case MSG_SMSV2_SEND_DONE:
            sms_v2_load_thread(rt->cur_key, rt->cur_raw_num);
            scroll_to_focused_msg(rt, &f);
            thread_request_next_body(rt, win_id);
            draw_thread_screen(win_id);
            return 1u;

        case MSG_SMSV2_SIM_PICKED:
            thread_try_send(win_id, (uint8)(uint32)param);
            return 1u;

        case MSG_KEYLONG_WEB:
            /* Mantener la tecla central = dictar por voz */
            sms_v2_open_voice(0u);
            return 1u;

        case MSG_SMSV2_VOICE_TEXT: {
            /* Insertar el texto dictado al final de la respuesta */
            uint16 cur_len = get_thread_edit_text(rt, rt->pending_reply, SMSV2_MAX_MSG_CHARS);
            if (cur_len > 0u && rt->pending_reply[cur_len - 1u] != ' ' && cur_len + 1u < SMSV2_MAX_MSG_CHARS) {
                rt->pending_reply[cur_len++] = ' ';
            }
            for (uint16 i = 0u; i < rt->voice_text_len && cur_len + 1u < SMSV2_MAX_MSG_CHARS; i++) {
                rt->pending_reply[cur_len++] = rt->voice_text[i];
            }
            rt->pending_reply[cur_len] = 0u;
            rt->pending_reply_len = cur_len;
            rt->msg_focus = -1;
            if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
                msdk_edit_set_string(rt->edit_ctrl_handle, rt->pending_reply, cur_len);
                sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
            }
            scroll_to_focused_msg(rt, &f);
            draw_thread_screen(win_id);
            return 1u;
        }

        case MSG_TIMER:
            if (param && *(const uint8 *)param == rt->thread_timer_id) {
                if (rt->cur_name_len > 14u || sdk_strlen(rt->cur_raw_num) > 14u) {
                    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
                    GUI_RECT_T hr = { 0, UI_HDR_Y0, LCD_W - 1, UI_HDR_Y0 + UI_HDR_H - 1 };
                    rt->marquee_off_px = (uint16)((rt->marquee_off_px + 6u) % 96u);
                    draw_thread_header(win_id, rt, &f);
                    msdk_store_update_rect(&dev, hr);
                }
                return 1u;
            }
            break;

        case MSG_CLOSE_WINDOW: {
            if (rt->thread_timer_id) {
                msdk_mmk_stop_timer(rt->thread_timer_id);
                rt->thread_timer_id = 0u;
            }
            uint16 len = get_thread_edit_text(rt, rt->scratch_w2, SMSV2_MAX_MSG_CHARS);
            if (sms_v2_persist()->auto_draft) {
                sms_v2_save_draft(rt->cur_key, rt->cur_raw_num, rt->scratch_w2, len);
            }
            rt->edit_ctrl_handle = MMI_CTRL_HANDLE_NULL;
            rt->async_loading = 0u;
            if (msdk_mmk_is_open_win(WIN_ID_SMSV2_LIST)) {
                msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_REFRESH, PNULL, 0u);
            }
            return 1u;
        }

        case MSG_KEYDOWN_UP:
        case MSG_KEYREPEAT_UP:
            if (rt->msg_focus < 0) {
                if (rt->msg_count > 0u) {
                    rt->msg_focus = (int16)(rt->msg_count - 1u);
                    sms_v2_set_edit_active(rt->edit_ctrl_handle, 0u);
                    scroll_to_focused_msg(rt, &f);
                    draw_thread_screen(win_id);
                }
                return 1u;
            } else {
                /* Scroll within tall message before moving up */
                int32 top = thread_msg_top(rt, rt->msg_focus, &f);
                if (top < rt->thread_scroll_y) {
                    rt->thread_scroll_y -= 44;
                    if (rt->thread_scroll_y < top - 4) rt->thread_scroll_y = top - 4;
                } else if (rt->msg_focus > 0) {
                    rt->msg_focus--;
                    scroll_to_focused_msg(rt, &f);
                } else if (rt->win_start > 0u) {
                    /* Primer mensaje de la ventana: cargar la pagina anterior del historial */
                    int16 shift = sms_v2_thread_page(-1);
                    if (shift > 0) {
                        rt->msg_focus = (int16)(shift - 1);
                        if (rt->msg_focus < 0) rt->msg_focus = 0;
                        scroll_to_focused_msg(rt, &f);
                        thread_request_next_body(rt, win_id);
                    }
                }
                draw_thread_screen(win_id);
                return 1u;
            }

        case MSG_KEYDOWN_DOWN:
        case MSG_KEYREPEAT_DOWN:
            if (rt->msg_focus >= 0) {
                int32 top = thread_msg_top(rt, rt->msg_focus, &f);
                int32 mh = measure_msg_height(&rt->msgs[rt->msg_focus], &f);
                if (top + mh > rt->thread_scroll_y + CHAT_VIEW_H) {
                    rt->thread_scroll_y += 44;
                    if (rt->thread_scroll_y > top + mh - CHAT_VIEW_H + 4) {
                        rt->thread_scroll_y = top + mh - CHAT_VIEW_H + 4;
                    }
                } else if (rt->msg_focus + 1 < (int16)rt->msg_count) {
                    rt->msg_focus++;
                    scroll_to_focused_msg(rt, &f);
                } else if ((uint16)(rt->win_start + rt->msg_count) < rt->tmsg_count) {
                    /* Ultimo de la ventana pero hay mas nuevos: pagina siguiente */
                    int16 shift = sms_v2_thread_page(1);
                    if (shift < 0) {
                        rt->msg_focus = (int16)(rt->msg_focus + shift + 1);
                        if (rt->msg_focus >= (int16)rt->msg_count) rt->msg_focus = (int16)(rt->msg_count - 1u);
                        scroll_to_focused_msg(rt, &f);
                        thread_request_next_body(rt, win_id);
                    }
                } else {
                    rt->msg_focus = -1;
                    scroll_to_focused_msg(rt, &f);
                    sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
                }
                draw_thread_screen(win_id);
                return 1u;
            }
            return 1u;

        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_MIDSK:
            if (rt->msg_focus < 0) {
                uint16 dlen = get_thread_edit_text(rt, rt->scratch_w2, SMSV2_MAX_MSG_CHARS);
                if (dlen > 0u) {
                    thread_try_send(win_id, 0xFFu);
                } else {
                    rt->opt_return_src = OPT_SRC_THREAD_INPUT;
                    sms_v2_open_options(OPT_SRC_TEMPLATES);
                }
            } else {
                sms_v2_open_options(OPT_SRC_THREAD_MSG);
            }
            return 1u;

        case MSG_KEYDOWN_OK:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
            sms_v2_open_options((rt->msg_focus < 0) ? OPT_SRC_THREAD_INPUT : OPT_SRC_THREAD_MSG);
            return 1u;

        case MSG_KEYDOWN_CANCEL:
        case MSG_KEYREPEAT_CANCEL:
        case MSG_NOTIFY_CANCEL: {
            uint16 dlen = get_thread_edit_text(rt, rt->scratch_w2, SMSV2_MAX_MSG_CHARS);
            if (rt->msg_focus < 0 && !mmi_ctrl_is_valid(rt->edit_ctrl_handle) && dlen > 0u) {
                if (rt->pending_reply_len > 0u) rt->pending_reply_len--;
                draw_thread_screen_ex(win_id, 0u);
                return 1u;
            }
            if (msg_id == MSG_KEYREPEAT_CANCEL) return 1u;
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;
        }

        case MSG_KEYLONG_CANCEL:
            if (rt->msg_focus < 0) {
                rt->pending_reply_len = 0u;
                if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
                    msdk_edit_clear_all_str(rt->edit_ctrl_handle);
                }
                draw_thread_screen(win_id);
                return 1u;
            }
            return 1u;

        case MSG_KEYDOWN_HASH:
            if (rt->msg_focus < 0) {
                rt->cur_input_mode = (uint8)((rt->cur_input_mode + 1u) % 5u);
                sms_v2_sync_im_mode_from_ctrl(rt->edit_ctrl_handle, rt);
                sms_v2_persist()->input_mode = rt->cur_input_mode;
                draw_thread_screen_ex(win_id, 0u);
                return 1u;
            }
            break;

        case MSG_KEYDOWN_GREEN: {
            uint8 sim = 0u;
            uint8 ask = 0u;
            sim = sms_v2_resolve_send_sim(rt->cur_key, &ask);
            if (sim > 1u) sim = sdk_IsSimOk(0u) ? 0u : 1u;
            if (rt->cur_raw_num[0] && !sms_v2_is_alnum_sender(rt->cur_raw_num) && sdk_IsSimOk(sim)) {
                sdk_MakeCall(sim, (const uint8 *)rt->cur_raw_num, (uint16)sdk_strlen(rt->cur_raw_num), 0u, 0u, 0u, 0u, 0u);
            }
            return 1u;
        }

        default:
            /* Ergonomic Nokia UX: typing any digit/star while reading older messages jumps down to reply box */
            if (rt->msg_focus >= 0 && ((msg_id >= MSG_KEYDOWN_1 && msg_id <= MSG_KEYDOWN_9) ||
                                       msg_id == MSG_KEYDOWN_0 || msg_id == MSG_KEYDOWN_STAR)) {
                rt->msg_focus = -1;
                scroll_to_focused_msg(rt, &f);
                if (mmi_ctrl_is_valid(rt->edit_ctrl_handle)) {
                    sms_v2_set_edit_active(rt->edit_ctrl_handle, 1u);
                    msdk_mmk_send_ctrl_msg(rt->edit_ctrl_handle, msg_id, param);
                }
                draw_thread_screen(win_id);
                return 1u;
            }
            break;
    }
    return 0u;
}

void sms_v2_open_thread(const char *key, const char *raw_num) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    rt->pb_pick_mode = 0u;
    /* La carga real ocurre en MSG_OPEN_WINDOW / MSG_SMSV2_REFRESH (antes se indexaba dos veces) */
    {
        uint32 i = 0u;
        while (key && key[i] && i + 1u < SMSV2_KEY_MAX) { rt->cur_key[i] = key[i]; i++; }
        rt->cur_key[i] = '\0';
        i = 0u;
        while (raw_num && raw_num[i] && i + 1u < SMSV2_NUM_MAX) { rt->cur_raw_num[i] = raw_num[i]; i++; }
        rt->cur_raw_num[i] = '\0';
    }
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
        msdk_mmk_send_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_REFRESH, PNULL);
        return;
    }
    static const uint32 thr_win_tab[] = {
        WIN_TAG_FUNC, (uint32)thread_win_proc,
        WIN_TAG_ID,   WIN_SMSV2_THREAD,
        WIN_TAG_END
    };
    (void)msdk_mmk_create_win(thr_win_tab, 0u);
}
