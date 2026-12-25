#include "sms_v2.h"

/* =========================================================================
 * Pantalla 1: Conversation Thread List (Nokia Series 30+ 2020-2024 Style)
 * Includes: "+ Nuevo mensaje", Unread left 3px accent bar + bold + (n),
 * smart date, [Borrador] amber tag, ! fail icon, [1]/[2] SIM badge,
 * Multi-delete selection mode, Inline Search filter, Discreet Classic option.
 * ========================================================================= */

static void list_sync_scroll(SmsV2Runtime *rt) {
    if (!rt) return;
    if (rt->list_sel <= 0) {
        rt->list_scroll = 0;
        return;
    }
    int16 cap;
    if (rt->search_mode || rt->multi_del_mode) {
        cap = 5;
    } else {
        cap = (rt->list_scroll == 0) ? 5 : 5;
    }
    if (rt->list_sel < rt->list_scroll) rt->list_scroll = rt->list_sel;
    if (rt->list_sel >= rt->list_scroll + cap) rt->list_scroll = (int16)(rt->list_sel - cap + 1);
}

static void draw_list_screen(uint32 win_id) {
    if (sms_v2_is_covered(win_id)) return;
    (void)win_id;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;

    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    SmsV2FontSizes f;
    sms_v2_get_fonts(&f);
    uint8 dual_sim = sms_v2_is_dual_sim_active();

    /* Clear body area below native 18px StatusBar */
    sms_v2_draw_rect(&dev, 0, UI_BODY_Y0, LCD_W - 1, UI_BODY_Y1, S30_BG_565);

    /* Count unread threads for header pill */
    uint16 total_unread = 0u;
    for (uint16 i = 0u; i < rt->list_count; i++) {
        total_unread = (uint16)(total_unread + SMSV2_LT(rt, i).unread_cnt);
    }

    static const wchar w_title_norm[] = { 'M','e','n','s','a','j','e','s',0 };
    static const wchar w_title_del[]  = { 'E','l','i','m','i','n','a','r',' ','h','i','l','o','s',0 };
    static const wchar w_title_srch[] = { 'B','u','s','c','a','r',0 };

    char rbadge[16];
    if (rt->multi_del_mode) {
        uint16 sc = 0u;
        for (uint16 i = 0u; i < rt->list_count; i++) if (SMSV2_LT(rt, i).selected) sc++;
        sdk_sprintf(rbadge, "Sel:%u", (unsigned)sc);
    } else if (rt->search_mode) {
        sdk_sprintf(rbadge, rt->search_123 ? "#:123" : "#:Abc");
    } else if (total_unread > 0u) {
        sdk_sprintf(rbadge, "%u", (unsigned)total_unread);
    } else {
        uint16 u = 0u, mx = 1500u;
        sms_v2_get_me_usage(&u, &mx);
        sdk_sprintf(rbadge, "%u", (unsigned)u);
    }

    if (rt->multi_del_mode) {
        sms_v2_draw_header(&dev, w_title_del, 14u, 0, rbadge, 1u);
    } else if (rt->search_mode) {
        sms_v2_draw_header(&dev, w_title_srch, 6u, 0, rbadge, 1u);
    } else {
        sms_v2_draw_header(&dev, w_title_norm, 8u, 0, rbadge, (total_unread > 0u) ? 1u : 0u);
    }

    int16 cur_y = UI_BODY_Y0;

    /* Inline Search Bar in search_mode OR "+ Nuevo mensaje" card at scroll==0 */
    if (rt->search_mode) {
        sms_v2_draw_round_rect(&dev, 6, (int16)(cur_y + 2), 233, (int16)(cur_y + 28), S30_CARD_565, S30_ACCENT_565);
        if (rt->search_len > 0u) {
            wchar sbuf[26];
            uint16 ql = (rt->search_len < 20u) ? rt->search_len : 20u;
            sdk_SCI_MEMCPY(sbuf, rt->search_query, (uint32)ql * sizeof(wchar));
            sbuf[ql] = '_';
            sms_v2_draw_text(&dev, 12, (int16)(cur_y + 6), 226, (int16)(cur_y + 24), sbuf, (uint16)(ql + 1u), f.sub, S30_WHITE_888, ALIGN_LEFT);
        } else {
            static const wchar w_sh[] = { 'E','s','c','r','i','b','e',' ','p','a','r','a',' ','b','u','s','c','a','r','.','.','.',0 };
            sms_v2_draw_text(&dev, 12, (int16)(cur_y + 6), 226, (int16)(cur_y + 24), w_sh, 22u, f.sub, S30_SEC_888, ALIGN_LEFT);
        }
        cur_y += 32;
    } else if (!rt->multi_del_mode && rt->list_scroll == 0) {
        uint8 new_sel = (rt->list_sel == -1) ? 1u : 0u;
        nokia_draw_card(&dev, 4, (int16)(cur_y + 2), 233, (int16)(cur_y + 33),
                        new_sel, COLOR565_RAW(0u), COLOR565_RAW(0u), 1u);
        /* '+' Nokia Blue rounded chip with geometric white cross */
        sms_v2_draw_round_rect(&dev, 10, (int16)(cur_y + 8), 28, (int16)(cur_y + 26), S30_NOKIA_BLUE_565, S30_ACCENT_565);
        sms_v2_draw_rect(&dev, 15, (int16)(cur_y + 16), 23, (int16)(cur_y + 18), S30_WHITE_565);
        sms_v2_draw_rect(&dev, 18, (int16)(cur_y + 13), 20, (int16)(cur_y + 21), S30_WHITE_565);
        static const wchar w_new[] = { 'N','u','e','v','o',' ','m','e','n','s','a','j','e',0 };
        sms_v2_draw_text(&dev, 36, (int16)(cur_y + 9), 224, (int16)(cur_y + 26), w_new, 13u, f.body, S30_WHITE_888, ALIGN_LEFT);
        cur_y += 36;
    }

    /* Empty state if no threads */
    if (rt->list_count == 0u) {
        if (rt->search_mode && rt->search_len > 0u) {
            static const wchar w_nf1[] = { 'S','i','n',' ','r','e','s','u','l','t','a','d','o','s',0 };
            static const wchar w_nf2[] = { '#',' ','c','a','m','b','i','a',' ','A','b','c','/','1','2','3',0 };
            sms_v2_draw_text(&dev, 12, 146, 228, 166, w_nf1, 14u, f.body, S30_OFFWHITE_888, ALIGN_HMIDDLE);
            sms_v2_draw_text(&dev, 12, 170, 228, 188, w_nf2, 16u, f.sub, S30_ACCENT_888, ALIGN_HMIDDLE);
        } else {
            /* Minimalist geometric Nokia bubble illustration */
            sms_v2_draw_round_rect(&dev, 98, 118, 142, 146, S30_CARD_HI_565, S30_ACCENT_565);
            sms_v2_draw_rect(&dev, 106, 126, 134, 128, S30_ACCENT_565);
            sms_v2_draw_rect(&dev, 106, 132, 126, 134, S30_SEP_565);
            sms_v2_draw_rect(&dev, 108, 147, 113, 150, S30_ACCENT_565);
            static const wchar w_empty1[] = { 'N','o',' ','h','a','y',' ','m','e','n','s','a','j','e','s',0 };
            static const wchar w_empty2[] = { 'P','u','l','s','a',' ','N','u','e','v','o',' ','p','a','r','a',' ','e','s','c','r','i','b','i','r',0 };
            sms_v2_draw_text(&dev, 12, 164, 228, 184, w_empty1, 15u, f.body, S30_OFFWHITE_888, ALIGN_HMIDDLE);
            sms_v2_draw_text(&dev, 12, 188, 228, 206, w_empty2, 25u, f.sub, S30_ACCENT_888, ALIGN_HMIDDLE);
        }
    } else {
        int16 start_idx = rt->list_scroll;
        if (start_idx < 0) start_idx = 0;
        for (uint16 i = (uint16)start_idx; i < rt->list_count && cur_y + UI_ROW_H <= UI_BODY_Y1 + 1; i++) {
            SmsV2ThreadSummary *t = &SMSV2_LT(rt, i);
            sms_v2_thread_resolve(t); /* nombre + vista previa en diferido, solo filas visibles */
            uint8 focused = (rt->list_sel == (int16)i) ? 1u : 0u;
            uint8 unread  = (t->unread_cnt > 0u) ? 1u : 0u;

            Color565 bg = focused ? S30_FOCUS_565 : S30_BG_565;
            sms_v2_draw_rect(&dev, 0, cur_y, LCD_W - 6, (int16)(cur_y + UI_ROW_H - 1), bg);
            if (focused) {
                sms_v2_draw_rect(&dev, 0, (int16)(cur_y + 1), 2, (int16)(cur_y + UI_ROW_H - 2), S30_ACCENT_565);
                sms_v2_draw_hline(&dev, 0, LCD_W - 6, (int16)(cur_y + UI_ROW_H - 1), S30_ACCENT_565);
            } else {
                sms_v2_draw_hline(&dev, 44, LCD_W - 7, (int16)(cur_y + UI_ROW_H - 1), S30_SEP_565);
            }

            /* Avatar con inicial (o casilla en modo borrar varios) */
            int16 ax0 = 7, ay0 = (int16)(cur_y + 7), ax1 = 35, ay1 = (int16)(cur_y + 34);
            if (rt->multi_del_mode) {
                sms_v2_draw_round_rect(&dev, 13, (int16)(cur_y + 13), 29, (int16)(cur_y + 29),
                                       t->selected ? S30_NOKIA_BLUE_565 : S30_CARD_565,
                                       t->selected ? S30_ACCENT_565 : S30_SEC_565);
                if (t->selected) {
                    sms_v2_draw_rect(&dev, 17, (int16)(cur_y + 17), 25, (int16)(cur_y + 25), S30_WHITE_565);
                }
            } else {
                char ini[2];
                Color565 av_bg = sms_v2_avatar_color(t->key);
                ini[0] = sms_v2_avatar_initial(t);
                ini[1] = '\0';
                if (t->is_orphan_draft) av_bg = S30_DRAFT_565;
                sms_v2_draw_round_rect(&dev, ax0, ay0, ax1, ay1, av_bg, unread ? S30_ACCENT_565 : av_bg);
                sms_v2_draw_ascii(&dev, ax0, (int16)(ay0 + 5), ax1, (int16)(ay1 - 3), ini, f.body, S30_WHITE_888, ALIGN_HMIDDLE);
            }
            int16 text_x = 42;

            /* Linea 1: nombre/numero (+ no leidos) | fecha inteligente */
            char tstr[16];
            sms_v2_format_smart_time(t->last_time, 1u, tstr, sizeof(tstr));
            sms_v2_draw_ascii(&dev, 168, (int16)(cur_y + 5), 231, (int16)(cur_y + 20), tstr, f.meta,
                              unread ? S30_ACCENT_888 : S30_SEC_888, ALIGN_RIGHT);

            wchar *line1 = rt->scratch_w; /* heap */
            uint16 l1_len = 0u;
            if (t->is_orphan_draft) {
                static const wchar w_nodest[] = { 'S','i','n',' ','d','e','s','t','i','n','a','t','a','r','i','o',0 };
                sdk_SCI_MEMCPY(line1, w_nodest, 16u * sizeof(wchar));
                l1_len = 16u;
            } else if (t->name_len > 0u) {
                uint16 cp = (t->name_len < 30u) ? t->name_len : 30u;
                sdk_SCI_MEMCPY(line1, t->name, (uint32)cp * sizeof(wchar));
                l1_len = cp;
            } else {
                l1_len = sms_v2_ascii_to_wstr(t->raw_num[0] ? t->raw_num : "Desconocido", line1, 30u);
            }
            wchar *fit1 = rt->draw_w; /* heap */
            uint16 f1_len = sms_v2_fit_line(line1, l1_len, f.body, (int16)(!unread ? 126 : (t->unread_cnt > 9u) ? 98 : (t->unread_cnt > 1u) ? 105 : 112), fit1, 40u);
            Color888 name_col = (unread || focused) ? S30_WHITE_888 : S30_OFFWHITE_888;
            sms_v2_draw_text(&dev, text_x, (int16)(cur_y + 4), 166, (int16)(cur_y + 21), fit1, f1_len, f.body, name_col, ALIGN_LEFT);
            if (unread) {
                char ubuf[8];
                sdk_sprintf(ubuf, "%u", (unsigned)(t->unread_cnt > 99u ? 99u : t->unread_cnt));
                int16 bx1 = 166, bx0 = (int16)(bx1 - ((t->unread_cnt > 9u) ? 22 : 15));
                if (t->unread_cnt > 1u) {
                    sms_v2_draw_pill(&dev, bx0, (int16)(cur_y + 5), bx1, (int16)(cur_y + 19),
                                     S30_NOKIA_BLUE_565, S30_ACCENT_565, ubuf, f.meta, S30_WHITE_888);
                } else {
                    sms_v2_draw_round_rect(&dev, (int16)(bx1 - 7), (int16)(cur_y + 9), bx1, (int16)(cur_y + 16),
                                           S30_ACCENT_565, S30_ACCENT_565);
                }
            }

            /* Linea 2: estado (! / Borrador) + vista previa con "..." | SIM si hay 2 */
            int16 prev_x = text_x;
            if (t->has_failed) {
                sms_v2_draw_round_rect(&dev, prev_x, (int16)(cur_y + 23), (int16)(prev_x + 11), (int16)(cur_y + 35), S30_ERR_565, S30_ERR_565);
                sms_v2_draw_ascii(&dev, prev_x, (int16)(cur_y + 23), (int16)(prev_x + 11), (int16)(cur_y + 35), "!", f.meta, S30_WHITE_888, ALIGN_HMIDDLE);
                prev_x += 14;
            }
            if (t->has_draft) {
                static const wchar w_drf[] = { 'B','o','r','r',':',' ',0 };
                sms_v2_draw_text(&dev, prev_x, (int16)(cur_y + 22), (int16)(prev_x + 38), (int16)(cur_y + 38),
                                 w_drf, 6u, f.sub, S30_DRAFT_888, ALIGN_LEFT);
                prev_x += 38;
            } else if (t->last_mo_mt >= MMISMS_MO_SEND_FAIL && !t->is_orphan_draft) {
                static const wchar w_you[] = { 'T',0x00FA,':',' ',0 };
                sms_v2_draw_text(&dev, prev_x, (int16)(cur_y + 22), (int16)(prev_x + 26), (int16)(cur_y + 38),
                                 w_you, 4u, f.sub, S30_SEC_888, ALIGN_LEFT);
                prev_x += 24;
            }

            int16 prev_x1 = (dual_sim && !t->is_orphan_draft) ? 206 : 231;
            if (t->preview_len > 0u && prev_x < prev_x1) {
                wchar *fit2 = rt->scratch_w2; /* heap */
                uint16 f2_len = sms_v2_fit_line(t->preview, t->preview_len, f.sub, (int16)(prev_x1 - prev_x), fit2, 32u);
                sms_v2_draw_text(&dev, prev_x, (int16)(cur_y + 22), prev_x1, (int16)(cur_y + 38),
                                 fit2, f2_len, f.sub,
                                 unread ? S30_OFFWHITE_888 : S30_SEC_888, ALIGN_LEFT);
            }

            if (dual_sim && !t->is_orphan_draft) {
                char sim_b[6];
                sdk_sprintf(sim_b, "S%u", (unsigned)(t->last_sim + 1u));
                sms_v2_draw_pill(&dev, 209, (int16)(cur_y + 22), 231, (int16)(cur_y + 36),
                                 S30_PILL_BG_565, S30_SEP_565, sim_b, f.meta, S30_SEC_888);
            }

            cur_y += UI_ROW_H;
        }
        if (rt->threads_dropped > 0u && cur_y + 18 <= UI_BODY_Y1) {
            char db[40];
            sdk_sprintf(db, "+%u conversaciones sin mostrar", (unsigned)rt->threads_dropped);
            sms_v2_draw_ascii(&dev, 8, (int16)(cur_y + 3), 231, (int16)(cur_y + 17), db, f.meta, S30_DRAFT_888, ALIGN_HMIDDLE);
        }
    }

    int32 vis_rows = 5;
    sms_v2_draw_scrollbar(&dev, UI_BODY_Y0, UI_BODY_Y1, rt->list_scroll, vis_rows, (int32)rt->list_count + (rt->multi_del_mode || rt->search_mode ? 0 : 1));

    /* Context-sensitive Nokia S30+ Softkeys */
    if (rt->multi_del_mode) {
        static const wchar w_lsk_d[] = { 'T','o','d','o','s',0 };
        static const wchar w_csk_d[] = { 'M','a','r','c','a','r',0 };
        static const wchar w_rsk_d[] = { 'B','o','r','r','a','r',0 };
        sms_v2_draw_softkeys(&dev, w_lsk_d, w_csk_d, w_rsk_d);
    } else if (rt->search_mode) {
        static const wchar w_lsk_s[] = { 'O','p','c','i','o','n','e','s',0 };
        static const wchar w_csk_s[] = { 'A','b','r','i','r',0 };
        static const wchar w_rsk_s[] = { 'B','o','r','r','a','r',0 };
        static const wchar w_rsk_c[] = { 'C','e','r','r','a','r',0 };
        sms_v2_draw_softkeys(&dev, w_lsk_s, w_csk_s, (rt->search_len > 0u) ? w_rsk_s : w_rsk_c);
    } else {
        static const wchar w_lsk[]      = { 'O','p','c','i','o','n','e','s',0 };
        static const wchar w_csk_new[]  = { 'N','u','e','v','o',0 };
        static const wchar w_csk_open[] = { 'A','b','r','i','r',0 };
        static const wchar w_rsk[]      = { 'A','t','r',0x00E1,'s',0 };
        sms_v2_draw_softkeys(&dev, w_lsk, (rt->list_sel < 0) ? w_csk_new : w_csk_open, w_rsk);
    }
    sms_v2_flush_lcd();
}

static void list_move_cursor(int16 delta) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    int16 min_sel = (rt->multi_del_mode || rt->search_mode) ? (rt->list_count > 0u ? 0 : -1) : -1;
    int16 max_sel = (int16)rt->list_count - 1;
    if (max_sel < min_sel) max_sel = min_sel;

    int16 nxt = (int16)(rt->list_sel + delta);
    if (nxt < min_sel) nxt = max_sel;
    else if (nxt > max_sel) nxt = min_sel;
    rt->list_sel = nxt;
    list_sync_scroll(rt);
}

static void list_commit_search_tap(SmsV2Runtime *rt) {
    if (!rt) return;
    if (rt->list_timer_id) {
        msdk_mmk_stop_timer(rt->list_timer_id);
        rt->list_timer_id = 0u;
    }
    rt->search_pending = 0u;
    rt->search_tap_key = 0u;
    rt->search_tap_idx = 0u;
}

static const char *search_keypad_map(uint8 key_idx) {
    switch (key_idx) {
        case 0:  return " 0";
        case 1:  return ".1";
        case 2:  return "abc2";
        case 3:  return "def3";
        case 4:  return "ghi4";
        case 5:  return "jkl5";
        case 6:  return "mno\xF1" "6";
        case 7:  return "pqrs7";
        case 8:  return "tuv8";
        case 9:  return "wxyz9";
        default: return "";
    }
}

static uint32 list_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    (void)param;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;

    switch (msg_id) {
        case MSG_OPEN_WINDOW:
            rt->last_active_win = win_id;
            sms_v2_rebuild_threads();
            draw_list_screen(win_id);
            return 1u;

        case MSG_GET_FOCUS:
            rt->last_active_win = win_id;
            if (!rt->multi_del_mode) sms_v2_rebuild_threads();
            draw_list_screen(win_id);
            return 1u;

        case MSG_FULL_PAINT:
        case MSG_SMSV2_REFRESH:
        case MSG_SMSV2_CHAT_REFRESH:
            /* Eligiendo conversaciones para borrar: no reordenar bajo el dedo ni perder las marcas
             * porque entro un SMS. Se rearma al salir de ese modo. */
            if ((msg_id == MSG_SMSV2_REFRESH || msg_id == MSG_SMSV2_CHAT_REFRESH) && !rt->multi_del_mode) {
                sms_v2_rebuild_threads();
            }
            /* Con un aviso de Stock encima no dibujar: al volver el foco se repinta */
            if (msg_id == MSG_FULL_PAINT || msdk_mmk_is_focus_win(MMI_WIN_ID(win_id))) draw_list_screen(win_id);
            return 1u;

        case MSG_CLOSE_WINDOW:
            list_commit_search_tap(rt);
            rt->multi_del_mode = 0u;
            rt->search_mode    = 0u;
            return 1u;

        case MSG_TIMER:
            if (param && *(const uint8 *)param == rt->list_timer_id) {
                rt->list_timer_id = 0u;
                rt->search_pending = 0u;
                draw_list_screen(win_id);
                return 1u;
            }
            break;

        case MSG_KEYDOWN_UP:
        case MSG_KEYREPEAT_UP:
            list_move_cursor(-1);
            draw_list_screen(win_id);
            return 1u;

        case MSG_KEYDOWN_DOWN:
        case MSG_KEYREPEAT_DOWN:
            list_move_cursor(1);
            draw_list_screen(win_id);
            return 1u;

        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_MIDSK:
            if (rt->multi_del_mode && rt->list_sel >= 0 && rt->list_sel < (int16)rt->list_count) {
                SMSV2_LT(rt, rt->list_sel).selected ^= 1u;
                draw_list_screen(win_id);
            } else if (rt->list_sel < 0) {
                sms_v2_open_compose("", PNULL, 0u);
            } else if (rt->list_sel < (int16)rt->list_count) {
                SmsV2ThreadSummary *t = &SMSV2_LT(rt, rt->list_sel);
                if (t->is_orphan_draft) {
                    sms_v2_open_orphan_draft(t->key);
                } else {
                    sms_v2_open_thread(t->key, t->raw_num);
                }
            }
            return 1u;

        case MSG_KEYDOWN_OK:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
            if (rt->multi_del_mode) {
                uint8 all = 1u;
                for (uint16 i = 0u; i < rt->list_count; i++) if (!SMSV2_LT(rt, i).selected) all = 0u;
                for (uint16 i = 0u; i < rt->list_count; i++) SMSV2_LT(rt, i).selected = all ? 0u : 1u;
                draw_list_screen(win_id);
            } else {
                sms_v2_open_options(OPT_SRC_LIST);
            }
            return 1u;

        case MSG_KEYLONG_CANCEL:
            if (rt->search_mode) {
                list_commit_search_tap(rt);
                if (rt->search_len > 0u) {
                    rt->search_len = 0u;
                    rt->search_query[0] = 0u;
                    sms_v2_rebuild_threads();
                } else {
                    rt->search_mode = 0u;
                    sms_v2_rebuild_threads();
                }
                draw_list_screen(win_id);
                return 1u;
            }
            if (rt->multi_del_mode) {
                rt->multi_del_mode = 0u;
                rt->list_sel = -1;
                rt->list_scroll = 0;
                sms_v2_rebuild_threads();
                draw_list_screen(win_id);
                return 1u;
            }
            break;

        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
            if (rt->multi_del_mode) {
                uint16 sc = 0u;
                for (uint16 i = 0u; i < rt->list_count; i++) if (SMSV2_LT(rt, i).selected) sc++;
                if (sc > 0u) {
                    static const wchar t[] = { 'E','l','i','m','i','n','a','r',' ','h','i','l','o','s',0 };
                    char q[64];
                    if (sc == 1u) sdk_sprintf(q, "\xC2\xBF" "Borrar 1 conversaci\xC3\xB3" "n?");
                    else sdk_sprintf(q, "\xC2\xBF" "Borrar %u conversaciones?", (unsigned)sc);
                    (void)sms_v2_ascii_to_wstr(q, rt->scratch_w2, 64u);
                    sms_v2_open_dialog(DLG_CONFIRM_DEL_MULTI, t, rt->scratch_w2, sc, 0u);
                } else {
                    rt->multi_del_mode = 0u;
                    rt->list_sel = -1;
                    rt->list_scroll = 0;
                    sms_v2_rebuild_threads();
                    draw_list_screen(win_id);
                }
            } else if (rt->search_mode) {
                list_commit_search_tap(rt);
                if (rt->search_len > 0u) {
                    rt->search_len--;
                    rt->search_query[rt->search_len] = 0u;
                    sms_v2_rebuild_threads();
                } else {
                    rt->search_mode = 0u;
                    sms_v2_rebuild_threads();
                }
                draw_list_screen(win_id);
            } else {
                msdk_mmk_close_win(MMI_WIN_ID(win_id));
            }
            return 1u;

        case MSG_KEYDOWN_GREEN:
            if (rt->list_sel >= 0 && rt->list_sel < (int16)rt->list_count) {
                const char *num = SMSV2_LT(rt, rt->list_sel).raw_num;
                uint8 sim = SMSV2_LT(rt, rt->list_sel).last_sim & 1u;
                if (!sdk_IsSimOk(sim)) sim = sdk_IsSimOk(0u) ? 0u : 1u;
                if (num[0] && !sms_v2_is_alnum_sender(num) && sdk_IsSimOk(sim)) {
                    sdk_MakeCall(sim, (const uint8 *)num, (uint16)sdk_strlen(num), 0u, 0u, 0u, 0u, 0u);
                }
            }
            return 1u;

        case MSG_KEYDOWN_RIGHT:
            if (rt->search_mode && rt->search_pending) {
                list_commit_search_tap(rt);
                draw_list_screen(win_id);
                return 1u;
            }
            break;

        case MSG_KEYDOWN_STAR:
            if (!rt->multi_del_mode && !rt->search_mode) {
                rt->search_mode = 1u;
                rt->search_len = 0u;
                rt->search_query[0] = 0u;
                rt->search_pending = 0u;
                rt->search_123 = 0u;
                rt->list_scroll = 0;
                sms_v2_rebuild_threads();
                draw_list_screen(win_id);
                return 1u;
            }
            break;

        case MSG_KEYDOWN_HASH:
            if (rt->search_mode) {
                list_commit_search_tap(rt);
                rt->search_123 ^= 1u;
                draw_list_screen(win_id);
                return 1u;
            }
            break;

        default:
            /* Multi-tap [Abc] / [123] Name+Number search when search_mode == 1 */
            if (rt->search_mode && ((msg_id >= MSG_KEYDOWN_1 && msg_id <= MSG_KEYDOWN_9) || msg_id == MSG_KEYDOWN_0)) {
                uint8 kidx = (msg_id == MSG_KEYDOWN_0) ? 0u : (uint8)(1u + (msg_id - MSG_KEYDOWN_1));
                if (rt->search_123) {
                    list_commit_search_tap(rt);
                    if (rt->search_len + 1u < 22u) {
                        rt->search_query[rt->search_len++] = (wchar)('0' + kidx);
                        rt->search_query[rt->search_len] = 0u;
                        sms_v2_rebuild_threads();
                        draw_list_screen(win_id);
                    }
                    return 1u;
                }
                const char *map = search_keypad_map(kidx);
                uint16 mlen = (uint16)sdk_strlen(map);
                if (mlen > 0u) {
                    if (rt->search_pending && rt->search_tap_key == (uint8)(kidx + 1u) && rt->search_len > 0u) {
                        rt->search_tap_idx = (uint8)((rt->search_tap_idx + 1u) % mlen);
                        rt->search_query[rt->search_len - 1u] = (wchar)(uint8)map[rt->search_tap_idx];
                        if (rt->list_timer_id) msdk_mmk_stop_timer(rt->list_timer_id);
                        rt->list_timer_id = msdk_mmk_start_win_timer(MMI_WIN_ID(win_id), 900u, 0u, __FILE__, __LINE__);
                    } else if (rt->search_len + 1u < 22u) {
                        list_commit_search_tap(rt);
                        rt->search_pending = 1u;
                        rt->search_tap_key = (uint8)(kidx + 1u);
                        rt->search_tap_idx = 0u;
                        rt->search_query[rt->search_len++] = (wchar)(uint8)map[0];
                        rt->search_query[rt->search_len] = 0u;
                        rt->list_timer_id = msdk_mmk_start_win_timer(MMI_WIN_ID(win_id), 900u, 0u, __FILE__, __LINE__);
                    }
                    sms_v2_rebuild_threads();
                    draw_list_screen(win_id);
                    return 1u;
                }
            }
            break;
    }
    return 0u;
}

void sms_v2_open_list(void) {
    if (!msdk_mmk_is_focus_win(WIN_ID_SMSV2_LIST)) {
        /* La lista va al frente (p. ej. "Leer" con SMS de varios remitentes mientras se escribe):
         * guardar lo escrito y no dejar preguntas ni menus viejos debajo. Antes se refrescaba
         * tapada y no se veia nada. */
        sms_v2_close_transient();
        sms_v2_close_compose_keep_text();
        sms_v2_close_thread_keep_text();
    }
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_LIST)) {
        SmsV2Runtime *rt = sms_v2_rt();
        if (rt) rt->multi_del_mode = 0u;
        msdk_mmk_send_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_REFRESH, PNULL);
        return;
    }
    static const uint32 list_win_tab[] = {
        WIN_TAG_FUNC, (uint32)list_win_proc,
        WIN_TAG_ID,   WIN_SMSV2_LIST,
        WIN_TAG_END
    };
    (void)msdk_mmk_create_win(list_win_tab, 0u);
}
