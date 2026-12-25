#include "hebrew_cal.h"
#include "../zmanim/zmanim.h"

/* =========================================================================
 * Calendario Hebreo (Luaj) — Monthly Grid, Day Detail, Year Holidays
 * - Clean Nokia S30+ IPS Dark UI preserving 18px native StatusBar
 * - Integrated with jewish_core + SmsV2PersistNv + 1-key jump to Zmanim
 * - Zero .data / zero .bss / stack <= 512 B / heap freed on close
 * ========================================================================= */

#define HEBREW_CAL_STATE_MAGIC 0xEFFDE602u
#define HC_MAX_HOLIDAYS        32u

typedef enum {
    HCV_GRID = 0,
    HCV_DETAIL = 1,
    HCV_HOLIDAYS = 2,
    HCV_OPTIONS = 3
} HebCalView;

typedef struct {
    uint16 flags;
    uint8  chanukah_day;
    uint8  omer_day;
} HcCellMeta;

typedef struct {
    uint32        magic;
    int32         rd;
    int32         today_rd;
    int32         grid_hy;
    uint8         grid_hm;
    uint8         grid_first_wday;
    uint8         grid_days;
    uint8         grid_leap;
    uint8         view;
    uint8         opt_sel;
    uint8         hol_sel;
    uint8         hol_scroll;
    uint16        hol_count;
    int32         hol_hy;
    JcGregDate    g;
    JcHebDate     h;
    JcDayInfo     info;
    JcZmanimDay   z;
    HcCellMeta    cells[30];
    JcHolidayItem hols[HC_MAX_HOLIDAYS];
} HebrewCalState;

static uint8 hc_is_israel(const SmsV2PersistNv *nv) {
    const JcCity *c = jc_get_city(nv->zman_city_idx);
    if (nv->heb_israel_mode == 1u) return 1u;
    if (nv->heb_israel_mode == 2u) return 0u;
    return c->is_israel;
}

static uint8 hc_candles_min(const SmsV2PersistNv *nv, uint8 city_idx) {
    static const uint8 kMin[5] = { 18u, 18u, 20u, 30u, 40u };
    if (nv->zman_candles_idx == 0u) {
        return (city_idx == 18u) ? 40u : 18u;
    }
    return kMin[(nv->zman_candles_idx < 5u) ? nv->zman_candles_idx : 0u];
}

static uint8 hc_dst_mode(const SmsV2PersistNv *nv) {
    if (nv->zman_dst_hours > 0) return JC_DST_ON;
    if (nv->zman_dst_hours < 0) return JC_DST_OFF;
    return JC_DST_AUTO;
}

static void hc_sync_day(HebrewCalState *st) {
    const SmsV2PersistNv *nv = sms_v2_persist();
    uint8 il = hc_is_israel(nv);
    uint8 city = (nv->zman_city_idx < JC_CITY_COUNT) ? nv->zman_city_idx : 0u;
    uint8 velas = hc_candles_min(nv, city);

    st->today_rd = jc_today_rd();
    jc_rd_to_greg(st->rd, &st->g);
    jc_rd_to_heb(st->rd, &st->h);
    jc_get_day_info(st->rd, il, &st->info);
    jc_calc_zmanim(st->rd, city, hc_dst_mode(nv), velas, &st->z);

    if (st->h.hy != st->grid_hy || st->h.hm != st->grid_hm) {
        st->grid_hy = st->h.hy;
        st->grid_hm = st->h.hm;
        st->grid_leap = st->h.leap;
        st->grid_days = jc_heb_month_days(st->grid_hy, st->grid_hm);
        int32 rd1 = jc_heb_to_rd(st->grid_hy, st->grid_hm, 1u);
        st->grid_first_wday = jc_rd_wday(rd1);

        JcDayInfo tmp;
        for (uint8 d = 0u; d < st->grid_days && d < 30u; d++) {
            jc_get_day_info_ex(rd1 + (int32)d, il, &tmp, 0u);
            st->cells[d].flags = tmp.flags;
            st->cells[d].chanukah_day = tmp.chanukah_day;
            st->cells[d].omer_day = tmp.omer_day;
        }
    }
}

static void hc_load_holidays(HebrewCalState *st, int32 hy) {
    uint8 il = hc_is_israel(sms_v2_persist());
    st->hol_hy = hy;
    st->hol_count = jc_list_year_holidays(hy, il, st->hols, HC_MAX_HOLIDAYS);
    st->hol_sel = 0u;
    st->hol_scroll = 0u;
    for (uint16 i = 0u; i < st->hol_count; i++) {
        if (st->hols[i].rd >= st->rd) {
            st->hol_sel = (uint8)i;
            break;
        }
    }
}

/* ---------- Drawing ---------- */

static void hc_draw_grid(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, HebrewCalState *st) {
    char title[28], badge[16];
    sdk_sprintf(title, "%s %d", jc_heb_month_name(st->grid_hm, st->grid_leap), (int)st->grid_hy);
    if (st->rd == st->today_rd) {
        sdk_sprintf(badge, "Hoy");
    } else {
        sdk_sprintf(badge, "%02u/%02u", (unsigned)st->g.gd, (unsigned)st->g.gm);
    }
    nokia_draw_header_ascii(dev, title, badge, (st->rd == st->today_rd) ? 1u : 0u, f);
    nokia_draw_body_bg(dev);

    /* Weekday strip (y = 46..60) */
    static const char *const kWCol[7] = { "D", "L", "M", "M", "J", "V", "S" };
    nokia_draw_rect(dev, 6, 45, 233, 60, S30_SURFACE_565);
    for (uint8 c = 0u; c < 7u; c++) {
        int16 cx0 = (int16)(8 + (int32)c * 32);
        Color888 wc = (c == 6u) ? S30_SHABBAT_888 : ((c == 5u) ? S30_ACCENT_888 : S30_SEC_888);
        nokia_draw_ascii(dev, cx0, 46, (int16)(cx0 + 30), 60, kWCol[c], f->meta, wc, ALIGN_HMIDDLE);
    }

    /* 6x7 Calendar Grid (y = 62..203) */
    int32 rd1 = st->rd - (int32)(st->h.hd - 1u);
    for (uint8 d = 1u; d <= st->grid_days && d <= 30u; d++) {
        uint8 idx = (uint8)(st->grid_first_wday + (d - 1u));
        uint8 row = (uint8)(idx / 7u);
        uint8 col = (uint8)(idx % 7u);
        int16 x0 = (int16)(8 + (int32)col * 32);
        int16 y0 = (int16)(62 + (int32)row * 23);
        int16 x1 = (int16)(x0 + 30);
        int16 y1 = (int16)(y0 + 21);

        int32 cell_rd = rd1 + (int32)(d - 1u);
        uint8 is_sel = (cell_rd == st->rd) ? 1u : 0u;
        uint8 is_tod = (cell_rd == st->today_rd) ? 1u : 0u;
        const HcCellMeta *cm = &st->cells[d - 1u];

        Color565 bg = is_sel ? S30_NOKIA_BLUE_565 :
                      (is_tod ? S30_ZMAN_NEXT_565 :
                       ((cm->flags & JC_FLAG_YOM_TOV) ? S30_CARD_HI_565 : S30_CARD_565));
        Color565 bd = is_sel ? S30_ACCENT_565 :
                      (is_tod ? S30_ACCENT_565 :
                       ((cm->flags & JC_FLAG_YOM_TOV) ? S30_ZMAN_GOLD_565 :
                        ((cm->flags & JC_FLAG_FAST) ? S30_ERR_565 : S30_SEP_565)));
        nokia_draw_round_rect(dev, x0, y0, x1, y1, bg, bd);

        Color888 tc = is_sel ? S30_WHITE_888 :
                      ((cm->flags & JC_FLAG_YOM_TOV) ? S30_ZMAN_GOLD_888 :
                       ((cm->flags & JC_FLAG_FAST) ? S30_ERR_888 :
                        ((col == 6u) ? S30_SHABBAT_888 : S30_OFFWHITE_888)));

        char dbuf[4];
        sdk_sprintf(dbuf, "%u", (unsigned)d);
        nokia_draw_ascii(dev, x0, y0 + 2, x1, y1 - 1, dbuf, f->meta, tc, ALIGN_HMIDDLE);

        /* Subtle 3x3 marker dot bottom-right for Rosh Chodesh / Chanukah / Omer */
        if (cm->flags & (JC_FLAG_ROSH_CHODESH | JC_FLAG_CHANUKAH | JC_FLAG_MINOR_HOL)) {
            Color565 dotc = (cm->flags & JC_FLAG_CHANUKAH) ? S30_ZMAN_GOLD_565 : S30_ACCENT_565;
            nokia_draw_rect(dev, (int16)(x1 - 5), (int16)(y1 - 5), (int16)(x1 - 2), (int16)(y1 - 2), dotc);
        }
    }

    /* Bottom Selected-Day Summary Card (y = 205..288) */
    Color565 card_bd = (st->info.flags & (JC_FLAG_YOM_TOV | JC_FLAG_SHABBAT)) ? S30_ZMAN_GOLD_565 : S30_SEP_565;
    nokia_draw_card(dev, 6, 205, 233, 288, 0u, S30_CARD_565, card_bd, 1u);
    if (st->info.flags & (JC_FLAG_YOM_TOV | JC_FLAG_FAST | JC_FLAG_SHABBAT)) {
        Color565 bar = (st->info.flags & JC_FLAG_FAST) ? S30_ERR_565 :
                       ((st->info.flags & JC_FLAG_YOM_TOV) ? S30_ZMAN_GOLD_565 : S30_SHABBAT_565);
        nokia_draw_rect(dev, 6, 207, 9, 286, bar);
    }

    char l_greg[28], l_heb[26];
    sdk_sprintf(l_greg, "%s %u %s %d", jc_wday_short(st->g.wday),
                (unsigned)st->g.gd, jc_greg_month_short(st->g.gm), (int)st->g.gy);
    sdk_sprintf(l_heb, "%u %s %d", (unsigned)st->h.hd,
                jc_heb_month_short(st->h.hm, st->h.leap), (int)st->h.hy);
    nokia_draw_ascii(dev, 14, 208, 138, 225, l_greg, f->meta, S30_WHITE_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 140, 208, 228, 225, l_heb, f->meta, S30_ACCENT_888, ALIGN_RIGHT);

    char l_hol[40];
    if (st->info.holiday_name[0]) {
        sdk_sprintf(l_hol, "%s", st->info.holiday_name);
    } else if (st->info.omer_day > 0u) {
        sdk_sprintf(l_hol, "\xC3\x93mer D\xC3\xAD" "a %u", (unsigned)st->info.omer_day);
    } else {
        sdk_sprintf(l_hol, "D\xC3\xAD" "a regular");
    }
    Color888 hc = (st->info.flags & JC_FLAG_FAST) ? S30_ERR_888 :
                  ((st->info.flags & (JC_FLAG_YOM_TOV | JC_FLAG_CHANUKAH)) ? S30_ZMAN_GOLD_888 : S30_OFFWHITE_888);
    nokia_draw_ascii(dev, 14, 227, 228, 244, l_hol, f->meta, hc, ALIGN_LEFT);

    char l_par[40];
    if (st->info.parasha_name[0]) {
        sdk_sprintf(l_par, "Parash\xC3\xA1: %s", st->info.parasha_name);
    } else if (st->info.rosh_chodesh[0]) {
        sdk_sprintf(l_par, "%s", st->info.rosh_chodesh);
    } else {
        sdk_sprintf(l_par, "%s", jc_get_city(sms_v2_persist()->zman_city_idx)->name);
    }
    nokia_draw_ascii(dev, 14, 246, 228, 263, l_par, f->meta, S30_SHABBAT_888, ALIGN_LEFT);

    /* Line 4: compact Zmanim preview */
    char t1[10], t2[10], l_zm[42];
    if ((st->info.flags & JC_FLAG_CANDLES) && st->g.wday != 6u) {
        jc_format_sec(st->z.candles, 0u, t1, (uint16)sizeof(t1));
        jc_format_sec(st->z.shkia, 0u, t2, (uint16)sizeof(t2));
        sdk_sprintf(l_zm, "Velas %s \xC2\xB7 Shki\xC3\xA1 %s", t1, t2);
    } else if (st->info.flags & JC_FLAG_HAVDALAH) {
        jc_format_sec(jc_zmanim_primary_shema(&st->z, sms_v2_persist()->zman_opinion_set & 3u), 0u, t1, (uint16)sizeof(t1));
        jc_format_sec(st->z.tzeit_8_5, 0u, t2, (uint16)sizeof(t2));
        sdk_sprintf(l_zm, "Shem\xC3\xA1 %s \xC2\xB7 Salida %s", t1, t2);
    } else {
        jc_format_sec(st->z.netz, 0u, t1, (uint16)sizeof(t1));
        jc_format_sec(st->z.shkia, 0u, t2, (uint16)sizeof(t2));
        sdk_sprintf(l_zm, "Netz %s \xC2\xB7 Shki\xC3\xA1 %s", t1, t2);
    }
    nokia_draw_ascii(dev, 14, 265, 228, 284, l_zm, f->meta, S30_SEC_888, ALIGN_LEFT);

    nokia_draw_softkeys_ascii(dev, "Opciones", "Detalle", "Atr\xC3\xA1s", f);
}

static void hc_draw_detail(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, HebrewCalState *st) {
    char badge[12];
    sdk_sprintf(badge, "%02u/%02u", (unsigned)st->g.gd, (unsigned)st->g.gm);
    nokia_draw_header_ascii(dev, "Detalle del D\xC3\xAD" "a", badge, 1u, f);
    nokia_draw_body_bg(dev);

    /* Main date card (y = 48..154) */
    nokia_draw_card(dev, 6, 48, 233, 154, 1u, S30_CARD_565, S30_ACCENT_565, 1u);
    char hline[42], gline[40];
    sdk_sprintf(hline, "%u de %s %d", (unsigned)st->h.hd,
                jc_heb_month_name(st->h.hm, st->h.leap), (int)st->h.hy);
    sdk_sprintf(gline, "%s %02u/%02u/%d", jc_wday_name(st->g.wday),
                (unsigned)st->g.gd, (unsigned)st->g.gm, (int)st->g.gy);
    nokia_draw_ascii(dev, 14, 53, 226, 73, hline, f->body, S30_ACCENT_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 14, 74, 226, 92, gline, f->meta, S30_WHITE_888, ALIGN_LEFT);

    char ev[52];
    if (st->info.holiday_name[0]) sdk_sprintf(ev, "Evento: %s", st->info.holiday_name);
    else if (st->info.rosh_chodesh[0]) sdk_sprintf(ev, "%s", st->info.rosh_chodesh);
    else sdk_sprintf(ev, "D\xC3\xAD" "a regular");
    nokia_draw_ascii(dev, 14, 94, 226, 112, ev, f->meta, S30_ZMAN_GOLD_888, ALIGN_LEFT);

    char par[42];
    sdk_sprintf(par, "Parash\xC3\xA1: %s", st->info.parasha_name[0] ? st->info.parasha_name : "Lectura festiva");
    nokia_draw_ascii(dev, 14, 114, 226, 132, par, f->meta, S30_SHABBAT_888, ALIGN_LEFT);

    if (st->info.omer_day > 0u) {
        char om[32];
        sdk_sprintf(om, "Sefirat Ha\xC3\x93mer: D\xC3\xAD" "a %u/49", (unsigned)st->info.omer_day);
        nokia_draw_ascii(dev, 14, 133, 226, 150, om, f->meta, S30_OFFWHITE_888, ALIGN_LEFT);
    } else if (st->info.omer_eve > 0u) {
        char om[32];
        sdk_sprintf(om, "Esta noche: \xC3\x93mer %u/49", (unsigned)st->info.omer_eve);
        nokia_draw_ascii(dev, 14, 133, 226, 150, om, f->meta, S30_OFFWHITE_888, ALIGN_LEFT);
    } else {
        nokia_draw_ascii(dev, 14, 133, 226, 150,
                         jc_get_city(sms_v2_persist()->zman_city_idx)->name, f->meta, S30_SEC_888, ALIGN_LEFT);
    }

    /* Mini Zmanim summary card (y = 160..284) */
    nokia_draw_card(dev, 6, 160, 233, 284, 0u, S30_CARD_565, S30_SEP_565, 1u);
    nokia_draw_ascii(dev, 14, 164, 226, 182, "Horarios del d\xC3\xAD" "a", f->meta, S30_WHITE_888, ALIGN_LEFT);

    const SmsV2PersistNv *nv = sms_v2_persist();
    char s1[10], s2[10], s3[10], s4[10], s5[10], s6[10];
    char r1[42], r2[42], r3[42];
    jc_format_sec(st->z.alot_16_1, 0u, s1, 10u);
    jc_format_sec(st->z.netz, 0u, s2, 10u);
    jc_format_sec(jc_zmanim_primary_shema(&st->z, nv->zman_opinion_set & 3u), 0u, s3, 10u);
    jc_format_sec(st->z.chatzot, 0u, s4, 10u);
    jc_format_sec((st->info.flags & JC_FLAG_CANDLES) ? st->z.candles : st->z.shkia, 0u, s5, 10u);
    jc_format_sec(st->z.tzeit_8_5, 0u, s6, 10u);

    sdk_sprintf(r1, "Alot %s  |  Netz %s", s1, s2);
    sdk_sprintf(r2, "Shem\xC3\xA1 %s | Jatzot %s", s3, s4);
    sdk_sprintf(r3, "%s %s | Tzeit %s",
                (st->info.flags & JC_FLAG_CANDLES) ? "Velas" : "Shki\xC3\xA1", s5, s6);
    nokia_draw_ascii(dev, 14, 188, 226, 208, r1, f->meta, S30_OFFWHITE_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 14, 212, 226, 232, r2, f->meta, S30_OFFWHITE_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 14, 236, 226, 256, r3, f->meta,
                     (st->info.flags & JC_FLAG_CANDLES) ? S30_ZMAN_GOLD_888 : S30_ACCENT_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 14, 260, 226, 280, "Pulsa Centro/0 para ver todos", f->meta, S30_SEC_888, ALIGN_LEFT);

    nokia_draw_softkeys_ascii(dev, "Zmanim", "Zmanim", "Atr\xC3\xA1s", f);
}

static void hc_draw_holidays(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, HebrewCalState *st) {
    char yr[12];
    sdk_sprintf(yr, "%d", (int)st->hol_hy);
    nokia_draw_header_ascii(dev, "Festividades", yr, 1u, f);
    nokia_draw_body_bg(dev);

    const uint8 vis = 6u;
    if (st->hol_sel < st->hol_scroll) st->hol_scroll = st->hol_sel;
    if (st->hol_sel >= (uint8)(st->hol_scroll + vis)) st->hol_scroll = (uint8)(st->hol_sel - vis + 1u);

    for (uint8 v = 0u; v < vis; v++) {
        uint16 idx = (uint16)(st->hol_scroll + v);
        if (idx >= st->hol_count) break;
        const JcHolidayItem *it = &st->hols[idx];
        uint8 foc = (idx == (uint16)st->hol_sel) ? 1u : 0u;
        int32 y0 = 48 + (int32)v * 39;

        Color565 bg = foc ? S30_FOCUS_565 : S30_CARD_565;
        Color565 bd = foc ? S30_ACCENT_565 : ((it->flags & JC_FLAG_YOM_TOV) ? S30_ZMAN_GOLD_565 : S30_SEP_565);
        nokia_draw_card(dev, 6, y0, 229, y0 + 36, foc, bg, bd, 1u);
        nokia_draw_ascii(dev, 14, y0 + 2, 162, y0 + 18, it->name, f->meta,
                         foc ? S30_WHITE_888 : ((it->flags & JC_FLAG_FAST) ? S30_ERR_888 : S30_WHITE_888),
                         ALIGN_LEFT);
        nokia_draw_ascii(dev, 14, y0 + 19, 162, y0 + 34, it->heb_str, f->meta,
                         foc ? S30_OFFWHITE_888 : S30_SEC_888, ALIGN_LEFT);
        nokia_draw_ascii(dev, 164, y0 + 9, 224, y0 + 28, it->date_str, f->meta,
                         foc ? S30_WHITE_888 : S30_ACCENT_888, ALIGN_RIGHT);
    }
    nokia_draw_scrollbar(dev, 48, 284, st->hol_scroll, vis, st->hol_count);
    nokia_draw_softkeys_ascii(dev, "Ir", "Ir", "Atr\xC3\xA1s", f);
}

static void hc_draw_options(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, HebrewCalState *st) {
    uint8 il = hc_is_israel(sms_v2_persist());
    static const char *const kOpts[5] = {
        "Ir a Hoy", "Festividades del a\xC3\xB1o", "Ver Zmanim del d\xC3\xAD" "a", "Mes siguiente", "Tradici\xC3\xB3n"
    };
    nokia_draw_header_ascii(dev, "Opciones Luaj", NULL, 0u, f);
    nokia_draw_body_bg(dev);

    for (uint8 i = 0u; i < 5u; i++) {
        NokiaListItem it;
        sdk_SCI_MEMCLR(&it, sizeof(it));
        it.title_ascii = kOpts[i];
        it.focused = (i == st->opt_sel) ? 1u : 0u;
        if (i == 4u) {
            it.right_pill = il ? "Israel" : "Di\xC3\xA1spora";
            it.pill_bg = (i == st->opt_sel) ? S30_NOKIA_BLUE_565 : S30_PILL_BG_565;
            it.pill_border = (i == st->opt_sel) ? S30_ACCENT_565 : S30_SEP_565;
            it.pill_text = S30_WHITE_888;
        } else {
            it.show_chevron = (i == 1u || i == 2u) ? 1u : 0u;
        }
        nokia_draw_list_item(dev, 52 + (int32)i * 39, 36, &it, f);
    }
    nokia_draw_softkeys_ascii(dev, "Elegir", "Elegir", "Atr\xC3\xA1s", f);
}

static void hebrew_cal_draw(uint32 win_id, HebrewCalState *st) {
    (void)win_id;
    if (!st) return;
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    NokiaFontSizes f;
    nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &f);

    switch (st->view) {
        case HCV_DETAIL:   hc_draw_detail(&dev, &f, st);   break;
        case HCV_HOLIDAYS: hc_draw_holidays(&dev, &f, st); break;
        case HCV_OPTIONS:  hc_draw_options(&dev, &f, st);  break;
        default:           hc_draw_grid(&dev, &f, st);     break;
    }
    nokia_flush_lcd();
}

static void hc_step_month(HebrewCalState *st, int8 dir) {
    int32 y = st->h.hy;
    uint8 m = (dir >= 0) ? jc_heb_next_month(&y, st->h.hm) : jc_heb_prev_month(&y, st->h.hm);
    uint8 d = st->h.hd;
    uint8 md = jc_heb_month_days(y, m);
    if (d > md) d = md;
    st->rd = jc_heb_to_rd(y, m, d);
    hc_sync_day(st);
}

static uint32 hebrew_cal_win_proc(uint32 win_id, uint32 msg_id, uint32 param) {
    (void)param;
    HebrewCalState *st = (HebrewCalState *)msdk_mmk_get_win_add_data_ptr(MMI_WIN_ID(win_id));
    if (st && st->magic != HEBREW_CAL_STATE_MAGIC) st = NULL;

    switch (msg_id) {
        case MSG_OPEN_WINDOW:
            if (st) hc_sync_day(st);
            return 1u;

        case MSG_FULL_PAINT:
            if (st) hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_CLOSE_WINDOW:
            if (st) {
                st->magic = 0u;
                msdk_mmk_set_win_add_data(MMI_WIN_ID(win_id), 0u);
                sdk_SCI_FREE(st, __FILE__, __LINE__);
            }
            return 1u;

        case MSG_KEYDOWN_LEFT:
            if (!st) return 0u;
            if (st->view == HCV_GRID || st->view == HCV_DETAIL) {
                st->rd--;
                hc_sync_day(st);
            } else if (st->view == HCV_HOLIDAYS) {
                hc_load_holidays(st, st->hol_hy - 1);
            }
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_RIGHT:
            if (!st) return 0u;
            if (st->view == HCV_GRID || st->view == HCV_DETAIL) {
                st->rd++;
                hc_sync_day(st);
            } else if (st->view == HCV_HOLIDAYS) {
                hc_load_holidays(st, st->hol_hy + 1);
            }
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_UP:
            if (!st) return 0u;
            if (st->view == HCV_GRID) {
                st->rd -= 7;
                hc_sync_day(st);
            } else if (st->view == HCV_HOLIDAYS && st->hol_count > 0u) {
                st->hol_sel = (st->hol_sel == 0u) ? (uint8)(st->hol_count - 1u) : (uint8)(st->hol_sel - 1u);
            } else if (st->view == HCV_OPTIONS) {
                st->opt_sel = (st->opt_sel == 0u) ? 4u : (uint8)(st->opt_sel - 1u);
            }
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_DOWN:
            if (!st) return 0u;
            if (st->view == HCV_GRID) {
                st->rd += 7;
                hc_sync_day(st);
            } else if (st->view == HCV_HOLIDAYS && st->hol_count > 0u) {
                st->hol_sel = (uint8)((st->hol_sel + 1u) % st->hol_count);
            } else if (st->view == HCV_OPTIONS) {
                st->opt_sel = (uint8)((st->opt_sel + 1u) % 5u);
            }
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_1:
            if (!st || st->view != HCV_GRID) return 0u;
            hc_step_month(st, -1);
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_3:
            if (!st || st->view != HCV_GRID) return 0u;
            hc_step_month(st, +1);
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_4:
            if (!st || st->view != HCV_GRID) return 0u;
            st->rd = jc_heb_to_rd(st->h.hy - 1, st->h.hm == JC_HM_ADAR_II ? JC_HM_ADAR : st->h.hm, 1u);
            hc_sync_day(st);
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_6:
            if (!st || st->view != HCV_GRID) return 0u;
            st->rd = jc_heb_to_rd(st->h.hy + 1, st->h.hm == JC_HM_ADAR_II ? JC_HM_ADAR : st->h.hm, 1u);
            hc_sync_day(st);
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_STAR:
        case MSG_KEYDOWN_HASH:
            if (!st) return 0u;
            st->rd = jc_today_rd();
            st->view = HCV_GRID;
            hc_sync_day(st);
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_0:
            if (!st) return 0u;
            zmanim_open_for_rd(st->rd);
            return 1u;

        case MSG_KEYDOWN_OK:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
            if (!st) return 0u;
            if (st->view == HCV_GRID) {
                st->view = HCV_OPTIONS;
                hebrew_cal_draw(win_id, st);
                return 1u;
            } else if (st->view == HCV_DETAIL) {
                zmanim_open_for_rd(st->rd);
                return 1u;
            }
            goto hc_activate;
        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_MIDSK:
        hc_activate:
            if (!st) return 0u;
            if (st->view == HCV_GRID) {
                st->view = HCV_DETAIL;
            } else if (st->view == HCV_DETAIL) {
                zmanim_open_for_rd(st->rd);
                return 1u;
            } else if (st->view == HCV_HOLIDAYS && st->hol_sel < st->hol_count) {
                st->rd = st->hols[st->hol_sel].rd;
                st->view = HCV_GRID;
                hc_sync_day(st);
            } else if (st->view == HCV_OPTIONS) {
                if (st->opt_sel == 0u) {
                    st->rd = jc_today_rd();
                    st->view = HCV_GRID;
                    hc_sync_day(st);
                } else if (st->opt_sel == 1u) {
                    hc_load_holidays(st, st->h.hy);
                    st->view = HCV_HOLIDAYS;
                } else if (st->opt_sel == 2u) {
                    zmanim_open_for_rd(st->rd);
                    return 1u;
                } else if (st->opt_sel == 3u) {
                    hc_step_month(st, +1);
                    st->view = HCV_GRID;
                } else {
                    SmsV2PersistNv *nv = sms_v2_persist();
                    nv->heb_israel_mode = (nv->heb_israel_mode == 1u) ? 2u : 1u;
                    sms_v2_persist_save();
                    st->grid_hy = 0; /* force month cache refresh */
                    hc_sync_day(st);
                }
            }
            hebrew_cal_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
            if (!st) return 0u;
            if (st->view != HCV_GRID) {
                st->view = HCV_GRID;
                hebrew_cal_draw(win_id, st);
                return 1u;
            }
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;

        case MSG_KEYDOWN_RED:
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;

        default:
            break;
    }
    return 0u;
}

void hebrew_cal_open_for_rd(int32 rd) {
    if (msdk_mmk_is_open_win(WIN_ID_HEBREW_CAL_MAIN)) {
        msdk_mmk_close_win(WIN_ID_HEBREW_CAL_MAIN);
    }

    HebrewCalState *st = (HebrewCalState *)sdk_SCI_ALLOCA(sizeof(HebrewCalState), __FILE__, __LINE__);
    if (!st) return;
    sdk_SCI_MEMCLR(st, sizeof(HebrewCalState));
    st->magic = HEBREW_CAL_STATE_MAGIC;
    st->today_rd = jc_today_rd();
    st->rd = (rd > 0) ? rd : st->today_rd;

    static const uint32 win_tab[] = {
        WIN_TAG_FUNC, (uint32)hebrew_cal_win_proc,
        WIN_TAG_ID,   WIN_HEBREW_CAL_MAIN,
        WIN_TAG_END
    };
    MmiWinId wid = msdk_mmk_create_win(win_tab, (uint32)st);
    if (wid.raw == 0u) {
        st->magic = 0u;
        sdk_SCI_FREE(st, __FILE__, __LINE__);
    }
}

void hebrew_cal_open(void) {
    hebrew_cal_open_for_rd(0);
}

uint8 hebrew_cal_is_open(void) {
    return msdk_mmk_is_open_win(WIN_ID_HEBREW_CAL_MAIN);
}

void hebrew_cal_menu_entry(uint32 p1, uint32 p2) {
    (void)p1;
    (void)p2;
    hebrew_cal_open();
}
