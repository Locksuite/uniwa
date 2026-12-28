#include "nokia_ui.h"

/* =========================================================================
 * Reusable Nokia Series 30+ (2020-2024) Dark Theme Widget Implementation
 * Zero .data / zero .bss / stack <= 512 B compliant.
 * ========================================================================= */

void nokia_ui_get_default_fonts(uint8 scale_mode, NokiaFontSizes *out) {
    if (!out) return;
    if (scale_mode == NOKIA_FONT_SMALL) {
        out->title = 14u;
        out->body  = 12u;
        out->sub   = 11u;
        out->meta  = 10u;
    } else if (scale_mode == NOKIA_FONT_LARGE) {
        out->title = 16u;
        out->body  = 16u;
        out->sub   = 14u;
        out->meta  = 12u;
    } else {
        out->title = 15u;
        out->body  = 14u;
        out->sub   = 13u;
        out->meta  = 11u;
    }
}

uint16 nokia_wstr_len(const wchar *s) {
    uint16 n = 0u;
    if (!s) return 0u;
    while (s[n]) n++;
    return n;
}

uint16 nokia_utf8_to_wstr(const char *utf8, wchar *out, uint16 cap) {
    if (!out || cap == 0u) return 0u;
    uint16 oi = 0u;
    if (utf8) {
        const uint8 *p = (const uint8 *)utf8;
        while (*p && oi + 1u < cap) {
            uint8 b0 = *p++;
            if (b0 < 0x80u) {
                out[oi++] = (wchar)b0;
            } else if ((b0 & 0xE0u) == 0xC0u && (p[0] & 0xC0u) == 0x80u) {
                uint8 b1 = *p++;
                uint16 cp = (uint16)(((uint16)(b0 & 0x1Fu) << 6) | (uint16)(b1 & 0x3Fu));
                out[oi++] = cp;
            } else if ((b0 & 0xF0u) == 0xE0u && (p[0] & 0xC0u) == 0x80u && (p[1] & 0xC0u) == 0x80u) {
                uint8 b1 = *p++;
                uint8 b2 = *p++;
                uint16 cp = (uint16)(((uint16)(b0 & 0x0Fu) << 12) | ((uint16)(b1 & 0x3Fu) << 6) | (uint16)(b2 & 0x3Fu));
                out[oi++] = cp;
            } else if ((b0 & 0xF8u) == 0xF0u && (p[0] & 0xC0u) == 0x80u && (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u) {
                p += 3;
                out[oi++] = '?';
            } else {
                out[oi++] = (wchar)b0;
            }
        }
    }
    out[oi] = 0u;
    return oi;
}

uint16 nokia_ascii_to_wstr(const char *s, wchar *out, uint16 cap) {
    return nokia_utf8_to_wstr(s, out, cap);
}

int32 nokia_has_rtl(const wchar *s, uint16 len) {
    if (!s) return 0;
    for (uint16 i = 0u; i < len; i++) {
        if (s[i] >= 0x0590u && s[i] <= 0x05FFu) return 1;
        if ((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z')) return 0;
    }
    return 0;
}

uint16 nokia_wstr_wrap(const wchar *text, uint16 len, uint16 font, int16 max_w,
                       uint16 *line_starts, uint16 *line_lens, uint16 max_lines) {
    if (!line_starts || !line_lens || max_lines == 0u) return 0u;
    if (!text || len == 0u) {
        line_starts[0] = 0u;
        line_lens[0]   = 0u;
        return 1u;
    }

    GUISTR_STYLE_T st;
    sdk_SCI_MEMCLR(&st, sizeof(st));
    st.font = (uint32)font;

    uint16 nlines = 0u;
    uint16 pos = 0u;
    while (pos < len && nlines < max_lines) {
        if (text[pos] == '\r') { pos++; continue; }
        if (text[pos] == '\n') {
            line_starts[nlines] = pos;
            line_lens[nlines]   = 0u;
            nlines++;
            pos++;
            continue;
        }

        uint16 start = pos;
        uint16 last_space = 0xFFFFu;
        uint16 best_end = pos;
        int32 approx_w = 0;
        int16 ch_avg = (int16)(font / 2u + 1u);

        while (pos < len) {
            wchar c = text[pos];
            if (c == '\n' || c == '\r') break;

            int32 cw = (c < 0x80u)
                ? (int32)((c == 'i' || c == 'l' || c == 'I' || c == '.' || c == ',' || c == ' ') ? (ch_avg - 2) : ch_avg)
                : (int32)font;
            if (approx_w + cw > max_w - 8) {
                MMI_STRING_T mstr;
                mstr.wstr_ptr = &text[start];
                mstr.wstr_len = (uint16)(pos - start + 1u);
                mstr._pad     = 0u;
                uint16 real_w = sdk_GUISTR_Width(&st, &mstr, GUISTR_STATE_V05);
                if (real_w == 0u) real_w = (uint16)(approx_w + cw);
                if ((int32)real_w > max_w) break;
            }
            approx_w += cw;
            if (c == ' ' || c == ',' || c == '.' || c == '-' || c == '/') {
                last_space = pos;
            }
            pos++;
            best_end = pos;
        }

        if (pos < len && text[pos] != '\n' && text[pos] != '\r' && last_space != 0xFFFFu && last_space > start) {
            best_end = (uint16)(last_space + 1u);
            pos = best_end;
        } else if (best_end == start && pos < len) {
            best_end = (uint16)(start + 1u);
            pos = best_end;
        }

        uint16 llen = (uint16)(best_end - start);
        while (llen > 0u && text[start + llen - 1u] == ' ') llen--;
        line_starts[nlines] = start;
        line_lens[nlines]   = llen;
        nlines++;

        if (pos < len && text[pos] == '\r') pos++;
        if (pos < len && text[pos] == '\n') pos++;
    }
    return nlines ? nlines : 1u;
}

void nokia_draw_rect(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 color) {
    const GUI_LCD_DEV_INFO def_dev = { 0u, 0u };
    if (!dev) dev = &def_dev;
    if (x1 < x0 || y1 < y0) return;
    GUI_RECT_T r = { x0, y0, x1, y1 };
    msdk_gui_fill_rect(dev, r, color);
}

void nokia_draw_hline(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 x1, int16 y, Color565 color) {
    nokia_draw_rect(dev, x0, y, x1, y, color);
}

void nokia_draw_vline(const GUI_LCD_DEV_INFO *dev, int16 x, int16 y0, int16 y1, Color565 color) {
    nokia_draw_rect(dev, x, y0, x, y1, color);
}

void nokia_draw_frame(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 color) {
    nokia_draw_hline(dev, x0, x1, y0, color);
    nokia_draw_hline(dev, x0, x1, y1, color);
    nokia_draw_vline(dev, x0, y0, y1, color);
    nokia_draw_vline(dev, x1, y0, y1, color);
}

void nokia_draw_round_rect(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                           Color565 fill565, Color565 border565) {
    if (x1 - x0 < 3 || y1 - y0 < 3) {
        nokia_draw_rect(dev, x0, y0, x1, y1, fill565);
        return;
    }
    nokia_draw_rect(dev, (int16)(x0 + 1), (int16)(y0 + 1), (int16)(x1 - 1), (int16)(y1 - 1), fill565);
    nokia_draw_hline(dev, (int16)(x0 + 1), (int16)(x1 - 1), y0, border565);
    nokia_draw_hline(dev, (int16)(x0 + 1), (int16)(x1 - 1), y1, border565);
    nokia_draw_vline(dev, x0, (int16)(y0 + 1), (int16)(y1 - 1), border565);
    nokia_draw_vline(dev, x1, (int16)(y0 + 1), (int16)(y1 - 1), border565);
}

void nokia_draw_body_bg(const GUI_LCD_DEV_INFO *dev) {
    nokia_draw_rect(dev, 0, NOKIA_BODY_Y0, LCD_W - 1, NOKIA_BODY_Y1, S30_BG_565);
}

void nokia_draw_text(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                     const wchar *wstr, uint16 len, uint16 font, Color888 color888, uint32 align) {
    const GUI_LCD_DEV_INFO def_dev = { 0u, 0u };
    if (!dev) dev = &def_dev;
    if (!wstr || len == 0u || x1 <= x0 || y1 <= y0) return;

    GUI_RECT_T disp = { x0, y0, x1, y1 };
    GUI_RECT_T clip = disp;
    if (clip.left < 0) clip.left = 0;
    if (clip.top < NOKIA_STATUS_H) clip.top = NOKIA_STATUS_H;
    if (clip.right > LCD_W - 1) clip.right = LCD_W - 1;
    if (clip.bottom > LCD_H - 1) clip.bottom = LCD_H - 1;
    if (clip.right < clip.left || clip.bottom < clip.top) return;

    MMI_STRING_T mstr;
    mstr.wstr_ptr = wstr;
    mstr.wstr_len = len;
    mstr._pad     = 0u;

    GUISTR_STYLE_T st;
    sdk_SCI_MEMCLR(&st, sizeof(st));
    st.font       = (uint32)font;
    msdk_guistr_set_style_color(&st, color888_to_565(color888));
    st.align      = align;
    st.char_space = 0u;
    st.line_space = 2u;

    msdk_guistr_draw_text_in_rect(dev, &disp, &clip, &mstr, &st, GUISTR_STATE_V05, nokia_has_rtl(wstr, len));
}

void nokia_draw_text_clipped(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                             int16 cy0, int16 cy1, const wchar *wstr, uint16 len,
                             uint16 font, Color888 color888, uint32 align) {
    const GUI_LCD_DEV_INFO def_dev = { 0u, 0u };
    if (!dev) dev = &def_dev;
    if (!wstr || len == 0u || x1 <= x0 || y1 <= y0 || y1 < cy0 || y0 > cy1) return;

    GUI_RECT_T disp = { x0, y0, x1, y1 };
    GUI_RECT_T clip = disp;
    if (clip.left < 0) clip.left = 0;
    if (clip.right > LCD_W - 1) clip.right = LCD_W - 1;
    if (clip.top < cy0) clip.top = cy0;
    if (clip.top < NOKIA_STATUS_H) clip.top = NOKIA_STATUS_H;
    if (clip.bottom > cy1) clip.bottom = cy1;
    if (clip.bottom > LCD_H - 1) clip.bottom = LCD_H - 1;
    if (clip.right < clip.left || clip.bottom < clip.top) return;

    MMI_STRING_T mstr;
    mstr.wstr_ptr = wstr;
    mstr.wstr_len = len;
    mstr._pad     = 0u;

    GUISTR_STYLE_T st;
    sdk_SCI_MEMCLR(&st, sizeof(st));
    st.font  = (uint32)font;
    msdk_guistr_set_style_color(&st, color888_to_565(color888));
    st.align = align;

    msdk_guistr_draw_text_in_rect(dev, &disp, &clip, &mstr, &st, GUISTR_STATE_V05, nokia_has_rtl(wstr, len));
}

__attribute__((noinline))
void nokia_draw_ascii(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                      const char *s, uint16 font, Color888 color888, uint32 align) {
    if (!s || !s[0]) return;
    wchar buf[48]; /* etiquetas cortas (<= 47 car.); antes 96 = 192 B de pila en cada pill */
    uint16 len = nokia_ascii_to_wstr(s, buf, 48u);
    nokia_draw_text(dev, x0, y0, x1, y1, buf, len, font, color888, align);
}

void nokia_flush_rect(int16 x0, int16 y0, int16 x1, int16 y1) {
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    if (x0 < 0) x0 = 0;
    if (y0 < NOKIA_STATUS_H) y0 = NOKIA_STATUS_H;
    if (x1 > LCD_W - 1) x1 = LCD_W - 1;
    if (y1 > LCD_H - 1) y1 = LCD_H - 1;
    if (x1 < x0 || y1 < y0) return;
    GUI_RECT_T r = { x0, y0, x1, y1 };
    msdk_store_update_rect(&dev, r);
}

void nokia_flush_lcd(void) {
    nokia_flush_rect(0, NOKIA_HDR_Y0, LCD_W - 1, LCD_H - 1);
}

void nokia_draw_pill(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                     Color565 bg565, Color565 border565, const char *txt, uint16 font, Color888 col888) {
    nokia_draw_round_rect(dev, x0, y0, x1, y1, bg565, border565);
    if (txt && txt[0]) {
        int16 ty0 = ((int16)(y1 - y0) >= 15) ? (int16)(y0 + 1) : y0;
        nokia_draw_ascii(dev, (int16)(x0 + 2), ty0, (int16)(x1 - 2), y1,
                         txt, font, col888, ALIGN_HMIDDLE);
    }
}

void nokia_draw_header(const GUI_LCD_DEV_INFO *dev, const wchar *title, uint16 len, int16 scroll_px,
                       const char *right_badge, uint8 right_badge_accent, const NokiaFontSizes *fonts) {
    const GUI_LCD_DEV_INFO def_dev = { 0u, 0u };
    if (!dev) dev = &def_dev;

    NokiaFontSizes def_f;
    if (!fonts) {
        nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &def_f);
        fonts = &def_f;
    }

    int16 y_bot = (int16)(NOKIA_HDR_Y0 + NOKIA_HDR_H - 1);
    nokia_draw_rect(dev, 0, NOKIA_HDR_Y0, LCD_W - 1, (int16)(y_bot - 1), S30_HEADER_565);
    nokia_draw_hline(dev, 0, LCD_W - 1, y_bot, S30_SEP_565);

    int16 max_title_x1 = (right_badge && right_badge[0]) ? 172 : 232;
    if (title && len > 0u) {
        GUI_RECT_T disp = { (int16)(8 - scroll_px), (int16)(NOKIA_HDR_Y0 + 4), max_title_x1, (int16)(y_bot - 2) };
        GUI_RECT_T clip = { 8, (int16)(NOKIA_HDR_Y0 + 2), max_title_x1, (int16)(y_bot - 1) };
        MMI_STRING_T mstr = { title, len, 0u };
        GUISTR_STYLE_T st;
        sdk_SCI_MEMCLR(&st, sizeof(st));
        st.font  = (uint32)fonts->title;
        msdk_guistr_set_style_color(&st, color888_to_565(S30_WHITE_888));
        st.align = ALIGN_LEFT;
        msdk_guistr_draw_text_in_rect(dev, &disp, &clip, &mstr, &st, GUISTR_STATE_V05, nokia_has_rtl(title, len));
    }

    if (right_badge && right_badge[0]) {
        Color565 badge_bg  = right_badge_accent ? S30_NOKIA_BLUE_565 : S30_CARD_565;
        Color565 badge_bdr = right_badge_accent ? S30_ACCENT_565 : S30_SEP_565;
        nokia_draw_pill(dev, 176, (int16)(NOKIA_HDR_Y0 + 4), 234, (int16)(y_bot - 4),
                        badge_bg, badge_bdr, right_badge, fonts->meta, S30_WHITE_888);
    }
}

void nokia_draw_header_ascii(const GUI_LCD_DEV_INFO *dev, const char *title_ascii,
                             const char *right_badge, uint8 right_badge_accent, const NokiaFontSizes *fonts) {
    wchar buf[48];
    uint16 len = nokia_ascii_to_wstr(title_ascii, buf, 48u);
    nokia_draw_header(dev, buf, len, 0, right_badge, right_badge_accent, fonts);
}

void nokia_draw_softkeys(const GUI_LCD_DEV_INFO *dev, const wchar *lsk, const wchar *csk, const wchar *rsk,
                         const NokiaFontSizes *fonts) {
    const GUI_LCD_DEV_INFO def_dev = { 0u, 0u };
    if (!dev) dev = &def_dev;

    NokiaFontSizes def_f;
    if (!fonts) {
        nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &def_f);
        fonts = &def_f;
    }

    nokia_draw_hline(dev, 0, LCD_W - 1, NOKIA_SK_Y0, S30_SEP_565);
    nokia_draw_rect(dev, 0, (int16)(NOKIA_SK_Y0 + 1), LCD_W - 1, LCD_H - 1, S30_HEADER_565);

    uint16 l_len = nokia_wstr_len(lsk);
    uint16 c_len = nokia_wstr_len(csk);
    uint16 r_len = nokia_wstr_len(rsk);

    if (l_len > 0u) {
        nokia_draw_text(dev, 8, (int16)(NOKIA_SK_Y0 + 6), 80, LCD_H - 2, lsk, l_len, fonts->sub, S30_OFFWHITE_888, ALIGN_LEFT);
    }
    if (c_len > 0u) {
        nokia_draw_text(dev, 82, (int16)(NOKIA_SK_Y0 + 6), 157, LCD_H - 2, csk, c_len, fonts->sub, S30_ACCENT_888, ALIGN_HMIDDLE);
    }
    if (r_len > 0u) {
        nokia_draw_text(dev, 159, (int16)(NOKIA_SK_Y0 + 6), 232, LCD_H - 2, rsk, r_len, fonts->sub, S30_OFFWHITE_888, ALIGN_RIGHT);
    }
}

void nokia_draw_softkeys_ascii(const GUI_LCD_DEV_INFO *dev, const char *lsk, const char *csk, const char *rsk,
                               const NokiaFontSizes *fonts) {
    wchar lw[20], cw[20], rw[20];
    uint16 ll = nokia_ascii_to_wstr(lsk, lw, 20u);
    uint16 cl = nokia_ascii_to_wstr(csk, cw, 20u);
    uint16 rl = nokia_ascii_to_wstr(rsk, rw, 20u);
    nokia_draw_softkeys(dev, ll ? lw : PNULL, cl ? cw : PNULL, rl ? rw : PNULL, fonts);
}

void nokia_draw_scrollbar(const GUI_LCD_DEV_INFO *dev, int16 y0, int16 y1, int32 pos, int32 visible, int32 total) {
    if (total <= visible || visible <= 0 || y1 <= y0) return;
    int32 track_h = (int32)(y1 - y0 + 1);
    nokia_draw_rect(dev, LCD_W - 3, y0, LCD_W - 2, y1, S30_SEP_565);
    int32 thumb_h = (track_h * visible) / total;
    if (thumb_h < 14) thumb_h = 14;
    if (thumb_h > track_h) thumb_h = track_h;
    int32 max_pos = total - visible;
    if (pos < 0) pos = 0;
    if (pos > max_pos) pos = max_pos;
    int32 thumb_y = y0 + ((track_h - thumb_h) * pos) / (max_pos > 0 ? max_pos : 1);
    nokia_draw_rect(dev, LCD_W - 4, (int16)thumb_y, LCD_W - 1, (int16)(thumb_y + thumb_h - 1), S30_ACCENT_565);
}

void nokia_draw_card(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                     uint8 focused, Color565 fill565, Color565 border565, uint8 show_left_bar) {
    if (fill565.raw == 0u && border565.raw == 0u) {
        fill565   = focused ? S30_FOCUS_565 : S30_CARD_565;
        border565 = focused ? S30_ACCENT_565 : S30_SEP_565;
    }
    nokia_draw_round_rect(dev, x0, y0, x1, y1, fill565, border565);
    if (focused && show_left_bar && (x1 - x0) >= 6 && (y1 - y0) >= 4) {
        nokia_draw_rect(dev, x0, (int16)(y0 + 2), (int16)(x0 + 2), (int16)(y1 - 2), S30_ACCENT_565);
    }
}

void nokia_draw_list_item(const GUI_LCD_DEV_INFO *dev, int16 y, int16 row_h,
                          const NokiaListItem *item, const NokiaFontSizes *fonts) {
    if (!item || row_h < 16) return;
    const GUI_LCD_DEV_INFO def_dev = { 0u, 0u };
    if (!dev) dev = &def_dev;

    NokiaFontSizes def_f;
    if (!fonts) {
        nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &def_f);
        fonts = &def_f;
    }

    int16 rx1 = (int16)(LCD_W - 1 - (int16)item->right_margin);
    if (rx1 < 40) rx1 = 40;
    int16 y1 = (int16)(y + row_h - 1);

    nokia_draw_rect(dev, 0, y, rx1, y1, item->focused ? S30_FOCUS_565 : S30_BG_565);
    if (item->focused) {
        nokia_draw_rect(dev, 0, y, 3, y1, S30_ACCENT_565);
        nokia_draw_hline(dev, 0, rx1, y1, S30_ACCENT_565);
    } else {
        nokia_draw_hline(dev, 10, (int16)(rx1 - 1), y1, S30_SEP_565);
    }

    int16 text_x0 = 10;
    if (item->accent_dot) {
        nokia_draw_round_rect(dev, 9, (int16)(y + (row_h / 2) - 3), 14, (int16)(y + (row_h / 2) + 2),
                              S30_ACCENT_565, S30_ACCENT_565);
        text_x0 = 20;
    }

    int16 text_x1 = (int16)(rx1 - 7);
    if (item->right_pill && item->right_pill[0]) {
        int16 pill_x1 = (int16)(rx1 - 6);
        int16 pill_x0 = (int16)(pill_x1 - 83);
        Color565 pbg  = (item->pill_bg.raw != 0u) ? item->pill_bg : S30_PILL_BG_565;
        Color565 pbdr = (item->pill_border.raw != 0u) ? item->pill_border : S30_SEP_565;
        Color888 pcol = (item->pill_text.raw != 0u) ? item->pill_text : S30_OFFWHITE_888;
        nokia_draw_pill(dev, pill_x0, (int16)(y + 5), pill_x1, (int16)(y1 - 4),
                        pbg, pbdr, item->right_pill, fonts->meta, pcol);
        text_x1 = (int16)(pill_x0 - 4);
    } else if (item->show_chevron) {
        nokia_draw_ascii(dev, (int16)(rx1 - 24), (int16)(y + 6), (int16)(rx1 - 7), (int16)(y1 - 4),
                         ">", fonts->body, S30_ACCENT_888, ALIGN_RIGHT);
        text_x1 = (int16)(rx1 - 26);
    }

    uint8 has_sub = ((item->subtitle && item->subtitle_len > 0u) ||
                     (item->subtitle_ascii && item->subtitle_ascii[0])) ? 1u : 0u;
    Color888 title_col = item->focused ? S30_WHITE_888 : S30_OFFWHITE_888;
    uint16 title_font = (row_h <= 32 || (item->right_pill && item->right_pill[0] && !has_sub))
        ? fonts->sub : fonts->body;

    if (has_sub && row_h >= 36) {
        if (item->title && item->title_len > 0u) {
            nokia_draw_text(dev, text_x0, (int16)(y + 4), text_x1, (int16)(y + 22),
                            item->title, item->title_len, title_font, title_col, ALIGN_LEFT);
        } else if (item->title_ascii && item->title_ascii[0]) {
            nokia_draw_ascii(dev, text_x0, (int16)(y + 4), text_x1, (int16)(y + 22),
                             item->title_ascii, title_font, title_col, ALIGN_LEFT);
        }
        if (item->subtitle && item->subtitle_len > 0u) {
            nokia_draw_text(dev, text_x0, (int16)(y + 22), text_x1, (int16)(y1 - 2),
                            item->subtitle, item->subtitle_len, fonts->sub, S30_SEC_888, ALIGN_LEFT);
        } else if (item->subtitle_ascii && item->subtitle_ascii[0]) {
            nokia_draw_ascii(dev, text_x0, (int16)(y + 22), text_x1, (int16)(y1 - 2),
                             item->subtitle_ascii, fonts->sub, S30_SEC_888, ALIGN_LEFT);
        }
    } else {
        int16 ty0 = (int16)(y + ((row_h >= 34) ? 6 : 7));
        if (item->title && item->title_len > 0u) {
            nokia_draw_text(dev, text_x0, ty0, text_x1, (int16)(y1 - 3),
                            item->title, item->title_len, title_font, title_col, ALIGN_LEFT);
        } else if (item->title_ascii && item->title_ascii[0]) {
            nokia_draw_ascii(dev, text_x0, ty0, text_x1, (int16)(y1 - 3),
                             item->title_ascii, title_font, title_col, ALIGN_LEFT);
        }
    }
}

void nokia_draw_dialog_frame(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                             const wchar *title, uint16 title_len, const NokiaFontSizes *fonts) {
    const GUI_LCD_DEV_INFO def_dev = { 0u, 0u };
    if (!dev) dev = &def_dev;

    NokiaFontSizes def_f;
    if (!fonts) {
        nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &def_f);
        fonts = &def_f;
    }

    nokia_draw_rect(dev, 0, NOKIA_HDR_Y0, LCD_W - 1, NOKIA_BODY_Y1, S30_BACKDROP_565);
    nokia_draw_round_rect(dev, x0, y0, x1, y1, S30_CARD_565, S30_NOKIA_BLUE_565);
    nokia_draw_rect(dev, (int16)(x0 + 1), (int16)(y0 + 1), (int16)(x1 - 1), (int16)(y0 + 27), S30_HEADER_565);
    nokia_draw_hline(dev, (int16)(x0 + 1), (int16)(x1 - 1), (int16)(y0 + 28), S30_SEP_565);

    if (title && title_len > 0u) {
        nokia_draw_text(dev, (int16)(x0 + 8), (int16)(y0 + 6), (int16)(x1 - 7), (int16)(y0 + 24),
                        title, title_len, fonts->title, S30_WHITE_888, ALIGN_LEFT);
    }
}

void nokia_draw_dialog(const GUI_LCD_DEV_INFO *dev, const wchar *title, uint16 title_len,
                       const wchar *body, uint16 body_len,
                       const wchar *lsk, const wchar *csk, const wchar *rsk,
                       const NokiaFontSizes *fonts) {
    const GUI_LCD_DEV_INFO def_dev = { 0u, 0u };
    if (!dev) dev = &def_dev;

    NokiaFontSizes def_f;
    if (!fonts) {
        nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &def_f);
        fonts = &def_f;
    }

    nokia_draw_dialog_frame(dev, 14, 72, 225, 250, title, title_len, fonts);

    if (body && body_len > 0u) {
        uint16 ls[6], ll[6];
        uint16 nl = nokia_wstr_wrap(body, body_len, fonts->body, 190, ls, ll, 6u);
        int16 y = 114;
        for (uint16 i = 0u; i < nl; i++) {
            nokia_draw_text(dev, 24, y, 216, (int16)(y + 20), &body[ls[i]], ll[i],
                            fonts->body, S30_WHITE_888, ALIGN_LEFT);
            y += (int16)(fonts->body + 4);
        }
    }

    nokia_draw_softkeys(dev, lsk, csk, rsk, fonts);
}

void nokia_draw_progress(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                         uint32 value, uint32 max_value, Color565 fill565) {
    if (x1 - x0 < 4 || y1 - y0 < 4) return;
    if (fill565.raw == 0u) fill565 = S30_NOKIA_BLUE_565;

    nokia_draw_round_rect(dev, x0, y0, x1, y1, S30_HEADER_565, S30_SEP_565);
    if (max_value == 0u || value == 0u) return;

    if (value > max_value) value = max_value;
    int16 inner_w = (int16)(x1 - x0 - 2);
    if (inner_w <= 0) return;

    int16 fill_w = (int16)(((uint32)value * (uint32)inner_w) / max_value);
    int16 min_w = (inner_w < 6) ? inner_w : 6;
    if (fill_w < min_w) fill_w = min_w;
    if (fill_w > inner_w) fill_w = inner_w;

    nokia_draw_rect(dev, (int16)(x0 + 1), (int16)(y0 + 1), (int16)(x0 + fill_w), (int16)(y1 - 1), fill565);
}

MmiCtrlHandle nokia_edit_create(MmiWinId win_id, uint32 ctrl_id, int16 x0, int16 y0, int16 x1, int16 y1,
                                uint16 max_len, uint16 font, const wchar *init_text, uint16 init_len) {
    GUIEDIT_INIT_DATA_T init;
    sdk_SCI_MEMCLR(&init, sizeof(init));
    GUI_RECT_T r = { x0, y0, x1, y1 };
    init.add_data         = 0u;
    init.str_max_len      = max_len;
    init.both_rect.v_rect = r;
    init.both_rect.h_rect = r;
    init.type             = GUIEDIT_TYPE_TEXT;
    init.pad18            = 0u;

    MMI_CONTROL_CREATE_T cr;
    sdk_SCI_MEMCLR(&cr, sizeof(cr));
    cr.ctrl_id            = ctrl_id;
    cr.guid               = SPRD_GUI_TEXTEDIT_ID;
    cr.parent_win_handle  = win_id.raw;
    cr.parent_ctrl_handle = 0u;
    cr.init_data_ptr      = &init;
    cr.is_active          = 1u;

    IguiCtrlPtr ctrl_ptr = msdk_mmk_create_control(&cr);
    if (!igui_ctrl_is_valid(ctrl_ptr)) return MMI_CTRL_HANDLE_NULL;

    MmiCtrlHandle ctrl = msdk_iguictrl_get_handle(ctrl_ptr);
    if (mmi_ctrl_is_valid(ctrl)) {
        msdk_guiapictrl_set_both_rect(ctrl, &init.both_rect);
        msdk_edit_set_style(ctrl, 1u);
        msdk_edit_set_font(ctrl, (uint32)font, S30_WHITE_565);
        msdk_edit_set_dividing_line(ctrl, 0u, COLOR565_RAW(0u));
        msdk_edit_set_handle_red_key(0u, ctrl);
        (void)msdk_edit_set_disp_im_icon(ctrl, 0u);
        if (init_text && init_len > 0u) {
            msdk_edit_set_string(ctrl, init_text, init_len);
        }
    }
    return ctrl;
}

void nokia_edit_set_active(MmiCtrlHandle ctrl_handle, uint8 active) {
    if (!mmi_ctrl_is_valid(ctrl_handle)) return;
    if (active) {
        msdk_mmk_set_ctrl_disable_active(ctrl_handle, 0u);
        msdk_mmk_set_active_ctrl(ctrl_handle, 1u);
    } else {
        msdk_mmk_set_ctrl_disable_active(ctrl_handle, 1u);
    }
}

void nokia_edit_repaint(MmiCtrlHandle ctrl_handle) {
    if (!mmi_ctrl_is_valid(ctrl_handle)) return;
    msdk_mmk_send_ctrl_msg(ctrl_handle, MSG_CTL_PAINT, PNULL);
}

void nokia_edit_clear(MmiCtrlHandle ctrl_handle) {
    if (!mmi_ctrl_is_valid(ctrl_handle)) return;
    (void)msdk_edit_clear_all_str(ctrl_handle);
}

uint16 nokia_edit_get_text(MmiCtrlHandle ctrl_handle, wchar *out_buf, uint16 cap) {
    if (!out_buf || cap == 0u) return 0u;
    out_buf[0] = 0u;
    if (!mmi_ctrl_is_valid(ctrl_handle)) return 0u;

    MMI_STRING_T str = { PNULL, 0u, 0u };
    msdk_edit_get_string(ctrl_handle, &str);
    if (str.wstr_ptr && str.wstr_len > 0u) {
        uint16 cp = (str.wstr_len < cap) ? str.wstr_len : (uint16)(cap - 1u);
        sdk_SCI_MEMCPY(out_buf, str.wstr_ptr, (uint32)cp * sizeof(wchar));
        out_buf[cp] = 0u;
        return cp;
    }
    return 0u;
}
