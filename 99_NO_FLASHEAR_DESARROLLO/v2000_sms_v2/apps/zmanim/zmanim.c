#include "zmanim.h"
#include "../hebrew_cal/hebrew_cal.h"

/* =========================================================================
 * Zmanim — net.sf.times Style Halachic Times App for UNIWA V2000 (240x320)
 * - Chronological daily list + contextual Shabbat / Holiday / Fast times
 * - Past zmanim dimmed, next upcoming zman highlighted with live countdown
 * - Multi-opinion drill-down on OK/Center (GRA, MGA 72, MGA 16.1, Tanya)
 * - 20 cities (default Buenos Aires), Molad / Kiddush Levana, Persistent NV
 * - Zero .data / zero .bss / stack <= 512 B / full heap cleanup on close
 * ========================================================================= */

#define ZMANIM_STATE_MAGIC   0x6F710E61u
#define ZMANIM_MAX_ROWS      18u
#define ZMANIM_OPINION_MAX   8u
#define ZMANIM_TIMER_MS      60000u

typedef enum {
    ZVIEW_MAIN = 0,
    ZVIEW_OPINIONS = 1,
    ZVIEW_OPTIONS = 2,
    ZVIEW_CITIES = 3,
    ZVIEW_MOLAD = 4,
    ZVIEW_SETTINGS = 5
} ZmanView;

typedef enum {
    ZK_ALOT = 0,
    ZK_MISHEYAKIR,
    ZK_NETZ,
    ZK_SHEMA,
    ZK_TEFILA,
    ZK_CHAMETZ_EAT,
    ZK_CHAMETZ_BURN,
    ZK_CHATZOT,
    ZK_MINCHA_G,
    ZK_MINCHA_K,
    ZK_PLAG,
    ZK_CANDLES,
    ZK_SHKIA,
    ZK_TZEIT,
    ZK_HAVDALAH,
    ZK_CHANUKAH,
    ZK_CHATZOT_L
} ZmanKind;

typedef struct {
    uint8 kind;
    uint8 is_ctx;     /* contextual highlight (candles/havdalah/fast/chanukah/chametz) */
    int32 sec;
    char  label[24];
    char  sub[22];
} ZmanRow;

typedef struct {
    char  name[26];
    char  time_str[12];
    uint8 active;
} ZmanOpinionItem;

typedef struct {
    uint32          magic;
    int32           rd;
    int32           today_rd;
    int32           now_sec;
    uint8           view;
    uint8           timer_id;
    uint8           sel;
    uint8           scroll;
    uint8           opt_sel;
    uint8           city_sel;
    uint8           city_scroll;
    uint8           set_sel;
    uint8           op_sel;
    uint8           row_count;
    int8            next_idx;
    uint8           op_count;
    uint8           molad_scroll;
    JcGregDate      g;
    JcHebDate       h;
    JcDayInfo       info;
    JcZmanimDay     z;
    JcMolad         molad;
    ZmanRow         rows[ZMANIM_MAX_ROWS];
    ZmanOpinionItem ops[ZMANIM_OPINION_MAX];
} ZmanimState;

static const char *const kOpinionNames[4] = {
    "GRA (Vilna)", "MGA 72 min", "MGA 16.1\xC2\xB0", "Baal HaTanya"
};

static const char *const kVelasVals[5] = { "Auto (18m)", "18 min", "20 min", "30 min", "40 min" };
static const uint8 kVelasMinutes[5] = { 18u, 18u, 20u, 30u, 40u };

static uint8 zmanim_is_israel(uint8 city_idx, const SmsV2PersistNv *nv) {
    const JcCity *c = jc_get_city(city_idx);
    if (nv->heb_israel_mode == 1u) return 1u;
    if (nv->heb_israel_mode == 2u) return 0u;
    return c->is_israel;
}

static uint8 zmanim_candles_min(const SmsV2PersistNv *nv, uint8 city_idx) {
    if (nv->zman_candles_idx == 0u) {
        return (city_idx == 18u) ? 40u : 18u;
    }
    return kVelasMinutes[(nv->zman_candles_idx < 5u) ? nv->zman_candles_idx : 0u];
}

static uint8 zmanim_dst_mode(const SmsV2PersistNv *nv) {
    if (nv->zman_dst_hours > 0) return JC_DST_ON;
    if (nv->zman_dst_hours < 0) return JC_DST_OFF;
    return JC_DST_AUTO;
}

static void zmanim_add_row(ZmanimState *st, uint8 kind, const char *lbl,
                           const char *sub, int32 sec, uint8 is_ctx) {
    if (st->row_count >= ZMANIM_MAX_ROWS || sec < 0) return;
    ZmanRow *r = &st->rows[st->row_count++];
    r->kind = kind;
    r->is_ctx = is_ctx;
    r->sec = sec;
    sdk_sprintf(r->label, "%s", lbl);
    sdk_sprintf(r->sub, "%s", sub ? sub : "");
}

static void zmanim_refresh_clock(ZmanimState *st) {
    SCI_TIME_T t;
    sdk_SCI_MEMCLR(&t, sizeof(t));
    sdk_TM_GetTime(&t);
    if (t.hour < 24u && t.min < 60u && t.sec < 60u) {
        st->now_sec = (int32)t.hour * 3600 + (int32)t.min * 60 + (int32)t.sec;
    } else {
        st->now_sec = 43200;
    }
    st->today_rd = jc_today_rd();
}

static void zmanim_recalc(ZmanimState *st) {
    const SmsV2PersistNv *nv = sms_v2_persist();
    uint8 city = (nv->zman_city_idx < JC_CITY_COUNT) ? nv->zman_city_idx : 0u;
    uint8 il = zmanim_is_israel(city, nv);
    uint8 velas = zmanim_candles_min(nv, city);

    zmanim_refresh_clock(st);
    jc_rd_to_greg(st->rd, &st->g);
    jc_rd_to_heb(st->rd, &st->h);
    jc_get_day_info(st->rd, il, &st->info);
    jc_calc_zmanim(st->rd, city, zmanim_dst_mode(nv), velas, &st->z);
    jc_calc_molad(st->h.hy, st->h.hm, &st->molad);

    st->row_count = 0u;
    st->next_idx = -1;

    uint8 op = nv->zman_opinion_set & 3u;
    const char *op_tag = (op == JC_OPINION_MGA72) ? "MGA 72m" :
                         (op == JC_OPINION_MGA16) ? "MGA 16.1\xC2\xB0" :
                         (op == JC_OPINION_BAAL_HAT) ? "B. HaTanya" : "GRA";

    int32 alot_sec = (op == JC_OPINION_MGA72) ? st->z.alot_72m : st->z.alot_16_1;
    zmanim_add_row(st, ZK_ALOT, "Alot HaShajar", (op == JC_OPINION_MGA72) ? "72 min" : "16.1\xC2\xB0",
                   alot_sec, (st->info.flags & JC_FLAG_FAST) && st->h.hd != 9u ? 1u : 0u);

    if (st->info.flags & JC_FLAG_FAST) {
        /* Remind fast start when applicable (daytime fasts) */
        if (st->h.hm != JC_HM_AV && !(st->h.hm == JC_HM_TISHREI && st->h.hd == 10u)) {
            zmanim_add_row(st, ZK_ALOT, "Inicio del Ayuno", "Alba 16.1\xC2\xB0", st->z.alot_16_1, 1u);
        }
    }

    zmanim_add_row(st, ZK_MISHEYAKIR, "Misheyakir", "Talit y Tefil\xC3\xADn", st->z.misheyakir_11_5, 0u);
    zmanim_add_row(st, ZK_NETZ, "Netz HaJam\xC3\xA1", "Salida del sol", st->z.netz, 0u);
    zmanim_add_row(st, ZK_SHEMA, "Sof Zman Shem\xC3\xA1", op_tag, jc_zmanim_primary_shema(&st->z, op), 0u);
    zmanim_add_row(st, ZK_TEFILA, "Sof Zman Tefil\xC3\xA1", op_tag, jc_zmanim_primary_tefila(&st->z, op), 0u);

    if (st->info.flags & JC_FLAG_EREV_PESACH) {
        zmanim_add_row(st, ZK_CHAMETZ_EAT, "Fin Ajilat Jametz", "Hora 4 MGA", st->z.achilat_chametz, 1u);
        zmanim_add_row(st, ZK_CHAMETZ_BURN, "Fin Biur Jametz", "Hora 5 MGA", st->z.biur_chametz, 1u);
    }

    zmanim_add_row(st, ZK_CHATZOT, "Jatzot HaYom", "Mediod\xC3\xAD" "a solar", st->z.chatzot, 0u);
    zmanim_add_row(st, ZK_MINCHA_G, "Minj\xC3\xA1 Guedol\xC3\xA1", "+30m / 0.5h", st->z.mincha_gedola, 0u);
    zmanim_add_row(st, ZK_MINCHA_K, "Minj\xC3\xA1 Ketan\xC3\xA1", "9.5h zmaniot", st->z.mincha_ketana, 0u);
    zmanim_add_row(st, ZK_PLAG, "Plag HaMinj\xC3\xA1", "10.75h zmaniot", st->z.plag_hamincha, 0u);

    if ((st->info.flags & JC_FLAG_CANDLES) && st->g.wday != 6u) {
        char vbuf[22];
        sdk_sprintf(vbuf, "%u min antes", (unsigned)velas);
        zmanim_add_row(st, ZK_CANDLES, "Encendido de Velas", vbuf, st->z.candles, 1u);
    }

    zmanim_add_row(st, ZK_SHKIA, "Shki\xC3\xA1 HaJam\xC3\xA1", "Puesta del sol", st->z.shkia, 0u);

    if (st->info.chanukah_candles > 0u) {
        char csub[22];
        sdk_sprintf(csub, "Vela %u (%s)", (unsigned)st->info.chanukah_candles,
                    (st->g.wday == 5u) ? "antes velas" : "Tzeit");
        int32 csec = (st->g.wday == 5u) ? st->z.candles : st->z.tzeit_8_5;
        zmanim_add_row(st, ZK_CHANUKAH, "Velas de J\xC3\xA1nuca", csub, csec, 1u);
    }

    int32 tz_sec = jc_zmanim_primary_tzeit(&st->z, op, (st->info.flags & JC_FLAG_HAVDALAH) ? 1u : 0u);
    if (st->info.flags & JC_FLAG_HAVDALAH) {
        const char *hsub = (op == JC_OPINION_MGA72) ? "Rabenu Tam 72m" : "3 estrellas 8.5\xC2\xB0";
        zmanim_add_row(st, ZK_HAVDALAH, (st->g.wday == 6u) ? "Fin de Shabat" : "Fin de Yom Tov",
                       hsub, tz_sec, 1u);
    } else if (st->info.flags & JC_FLAG_FAST) {
        zmanim_add_row(st, ZK_TZEIT, "Fin del Ayuno", "Tzeit 8.5\xC2\xB0", st->z.tzeit_8_5, 1u);
    } else {
        zmanim_add_row(st, ZK_TZEIT, "Tzeit HaKojabim", "8.5\xC2\xB0", st->z.tzeit_8_5, 0u);
    }

    if (st->z.chatzot >= 0) {
        zmanim_add_row(st, ZK_CHATZOT_L, "Jatzot HaLaila", "Medianoche solar", st->z.chatzot_layla, 0u);
    }

    if (st->rd == st->today_rd) {
        for (uint8 i = 0u; i < st->row_count; i++) {
            /* Jatzot HaLaila at ~00:xx belongs to next night, skip for morning daytime next check unless last */
            if (st->rows[i].kind == ZK_CHATZOT_L && st->rows[i].sec < st->z.netz) continue;
            if (st->rows[i].sec >= st->now_sec) {
                st->next_idx = (int8)i;
                break;
            }
        }
    }
    if (st->sel >= st->row_count && st->row_count > 0u) st->sel = (uint8)(st->row_count - 1u);
    if (st->sel < st->scroll) st->scroll = st->sel;
}

static void zmanim_add_op(ZmanimState *st, const char *name, int32 sec, uint8 active, uint8 show_sec) {
    if (st->op_count >= ZMANIM_OPINION_MAX) return;
    ZmanOpinionItem *it = &st->ops[st->op_count++];
    sdk_sprintf(it->name, "%s", name);
    jc_format_sec(sec, show_sec, it->time_str, (uint16)sizeof(it->time_str));
    it->active = active;
}

static void zmanim_build_opinions(ZmanimState *st) {
    const SmsV2PersistNv *nv = sms_v2_persist();
    uint8 show_sec = (uint8)(nv->zman_flags & 1u);
    uint8 op = nv->zman_opinion_set & 3u;
    uint8 kind = (st->sel < st->row_count) ? st->rows[st->sel].kind : ZK_SHEMA;
    st->op_count = 0u;
    st->op_sel = 0u;

    switch (kind) {
        case ZK_ALOT:
            zmanim_add_op(st, "16.1\xC2\xB0 (MGA / Alot)", st->z.alot_16_1, op != JC_OPINION_MGA72, show_sec);
            zmanim_add_op(st, "18.0\xC2\xB0 (Astron\xC3\xB3m.)", st->z.alot_18, 0u, show_sec);
            zmanim_add_op(st, "19.8\xC2\xB0 (72m eq.)", st->z.alot_19_8, 0u, show_sec);
            zmanim_add_op(st, "72 min fijos", st->z.alot_72m, op == JC_OPINION_MGA72, show_sec);
            zmanim_add_op(st, "90 min fijos", st->z.alot_90m, 0u, show_sec);
            break;
        case ZK_MISHEYAKIR:
            zmanim_add_op(st, "11.5\xC2\xB0 (Est\xC3\xA1ndar)", st->z.misheyakir_11_5, 1u, show_sec);
            zmanim_add_op(st, "10.2\xC2\xB0 (Tard\xC3\xADo)", st->z.misheyakir_10_2, 0u, show_sec);
            break;
        case ZK_NETZ:
            zmanim_add_op(st, "Mishor (Nivel mar)", st->z.netz, 1u, show_sec);
            zmanim_add_op(st, "Visible (Elevaci\xC3\xB3n)", st->z.netz_elev, 0u, show_sec);
            zmanim_add_op(st, "Shaa Zmanit (GRA)", st->z.shaa_zmanit_gra, 0u, 1u);
            zmanim_add_op(st, "Shaa Zmanit (MGA)", st->z.shaa_zmanit_mga, 0u, 1u);
            break;
        case ZK_SHEMA:
            zmanim_add_op(st, "GRA (Vilna)", st->z.shema_gra, op == JC_OPINION_GRA, show_sec);
            zmanim_add_op(st, "MGA 72 min", st->z.shema_mga72, op == JC_OPINION_MGA72, show_sec);
            zmanim_add_op(st, "MGA 16.1\xC2\xB0", st->z.shema_mga16, op == JC_OPINION_MGA16, show_sec);
            zmanim_add_op(st, "Baal HaTanya", st->z.shema_tanya, op == JC_OPINION_BAAL_HAT, show_sec);
            break;
        case ZK_TEFILA:
            zmanim_add_op(st, "GRA (Vilna)", st->z.tefila_gra, op == JC_OPINION_GRA, show_sec);
            zmanim_add_op(st, "MGA 72 min", st->z.tefila_mga72, op == JC_OPINION_MGA72, show_sec);
            zmanim_add_op(st, "MGA 16.1\xC2\xB0", st->z.tefila_mga16, op == JC_OPINION_MGA16, show_sec);
            zmanim_add_op(st, "Baal HaTanya", st->z.tefila_tanya, op == JC_OPINION_BAAL_HAT, show_sec);
            break;
        case ZK_SHKIA:
            zmanim_add_op(st, "Mishor (Nivel mar)", st->z.shkia, 1u, show_sec);
            zmanim_add_op(st, "Visible (Elevaci\xC3\xB3n)", st->z.shkia_elev, 0u, show_sec);
            break;
        case ZK_TZEIT:
        case ZK_HAVDALAH:
            zmanim_add_op(st, "8.5\xC2\xB0 (Est\xC3\xA1ndar)", st->z.tzeit_8_5, op == JC_OPINION_GRA || op == JC_OPINION_MGA16, show_sec);
            zmanim_add_op(st, "6.45\xC2\xB0 (Geonim)", st->z.tzeit_6_45, op == JC_OPINION_BAAL_HAT, show_sec);
            zmanim_add_op(st, "42 min post Shki\xC3\xA1", st->z.tzeit_42m, 0u, show_sec);
            zmanim_add_op(st, "50 min post Shki\xC3\xA1", st->z.tzeit_50m, 0u, show_sec);
            zmanim_add_op(st, "Rabenu Tam 72 min", st->z.tzeit_rt72, op == JC_OPINION_MGA72, show_sec);
            break;
        default:
            zmanim_add_op(st, st->rows[st->sel].label, st->rows[st->sel].sec, 1u, show_sec);
            zmanim_add_op(st, "Shaa Zmanit (GRA)", st->z.shaa_zmanit_gra, 0u, 1u);
            zmanim_add_op(st, "Shaa Zmanit (MGA)", st->z.shaa_zmanit_mga, 0u, 1u);
            break;
    }
}

/* ---------- Drawing ---------- */

static void zmanim_draw_main(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, ZmanimState *st) {
    const SmsV2PersistNv *nv = sms_v2_persist();
    uint8 city_idx = (nv->zman_city_idx < JC_CITY_COUNT) ? nv->zman_city_idx : 0u;
    const JcCity *city = jc_get_city(city_idx);
    uint8 is_today = (st->rd == st->today_rd) ? 1u : 0u;

    char badge[16];
    sdk_sprintf(badge, "%s%s", city->country, st->z.dst_applied_min ? "+1" : "");
    nokia_draw_header_ascii(dev, "Zmanim", badge, is_today, f);
    nokia_draw_body_bg(dev);

    /* Top summary banner (y = 46..84) */
    Color565 b_bg = S30_CARD_565;
    Color565 b_bd = (st->info.flags & (JC_FLAG_SHABBAT | JC_FLAG_YOM_TOV)) ? S30_ZMAN_GOLD_565 : S30_SEP_565;
    nokia_draw_card(dev, 6, 46, 233, 84, 0u, b_bg, b_bd, 1u);

    char dline[40];
    sdk_sprintf(dline, "%s %u %s \xC2\xB7 %u %s",
                jc_wday_short(st->g.wday), (unsigned)st->g.gd, jc_greg_month_short(st->g.gm),
                (unsigned)st->h.hd, jc_heb_month_short(st->h.hm, st->h.leap));
    nokia_draw_ascii(dev, 12, 48, 136, 64, dline, f->meta, S30_WHITE_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 138, 48, 228, 64, city->name, f->meta, S30_ACCENT_888, ALIGN_RIGHT);

    char subline[76];
    if (st->info.holiday_name[0]) {
        if (st->info.parasha_name[0]) {
            sdk_sprintf(subline, "%s \xC2\xB7 %s", st->info.holiday_name, st->info.parasha_name);
        } else {
            sdk_sprintf(subline, "%s", st->info.holiday_name);
        }
    } else if (st->info.parasha_name[0]) {
        sdk_sprintf(subline, "Parash\xC3\xA1 %s", st->info.parasha_name);
    } else {
        sdk_sprintf(subline, "A\xC3\xB1o %d", (int)st->h.hy);
    }
    if (st->info.omer_day > 0u) {
        sdk_sprintf(subline, "\xC3\x93mer D\xC3\xAD" "a %u \xC2\xB7 %s", (unsigned)st->info.omer_day,
                    st->info.parasha_name[0] ? st->info.parasha_name : "P\xC3\xA9saj");
    }
    nokia_draw_ascii(dev, 12, 65, 228, 82, subline, f->meta,
                     (st->info.flags & (JC_FLAG_YOM_TOV | JC_FLAG_SHABBAT)) ? S30_ZMAN_GOLD_888 : S30_OFFWHITE_888,
                     ALIGN_LEFT);

    /* Scrollable list (y = 88..286, 6 visible rows x 33 px = 198 px) */
    const uint8 vis = 6u;
    if (st->sel < st->scroll) st->scroll = st->sel;
    if (st->sel >= (uint8)(st->scroll + vis)) st->scroll = (uint8)(st->sel - vis + 1u);

    for (uint8 v = 0u; v < vis; v++) {
        uint8 idx = (uint8)(st->scroll + v);
        if (idx >= st->row_count) break;
        const ZmanRow *r = &st->rows[idx];
        int32 y0 = 88 + (int32)v * 33;
        int32 y1 = y0 + 31;
        uint8 focused = (idx == st->sel) ? 1u : 0u;
        uint8 is_next = (is_today && (int8)idx == st->next_idx) ? 1u : 0u;
        uint8 is_past = (is_today && st->next_idx >= 0 && (int8)idx < st->next_idx) ? 1u : 0u;

        Color565 bg = focused ? S30_FOCUS_565 : (is_next ? S30_ZMAN_NEXT_565 : S30_CARD_565);
        Color565 bd = focused ? S30_ACCENT_565 : (is_next ? S30_ACCENT_565 : S30_SEP_565);
        nokia_draw_card(dev, 6, y0, 229, y1, focused, bg, bd, 1u);

        if (is_next || r->is_ctx) {
            nokia_draw_rect(dev, 6, y0 + 2, 9, y1 - 2,
                            r->is_ctx ? S30_ZMAN_GOLD_565 : S30_ACCENT_565);
        }

        Color888 tc_lbl = focused ? S30_WHITE_888 : (is_past ? S30_ZMAN_PAST_888 : S30_WHITE_888);
        Color888 tc_sub = focused ? S30_OFFWHITE_888 : (is_past ? S30_ZMAN_PAST_888 : S30_SEC_888);
        Color888 tc_tm  = focused ? S30_WHITE_888 :
                          (is_next ? S30_ACCENT_888 :
                           (r->is_ctx ? S30_ZMAN_GOLD_888 : (is_past ? S30_ZMAN_PAST_888 : S30_OFFWHITE_888)));

        nokia_draw_ascii(dev, 14, y0 + 2, 150, y0 + 17, r->label, f->meta, tc_lbl, ALIGN_LEFT);

        if (is_next) {
            char cdown[20];
            jc_format_countdown(r->sec - st->now_sec, cdown, (uint16)sizeof(cdown));
            char sub_cd[36];
            sdk_sprintf(sub_cd, "Pr\xC3\xB3x \xC2\xB7 %s", cdown);
            nokia_draw_ascii(dev, 14, y0 + 16, 150, y1 - 1, sub_cd, f->meta,
                             focused ? S30_WHITE_888 : S30_ACCENT_888, ALIGN_LEFT);
        } else {
            nokia_draw_ascii(dev, 14, y0 + 16, 150, y1 - 1, r->sub, f->meta, tc_sub, ALIGN_LEFT);
        }

        char tbuf[12];
        jc_format_sec(r->sec, (uint8)(nv->zman_flags & 1u), tbuf, (uint16)sizeof(tbuf));
        nokia_draw_ascii(dev, 152, y0 + 6, 224, y0 + 26, tbuf, f->body, tc_tm, ALIGN_RIGHT);
    }

    nokia_draw_scrollbar(dev, 88, 286, st->scroll, vis, st->row_count);
    nokia_draw_softkeys_ascii(dev, "Opciones", "Opiniones", "Atr\xC3\xA1s", f);
}

static void zmanim_draw_opinions(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, ZmanimState *st) {
    const ZmanRow *r = (st->sel < st->row_count) ? &st->rows[st->sel] : NULL;
    nokia_draw_header_ascii(dev, r ? r->label : "Opiniones", "Halaj\xC3\xA1", 1u, f);
    nokia_draw_body_bg(dev);

    char sub[40];
    sdk_sprintf(sub, "%s %u %s \xC2\xB7 %s", jc_wday_short(st->g.wday),
                (unsigned)st->g.gd, jc_greg_month_short(st->g.gm),
                jc_get_city(sms_v2_persist()->zman_city_idx)->name);
    nokia_draw_ascii(dev, 10, 48, 230, 66, sub, f->meta, S30_SEC_888, ALIGN_LEFT);

    for (uint8 i = 0u; i < st->op_count && i < 6u; i++) {
        int32 y0 = 70 + (int32)i * 35;
        uint8 foc = (i == st->op_sel) ? 1u : 0u;
        Color565 bg = foc ? S30_FOCUS_565 : S30_CARD_565;
        Color565 bd = foc ? S30_ACCENT_565 : (st->ops[i].active ? S30_ACCENT_565 : S30_SEP_565);
        nokia_draw_card(dev, 8, y0, 231, y0 + 32, foc, bg, bd, 1u);
        nokia_draw_ascii(dev, 16, y0 + 7, 152, y0 + 26, st->ops[i].name, f->meta,
                         foc ? S30_WHITE_888 : (st->ops[i].active ? S30_ACCENT_888 : S30_OFFWHITE_888),
                         ALIGN_LEFT);
        nokia_draw_ascii(dev, 154, y0 + 6, 224, y0 + 26, st->ops[i].time_str, f->body,
                         foc ? S30_WHITE_888 : S30_WHITE_888, ALIGN_RIGHT);
    }

    nokia_draw_softkeys_ascii(dev, "Cal.Heb", "Ok", "Atr\xC3\xA1s", f);
}

static void zmanim_draw_options(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, ZmanimState *st) {
    static const char *const kOpts[5] = {
        "Ir a Hoy", "Cambiar ciudad (*)", "Abrir Cal. Hebreo", "Molad y Kidush Levan\xC3\xA1", "Ajustes hal\xC3\xA1jicos"
    };
    nokia_draw_header_ascii(dev, "Opciones Zmanim", NULL, 0u, f);
    nokia_draw_body_bg(dev);

    for (uint8 i = 0u; i < 5u; i++) {
        NokiaListItem it;
        sdk_SCI_MEMCLR(&it, sizeof(it));
        it.title_ascii = kOpts[i];
        it.focused = (i == st->opt_sel) ? 1u : 0u;
        it.show_chevron = (i >= 1u) ? 1u : 0u;
        nokia_draw_list_item(dev, 52 + (int32)i * 38, 35, &it, f);
    }
    nokia_draw_softkeys_ascii(dev, "Elegir", "Elegir", "Atr\xC3\xA1s", f);
}

static void zmanim_draw_cities(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, ZmanimState *st) {
    const uint8 vis = 5u;
    if (st->city_sel < st->city_scroll) st->city_scroll = st->city_sel;
    if (st->city_sel >= (uint8)(st->city_scroll + vis)) st->city_scroll = (uint8)(st->city_sel - vis + 1u);

    nokia_draw_header_ascii(dev, "Elegir Ciudad", "20", 1u, f);
    nokia_draw_body_bg(dev);

    uint8 cur = sms_v2_persist()->zman_city_idx;
    for (uint8 v = 0u; v < vis; v++) {
        uint8 idx = (uint8)(st->city_scroll + v);
        if (idx >= JC_CITY_COUNT) break;
        const JcCity *c = jc_get_city(idx);
        NokiaListItem it;
        sdk_SCI_MEMCLR(&it, sizeof(it));
        it.title_ascii = c->name;
        it.subtitle_ascii = c->country;
        it.focused = (idx == st->city_sel) ? 1u : 0u;
        it.accent_dot = (idx == cur) ? 1u : 0u;
        it.right_pill = (idx == cur) ? "Act" : NULL;
        it.pill_bg = S30_NOKIA_BLUE_565;
        it.pill_border = S30_ACCENT_565;
        it.pill_text = S30_WHITE_888;
        nokia_draw_list_item(dev, 48 + (int32)v * 46, 43, &it, f);
    }
    nokia_draw_scrollbar(dev, 48, 284, st->city_scroll, vis, JC_CITY_COUNT);
    nokia_draw_softkeys_ascii(dev, "Elegir", "Elegir", "Atr\xC3\xA1s", f);
}

static void zmanim_draw_molad(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, ZmanimState *st) {
    nokia_draw_header_ascii(dev, "Molad & Luna", jc_heb_month_short(st->h.hm, st->h.leap), 0u, f);
    nokia_draw_body_bg(dev);

    JcGregDate gm, ks, ka, ke;
    jc_rd_to_greg(st->molad.rd_molad, &gm);
    jc_rd_to_greg(st->molad.rd_kl_start, &ks);
    jc_rd_to_greg(st->molad.rd_kl_ashk, &ka);
    jc_rd_to_greg(st->molad.rd_kl_end, &ke);

    nokia_draw_card(dev, 6, 48, 233, 148, 1u, S30_CARD_565, S30_ACCENT_565, 1u);
    char hdr[36], l1[40], l2[40];
    sdk_sprintf(hdr, "Molad %s %d", jc_heb_month_name(st->h.hm, st->h.leap), (int)st->h.hy);
    sdk_sprintf(l1, "%s %02u/%02u/%d", jc_wday_name(st->molad.wday),
                (unsigned)gm.gd, (unsigned)gm.gm, (int)gm.gy);
    sdk_sprintf(l2, "%02u:%02u y %u jalakim", (unsigned)st->molad.hour,
                (unsigned)st->molad.min, (unsigned)st->molad.chalakim);
    nokia_draw_ascii(dev, 14, 54, 226, 74, hdr, f->body, S30_ACCENT_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 14, 78, 226, 98, l1, f->body, S30_WHITE_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 14, 102, 226, 122, l2, f->body, S30_ZMAN_GOLD_888, ALIGN_LEFT);

    nokia_draw_card(dev, 6, 156, 233, 272, 0u, S30_CARD_565, S30_SEP_565, 1u);
    nokia_draw_ascii(dev, 14, 162, 226, 182, "Kidush Levan\xC3\xA1", f->body, S30_WHITE_888, ALIGN_LEFT);
    char k1[36], k2[36], k3[36];
    sdk_sprintf(k1, "Inicio (3d): %02u/%02u/%d", (unsigned)ks.gd, (unsigned)ks.gm, (int)ks.gy);
    sdk_sprintf(k2, "Ashk. (7d):  %02u/%02u/%d", (unsigned)ka.gd, (unsigned)ka.gm, (int)ka.gy);
    sdk_sprintf(k3, "Cierre (15d):%02u/%02u/%d", (unsigned)ke.gd, (unsigned)ke.gm, (int)ke.gy);
    nokia_draw_ascii(dev, 14, 186, 226, 204, k1, f->meta, S30_OFFWHITE_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 14, 208, 226, 226, k2, f->meta, S30_OFFWHITE_888, ALIGN_LEFT);
    nokia_draw_ascii(dev, 14, 230, 226, 248, k3, f->meta, S30_ZMAN_GOLD_888, ALIGN_LEFT);

    nokia_draw_softkeys_ascii(dev, "Mes -", "Hoy", "Atr\xC3\xA1s", f);
}

static void zmanim_draw_settings(const GUI_LCD_DEV_INFO *dev, const NokiaFontSizes *f, ZmanimState *st) {
    const SmsV2PersistNv *nv = sms_v2_persist();
    uint8 city_idx = (nv->zman_city_idx < JC_CITY_COUNT) ? nv->zman_city_idx : 0u;
    const JcCity *c = jc_get_city(city_idx);
    uint8 v_idx = (nv->zman_candles_idx < 5u) ? nv->zman_candles_idx : 0u;
    const char *il_str = (nv->heb_israel_mode == 1u) ? "Israel" : (nv->heb_israel_mode == 2u ? "Di\xC3\xA1spora" : (c->is_israel ? "Auto(IL)" : "Auto(Dia)"));
    const char *dst_str = (nv->zman_dst_hours > 0) ? "+1h (Ver)" : ((nv->zman_dst_hours < 0) ? "No (Std)" : "Auto");

    nokia_draw_header_ascii(dev, "Ajustes Zmanim", NULL, 0u, f);
    nokia_draw_body_bg(dev);

    static const char *const kLabels[6] = {
        "Ciudad", "Opini\xC3\xB3n", "Velas", "Horario DST", "Tradici\xC3\xB3n", "Segundos"
    };
    const char *vals[6];
    vals[0] = c->name;
    vals[1] = kOpinionNames[nv->zman_opinion_set & 3u];
    vals[2] = (v_idx == 0u && city_idx == 18u) ? "Auto (40m)" : kVelasVals[v_idx];
    vals[3] = dst_str;
    vals[4] = il_str;
    vals[5] = (nv->zman_flags & 1u) ? "S\xC3\xAD" : "No";

    for (uint8 i = 0u; i < 6u; i++) {
        NokiaListItem it;
        sdk_SCI_MEMCLR(&it, sizeof(it));
        it.title_ascii = kLabels[i];
        it.right_pill = vals[i];
        it.focused = (i == st->set_sel) ? 1u : 0u;
        it.pill_bg = (i == st->set_sel) ? S30_NOKIA_BLUE_565 : S30_PILL_BG_565;
        it.pill_border = (i == st->set_sel) ? S30_ACCENT_565 : S30_SEP_565;
        it.pill_text = S30_WHITE_888;
        nokia_draw_list_item(dev, 48 + (int32)i * 39, 36, &it, f);
    }
    nokia_draw_softkeys_ascii(dev, "Cambiar", "Cambiar", "Atr\xC3\xA1s", f);
}

static void zmanim_draw(uint32 win_id, ZmanimState *st) {
    (void)win_id;
    if (!st) return;
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    NokiaFontSizes f;
    nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &f);

    switch (st->view) {
        case ZVIEW_OPINIONS: zmanim_draw_opinions(&dev, &f, st); break;
        case ZVIEW_OPTIONS:  zmanim_draw_options(&dev, &f, st);  break;
        case ZVIEW_CITIES:   zmanim_draw_cities(&dev, &f, st);   break;
        case ZVIEW_MOLAD:    zmanim_draw_molad(&dev, &f, st);    break;
        case ZVIEW_SETTINGS: zmanim_draw_settings(&dev, &f, st); break;
        default:             zmanim_draw_main(&dev, &f, st);     break;
    }
    nokia_flush_lcd();
}

static void zmanim_cycle_setting(ZmanimState *st, int8 dir) {
    SmsV2PersistNv *nv = sms_v2_persist();
    switch (st->set_sel) {
        case 0u:
            nv->zman_city_idx = (uint8)((nv->zman_city_idx + JC_CITY_COUNT + dir) % JC_CITY_COUNT);
            break;
        case 1u:
            nv->zman_opinion_set = (uint8)((nv->zman_opinion_set + 4 + dir) % 4);
            break;
        case 2u:
            nv->zman_candles_idx = (uint8)((nv->zman_candles_idx + 5 + dir) % 5);
            break;
        case 3u:
            if (dir >= 0) {
                nv->zman_dst_hours = (nv->zman_dst_hours == 0) ? 1 : ((nv->zman_dst_hours > 0) ? -1 : 0);
            } else {
                nv->zman_dst_hours = (nv->zman_dst_hours == 0) ? -1 : ((nv->zman_dst_hours < 0) ? 1 : 0);
            }
            break;
        case 4u:
            nv->heb_israel_mode = (uint8)((nv->heb_israel_mode + 3 + dir) % 3);
            break;
        case 5u:
            nv->zman_flags ^= 1u;
            break;
        default:
            break;
    }
    sms_v2_persist_save();
    zmanim_recalc(st);
}

static uint32 zmanim_win_proc(uint32 win_id, uint32 msg_id, uint32 param) {
    ZmanimState *st = (ZmanimState *)msdk_mmk_get_win_add_data_ptr(MMI_WIN_ID(win_id));
    if (st && st->magic != ZMANIM_STATE_MAGIC) st = NULL;

    switch (msg_id) {
        case MSG_OPEN_WINDOW:
            if (st) {
                zmanim_recalc(st);
                if (st->next_idx >= 0) st->sel = (uint8)st->next_idx;
                st->timer_id = msdk_mmk_start_win_timer(MMI_WIN_ID(win_id), ZMANIM_TIMER_MS, 1u, __FILE__, __LINE__);
            }
            return 1u;

        case MSG_FULL_PAINT:
            if (st) zmanim_draw(win_id, st);
            return 1u;

        case MSG_TIMER:
            if (st && param == (uint32)st->timer_id && st->view == ZVIEW_MAIN) {
                zmanim_recalc(st);
                zmanim_draw(win_id, st);
            }
            return 1u;

        case MSG_CLOSE_WINDOW:
            if (st) {
                if (st->timer_id) {
                    msdk_mmk_stop_timer(st->timer_id);
                    st->timer_id = 0u;
                }
                st->magic = 0u;
                msdk_mmk_set_win_add_data(MMI_WIN_ID(win_id), 0u);
                sdk_SCI_FREE(st, __FILE__, __LINE__);
            }
            return 1u;

        case MSG_KEYDOWN_UP:
            if (!st) return 0u;
            if (st->view == ZVIEW_MAIN && st->row_count > 0u) {
                st->sel = (st->sel == 0u) ? (uint8)(st->row_count - 1u) : (uint8)(st->sel - 1u);
            } else if (st->view == ZVIEW_OPINIONS && st->op_count > 0u) {
                st->op_sel = (st->op_sel == 0u) ? (uint8)(st->op_count - 1u) : (uint8)(st->op_sel - 1u);
            } else if (st->view == ZVIEW_OPTIONS) {
                st->opt_sel = (st->opt_sel == 0u) ? 4u : (uint8)(st->opt_sel - 1u);
            } else if (st->view == ZVIEW_CITIES) {
                st->city_sel = (st->city_sel == 0u) ? (uint8)(JC_CITY_COUNT - 1u) : (uint8)(st->city_sel - 1u);
            } else if (st->view == ZVIEW_SETTINGS) {
                st->set_sel = (st->set_sel == 0u) ? 5u : (uint8)(st->set_sel - 1u);
            }
            zmanim_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_DOWN:
            if (!st) return 0u;
            if (st->view == ZVIEW_MAIN && st->row_count > 0u) {
                st->sel = (uint8)((st->sel + 1u) % st->row_count);
            } else if (st->view == ZVIEW_OPINIONS && st->op_count > 0u) {
                st->op_sel = (uint8)((st->op_sel + 1u) % st->op_count);
            } else if (st->view == ZVIEW_OPTIONS) {
                st->opt_sel = (uint8)((st->opt_sel + 1u) % 5u);
            } else if (st->view == ZVIEW_CITIES) {
                st->city_sel = (uint8)((st->city_sel + 1u) % JC_CITY_COUNT);
            } else if (st->view == ZVIEW_SETTINGS) {
                st->set_sel = (uint8)((st->set_sel + 1u) % 6u);
            }
            zmanim_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_LEFT:
            if (!st) return 0u;
            if (st->view == ZVIEW_MAIN) {
                st->rd--;
                zmanim_recalc(st);
            } else if (st->view == ZVIEW_MOLAD) {
                int32 y = st->h.hy;
                uint8 pm = jc_heb_prev_month(&y, st->h.hm);
                st->rd = jc_heb_to_rd(y, pm, 1u);
                zmanim_recalc(st);
            } else if (st->view == ZVIEW_SETTINGS) {
                zmanim_cycle_setting(st, -1);
            }
            zmanim_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_RIGHT:
            if (!st) return 0u;
            if (st->view == ZVIEW_MAIN) {
                st->rd++;
                zmanim_recalc(st);
            } else if (st->view == ZVIEW_MOLAD) {
                int32 y = st->h.hy;
                uint8 nm = jc_heb_next_month(&y, st->h.hm);
                st->rd = jc_heb_to_rd(y, nm, 1u);
                zmanim_recalc(st);
            } else if (st->view == ZVIEW_SETTINGS) {
                zmanim_cycle_setting(st, +1);
            }
            zmanim_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_STAR:
            if (!st) return 0u;
            st->city_sel = sms_v2_persist()->zman_city_idx;
            st->view = ZVIEW_CITIES;
            zmanim_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_HASH:
            if (!st) return 0u;
            st->rd = jc_today_rd();
            st->view = ZVIEW_MAIN;
            zmanim_recalc(st);
            if (st->next_idx >= 0) st->sel = (uint8)st->next_idx;
            zmanim_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_0:
            if (!st) return 0u;
            hebrew_cal_open_for_rd(st->rd);
            return 1u;

        case MSG_KEYDOWN_OK:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
            if (!st) return 0u;
            if (st->view == ZVIEW_MAIN) {
                st->view = ZVIEW_OPTIONS;
            } else if (st->view == ZVIEW_OPINIONS) {
                hebrew_cal_open_for_rd(st->rd);
                return 1u;
            } else if (st->view == ZVIEW_MOLAD) {
                int32 y = st->h.hy;
                uint8 pm = jc_heb_prev_month(&y, st->h.hm);
                st->rd = jc_heb_to_rd(y, pm, 1u);
                zmanim_recalc(st);
            } else {
                goto handle_activate;
            }
            zmanim_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_MIDSK:
        handle_activate:
            if (!st) return 0u;
            if (st->view == ZVIEW_MAIN) {
                zmanim_build_opinions(st);
                st->view = ZVIEW_OPINIONS;
            } else if (st->view == ZVIEW_OPINIONS) {
                st->view = ZVIEW_MAIN;
            } else if (st->view == ZVIEW_OPTIONS) {
                if (st->opt_sel == 0u) {
                    st->rd = jc_today_rd();
                    st->view = ZVIEW_MAIN;
                    zmanim_recalc(st);
                } else if (st->opt_sel == 1u) {
                    st->city_sel = sms_v2_persist()->zman_city_idx;
                    st->view = ZVIEW_CITIES;
                } else if (st->opt_sel == 2u) {
                    hebrew_cal_open_for_rd(st->rd);
                    return 1u;
                } else if (st->opt_sel == 3u) {
                    st->view = ZVIEW_MOLAD;
                } else {
                    st->view = ZVIEW_SETTINGS;
                }
            } else if (st->view == ZVIEW_CITIES) {
                sms_v2_persist()->zman_city_idx = st->city_sel;
                sms_v2_persist_save();
                st->view = ZVIEW_MAIN;
                zmanim_recalc(st);
            } else if (st->view == ZVIEW_MOLAD) {
                st->rd = jc_today_rd();
                zmanim_recalc(st);
            } else if (st->view == ZVIEW_SETTINGS) {
                if (st->set_sel == 0u) {
                    st->city_sel = sms_v2_persist()->zman_city_idx;
                    st->view = ZVIEW_CITIES;
                } else {
                    zmanim_cycle_setting(st, +1);
                }
            }
            zmanim_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
            if (!st) return 0u;
            if (st->view != ZVIEW_MAIN) {
                st->view = ZVIEW_MAIN;
                zmanim_draw(win_id, st);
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

void zmanim_open_for_rd(int32 rd) {
    if (msdk_mmk_is_open_win(WIN_ID_ZMANIM_MAIN)) {
        msdk_mmk_close_win(WIN_ID_ZMANIM_MAIN);
    }

    ZmanimState *st = (ZmanimState *)sdk_SCI_ALLOCA(sizeof(ZmanimState), __FILE__, __LINE__);
    if (!st) return;
    sdk_SCI_MEMCLR(st, sizeof(ZmanimState));
    st->magic = ZMANIM_STATE_MAGIC;
    st->today_rd = jc_today_rd();
    st->rd = (rd > 0) ? rd : st->today_rd;

    static const uint32 win_tab[] = {
        WIN_TAG_FUNC, (uint32)zmanim_win_proc,
        WIN_TAG_ID,   WIN_ZMANIM_MAIN,
        WIN_TAG_END
    };
    MmiWinId wid = msdk_mmk_create_win(win_tab, (uint32)st);
    if (wid.raw == 0u) {
        st->magic = 0u;
        sdk_SCI_FREE(st, __FILE__, __LINE__);
    }
}

void zmanim_open(void) {
    zmanim_open_for_rd(0);
}

uint8 zmanim_is_open(void) {
    return msdk_mmk_is_open_win(WIN_ID_ZMANIM_MAIN);
}

void zmanim_menu_entry(uint32 p1, uint32 p2) {
    (void)p1;
    (void)p2;
    zmanim_open();
}
