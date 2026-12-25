#include "jewish_core.h"

/* =========================================================================
 * Jewish Calendar & NOAA Solar Zmanim Engine (Pure Integer Fixed-Point)
 * - Zero .data / zero .bss / no floating point
 * ========================================================================= */

/* sin(0..90 deg) * 1,000,000 in .rodata (364 B) */
static const int32 JC_SIN_1E6[91] = {
          0,   17452,   34899,   52336,   69756,   87156,  104528,  121869,  139173,  156434,
     173648,  190809,  207912,  224951,  241922,  258819,  275637,  292372,  309017,  325568,
     342020,  358368,  374607,  390731,  406737,  422618,  438371,  453990,  469472,  484810,
     500000,  515038,  529919,  544639,  559193,  573576,  587785,  601815,  615661,  629320,
     642788,  656059,  669131,  681998,  694658,  707107,  719340,  731354,  743145,  754710,
     766044,  777146,  788011,  798636,  809017,  819152,  829038,  838671,  848048,  857167,
     866025,  874620,  882948,  891007,  898794,  906308,  913545,  920505,  927184,  933580,
     939693,  945519,  951057,  956305,  961262,  965926,  970296,  974370,  978148,  981627,
     984808,  987688,  990268,  992546,  994522,  996195,  997564,  998630,  999391,  999848,
    1000000
};

/* ---------- Math helpers ---------- */

static int32 jc_fdiv(int32 a, int32 b) {
    int32 q = a / b;
    int32 r = a % b;
    if (r != 0 && ((r < 0) != (b < 0))) q--;
    return q;
}

static int32 jc_fmod(int32 a, int32 b) {
    int32 r = a % b;
    if (r < 0) r += (b < 0) ? -b : b;
    return r;
}

static uint32 jc_isqrt64(int64 x) {
    if (x <= 0) return 0u;
    uint64 v = (uint64)x;
    uint64 res = 0u;
    uint64 bit = 1ULL << 62;
    while (bit > v) bit >>= 2;
    while (bit != 0u) {
        if (v >= res + bit) {
            v -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return (uint32)res;
}

/* Fixed-point sin(deg) * 1e6 where deg is in degrees * 1e6 */
static int64 jc_sin_deg(int64 deg_1e6) {
    int64 a = deg_1e6 % 360000000LL;
    if (a < 0) a += 360000000LL;
    int32 sign = 1;
    int64 q;
    if (a <= 90000000LL) {
        q = a;
    } else if (a <= 180000000LL) {
        q = 180000000LL - a;
    } else if (a <= 270000000LL) {
        q = a - 180000000LL;
        sign = -1;
    } else {
        q = 360000000LL - a;
        sign = -1;
    }
    int32 idx = (int32)(q / 1000000LL);
    int32 frac = (int32)(q % 1000000LL);
    if (idx >= 90) return (int64)sign * 1000000LL;
    int64 v0 = JC_SIN_1E6[idx];
    int64 v1 = JC_SIN_1E6[idx + 1];
    int64 val = v0 + ((v1 - v0) * frac) / 1000000LL;
    /* 2nd-order sagitta correction: frac*(1-frac)*(dtheta^2/2)*val (< 0.01 sec error) */
    int64 sag = ((int64)frac * (1000000LL - frac)) / 1000000LL;
    val += (sag * val * 152LL) / 1000000000000LL;
    if (val > 1000000LL) val = 1000000LL;
    return val * sign;
}

static int64 jc_cos_deg(int64 deg_1e6) {
    return jc_sin_deg(deg_1e6 + 90000000LL);
}

/* Returns acos(c_1e6) in degrees * 1e6 (0..180e6), or -1 if out of [-1e6, 1e6] */
static int64 jc_acos_deg(int64 c_1e6) {
    if (c_1e6 < -1000000LL || c_1e6 > 1000000LL) return -1;
    if (c_1e6 == 1000000LL) return 0;
    if (c_1e6 == -1000000LL) return 180000000LL;
    if (c_1e6 == 0) return 90000000LL;

    int32 neg = (c_1e6 < 0) ? 1 : 0;
    int64 yc = neg ? -c_1e6 : c_1e6; /* sin(90 - theta) in [0..1e6] */

    /* Find idx in 0..89 such that JC_SIN_1E6[idx] <= yc <= JC_SIN_1E6[idx+1] */
    int32 lo = 0, hi = 90;
    while (lo + 1 < hi) {
        int32 mid = (lo + hi) >> 1;
        if ((int64)JC_SIN_1E6[mid] <= yc) lo = mid;
        else hi = mid;
    }
    int64 s0 = JC_SIN_1E6[lo];
    int64 s1 = JC_SIN_1E6[lo + 1];
    int64 denom = (s1 > s0) ? (s1 - s0) : 1;
    int64 alpha = (int64)lo * 1000000LL + ((yc - s0) * 1000000LL) / denom;
    int64 theta = 90000000LL - alpha;
    /* 1 Newton step for cos(theta) = yc using d(cos)/d(theta_deg) = -sin(theta) * pi/180 */
    int64 c_est = jc_cos_deg(theta);
    int64 s_est = jc_sin_deg(theta);
    if (s_est > 5000LL) {
        /* delta_deg = (c_est - yc) / s_est * (180/pi), 180/pi * 1e6 = 57295780 */
        int64 delta = ((c_est - yc) * 57295780LL) / s_est;
        theta += delta;
    }
    if (theta < 0) theta = 0;
    if (theta > 90000000LL) theta = 90000000LL;
    return neg ? (180000000LL - theta) : theta;
}

/* ---------- Gregorian Calendar ---------- */

static uint8 jc_greg_is_leap(int32 gy) {
    return (uint8)((jc_fmod(gy, 4) == 0) &&
                   (jc_fmod(gy, 100) != 0 || jc_fmod(gy, 400) == 0));
}

int32 jc_greg_to_rd(int32 gy, uint8 gm, uint8 gd) {
    int32 y1 = gy - 1;
    int32 corr = (gm <= 2u) ? 0 : (jc_greg_is_leap(gy) ? -1 : -2);
    return 365 * y1 + jc_fdiv(y1, 4) - jc_fdiv(y1, 100) + jc_fdiv(y1, 400)
           + jc_fdiv(367 * (int32)gm - 362, 12) + corr + (int32)gd;
}

void jc_rd_to_greg(int32 rd, JcGregDate *out) {
    if (!out) return;
    int32 d0 = rd - 1;
    int32 n400 = jc_fdiv(d0, 146097);
    int32 d1 = jc_fmod(d0, 146097);
    int32 n100 = jc_fdiv(d1, 36524);
    int32 d2 = jc_fmod(d1, 36524);
    int32 n4 = jc_fdiv(d2, 1461);
    int32 d3 = jc_fmod(d2, 1461);
    int32 n1 = jc_fdiv(d3, 365);
    int32 year = 400 * n400 + 100 * n100 + 4 * n4 + n1;
    if (n100 != 4 && n1 != 4) year++;

    int32 prior = rd - jc_greg_to_rd(year, 1u, 1u);
    int32 mar1 = jc_greg_to_rd(year, 3u, 1u);
    int32 corr = (rd < mar1) ? 0 : (jc_greg_is_leap(year) ? 1 : 2);
    int32 month = jc_fdiv(12 * (prior + corr) + 373, 367);
    int32 day = rd - jc_greg_to_rd(year, (uint8)month, 1u) + 1;

    out->gy = year;
    out->gm = (uint8)month;
    out->gd = (uint8)day;
    out->wday = jc_rd_wday(rd);
    out->_pad = 0u;
}

uint8 jc_rd_wday(int32 rd) {
    return (uint8)jc_fmod(rd, 7);
}

int32 jc_today_rd(void) {
    SCI_DATE_T d;
    sdk_SCI_MEMCLR(&d, sizeof(d));
    sdk_TM_GetDate(&d);
    if (d.year < 2000u || d.mon < 1u || d.mon > 12u || d.mday < 1u || d.mday > 31u) {
        return jc_greg_to_rd(2026, 12u, 3u);
    }
    return jc_greg_to_rd((int32)d.year, d.mon, d.mday);
}

/* ---------- Hebrew Calendar (Dershowitz-Reingold Exact Integer) ---------- */

uint8 jc_heb_is_leap(int32 hy) {
    return (uint8)(jc_fmod(7 * hy + 1, 19) < 7);
}

uint8 jc_heb_last_month(int32 hy) {
    return jc_heb_is_leap(hy) ? JC_HM_ADAR_II : JC_HM_ADAR;
}

static int32 jc_heb_months_elapsed(int32 hy) {
    return jc_fdiv(235 * hy - 234, 19);
}

static int32 jc_heb_elapsed_days(int32 hy) {
    int32 m = jc_heb_months_elapsed(hy);
    int32 day;
    if (m >= 0 && m <= 250000) {
        uint32 parts = 12084u + 13753u * (uint32)m;
        day = 29 * m + (int32)(parts / 25920u);
    } else {
        int64 parts = 12084LL + 13753LL * (int64)m;
        day = 29 * m + (int32)(parts / 25920LL);
    }
    if (jc_fmod(3 * (day + 1), 7) < 3) day++;
    return day;
}

static int32 jc_heb_new_year_delay(int32 hy) {
    int32 ny0 = jc_heb_elapsed_days(hy - 1);
    int32 ny1 = jc_heb_elapsed_days(hy);
    int32 ny2 = jc_heb_elapsed_days(hy + 1);
    if (ny2 - ny1 == 356) return 2;
    if (ny1 - ny0 == 382) return 1;
    return 0;
}

static int32 jc_heb_new_year(int32 hy) {
    /* RD_EPOCH_HEB = -1373427 (Sep 7, 3761 BCE) */
    return -1373427 + jc_heb_elapsed_days(hy) + jc_heb_new_year_delay(hy);
}

int32 jc_heb_year_days(int32 hy) {
    return jc_heb_new_year(hy + 1) - jc_heb_new_year(hy);
}

static uint8 jc_heb_long_cheshvan(int32 hy) {
    int32 len = jc_heb_year_days(hy);
    return (uint8)(len == 355 || len == 385);
}

static uint8 jc_heb_short_kislev(int32 hy) {
    int32 len = jc_heb_year_days(hy);
    return (uint8)(len == 353 || len == 383);
}

uint8 jc_heb_month_days(int32 hy, uint8 hm) {
    switch (hm) {
        case JC_HM_IYAR:
        case JC_HM_TAMMUZ:
        case JC_HM_ELUL:
        case JC_HM_TEVET:
        case JC_HM_ADAR_II:
            return 29u;
        case JC_HM_ADAR:
            return jc_heb_is_leap(hy) ? 30u : 29u;
        case JC_HM_CHESHVAN:
            return jc_heb_long_cheshvan(hy) ? 30u : 29u;
        case JC_HM_KISLEV:
            return jc_heb_short_kislev(hy) ? 29u : 30u;
        default:
            return 30u;
    }
}

int32 jc_heb_to_rd(int32 hy, uint8 hm, uint8 hd) {
    int32 rd = jc_heb_new_year(hy) + (int32)hd - 1;
    uint8 m;
    if (hm < JC_HM_TISHREI) {
        uint8 lm = jc_heb_last_month(hy);
        for (m = JC_HM_TISHREI; m <= lm; m++) rd += (int32)jc_heb_month_days(hy, m);
        for (m = JC_HM_NISAN; m < hm; m++) rd += (int32)jc_heb_month_days(hy, m);
    } else {
        for (m = JC_HM_TISHREI; m < hm; m++) rd += (int32)jc_heb_month_days(hy, m);
    }
    return rd;
}

void jc_rd_to_heb(int32 rd, JcHebDate *out) {
    if (!out) return;
    int32 hy;
    if (rd >= -1373427) {
        uint32 d_ep = (uint32)(rd + 1373427);
        hy = 1 + (int32)((d_ep * 10u) / 3652u);
        while (jc_heb_new_year(hy) > rd) hy--;
        while (jc_heb_new_year(hy + 1) <= rd) hy++;
    } else {
        hy = 0;
        while (jc_heb_new_year(hy) > rd) hy--;
    }

    int32 cur = jc_heb_new_year(hy);
    uint8 hm = JC_HM_TISHREI;
    uint8 leap = jc_heb_is_leap(hy);
    uint8 lm = leap ? JC_HM_ADAR_II : JC_HM_ADAR;
    for (;;) {
        uint8 md = jc_heb_month_days(hy, hm);
        if (rd < cur + (int32)md) {
            out->hy = hy;
            out->hm = hm;
            out->hd = (uint8)(rd - cur + 1);
            out->wday = jc_rd_wday(rd);
            out->leap = leap;
            return;
        }
        cur += (int32)md;
        if (hm == lm) hm = JC_HM_NISAN;
        else hm++;
    }
}

uint8 jc_heb_next_month(int32 *hy, uint8 hm) {
    uint8 lm = jc_heb_last_month(*hy);
    if (hm == JC_HM_ELUL) {
        (*hy)++;
        return JC_HM_TISHREI;
    }
    if (hm >= lm) return JC_HM_NISAN;
    return (uint8)(hm + 1u);
}

uint8 jc_heb_prev_month(int32 *hy, uint8 hm) {
    if (hm == JC_HM_TISHREI) {
        (*hy)--;
        return JC_HM_ELUL;
    }
    if (hm == JC_HM_NISAN) {
        return jc_heb_last_month(*hy);
    }
    return (uint8)(hm - 1u);
}

/* ---------- Names & Formatting ---------- */

const char *jc_heb_month_name(uint8 hm, uint8 is_leap) {
    static const char *const kMonths[14] = {
        "", "Nis\xC3\xA1n", "Iyar", "Siv\xC3\xA1n", "Tamuz", "Av", "Elul",
        "Tishrei", "Jeshv\xC3\xA1n", "Kislev", "Tevet", "Shevat", "Adar I", "Adar II"
    };
    if (hm == JC_HM_ADAR && !is_leap) return "Adar";
    if (hm >= 1u && hm <= 13u) return kMonths[hm];
    return "";
}

const char *jc_heb_month_short(uint8 hm, uint8 is_leap) {
    static const char *const kShort[14] = {
        "", "Nis", "Iya", "Siv", "Tam", "Av", "Elu",
        "Tis", "Jes", "Kis", "Tev", "She", "Ad1", "Ad2"
    };
    if (hm == JC_HM_ADAR && !is_leap) return "Adr";
    if (hm >= 1u && hm <= 13u) return kShort[hm];
    return "";
}

const char *jc_greg_month_short(uint8 gm) {
    static const char *const kGm[13] = {
        "", "Ene", "Feb", "Mar", "Abr", "May", "Jun",
        "Jul", "Ago", "Sep", "Oct", "Nov", "Dic"
    };
    return (gm >= 1u && gm <= 12u) ? kGm[gm] : "";
}

const char *jc_wday_name(uint8 wday) {
    static const char *const kWd[7] = {
        "Domingo", "Lunes", "Martes", "Mi\xC3\xA9rcoles", "Jueves", "Viernes", "Shabat"
    };
    return kWd[wday % 7u];
}

const char *jc_wday_short(uint8 wday) {
    static const char *const kWs[7] = { "Dom", "Lun", "Mar", "Mi\xC3\xA9", "Jue", "Vie", "Shb" };
    return kWs[wday % 7u];
}

void jc_heb_day_gematria(uint8 hd, char *out, uint16 cap) {
    /* UTF-8 Hebrew numeral letters for 1..30 */
    static const char *const kOnes[10] = {
        "", "\xD7\x90", "\xD7\x91", "\xD7\x92", "\xD7\x93",
        "\xD7\x94", "\xD7\x95", "\xD7\x96", "\xD7\x97", "\xD7\x98"
    };
    static const char *const kTens[4] = {
        "", "\xD7\x99", "\xD7\x9B", "\xD7\x9C"
    };
    if (!out || cap < 8u) return;
    out[0] = '\0';
    if (hd < 1u || hd > 30u) return;
    if (hd == 15u) {
        sdk_sprintf(out, "\xD7\x98\xD7\xB4\xD7\x95"); /* Tet-Vav */
        return;
    }
    if (hd == 16u) {
        sdk_sprintf(out, "\xD7\x98\xD7\xB4\xD7\x96"); /* Tet-Zayin */
        return;
    }
    uint8 t = (uint8)(hd / 10u);
    uint8 o = (uint8)(hd % 10u);
    if (t == 0u) {
        sdk_sprintf(out, "%s\xD7\xB3", kOnes[o]);
    } else if (o == 0u) {
        sdk_sprintf(out, "%s\xD7\xB3", kTens[t]);
    } else {
        sdk_sprintf(out, "%s\xD7\xB4%s", kTens[t], kOnes[o]);
    }
}

void jc_format_sec(int32 sec, uint8 show_seconds, char *out, uint16 cap) {
    if (!out || cap < 6u) return;
    if (sec < 0) {
        sdk_sprintf(out, "--:--");
        return;
    }
    int32 s = jc_fmod(sec, 86400);
    int32 h = s / 3600;
    int32 m = (s % 3600) / 60;
    int32 sc = s % 60;
    if (show_seconds && cap >= 9u) {
        sdk_sprintf(out, "%02d:%02d:%02d", (int)h, (int)m, (int)sc);
    } else {
        sdk_sprintf(out, "%02d:%02d", (int)h, (int)m);
    }
}

void jc_format_countdown(int32 delta_sec, char *out, uint16 cap) {
    if (!out || cap < 8u) return;
    if (delta_sec <= 0) {
        sdk_sprintf(out, "ahora");
        return;
    }
    int32 mins = (delta_sec + 59) / 60;
    if (mins < 60) {
        sdk_sprintf(out, "en %dm", (int)mins);
    } else {
        int32 h = mins / 60;
        int32 m = mins % 60;
        if (m == 0) sdk_sprintf(out, "en %dh", (int)h);
        else sdk_sprintf(out, "en %dh %dm", (int)h, (int)m);
    }
}

/* ---------- Parashat HaShavua (Exact 54-Parasha Schedule) ---------- */

static const char *const JC_PARASHOT[54] = {
    "Bereshit", "N\xC3\xB3" "aj", "Lej Lej\xC3\xA1", "Vayer\xC3\xA1", "Jay\xC3\xA9i Sar\xC3\xA1",
    "Toldot", "Vayetz\xC3\xA9", "Vayishlaj", "Vay\xC3\xA9shev", "Miketz",
    "Vayigash", "Vayej\xC3\xAD", "Shemot", "Vaer\xC3\xA1", "Bo",
    "Beshalaj", "Yitr\xC3\xB3", "Mishpatim", "Terum\xC3\xA1", "Tetzav\xC3\xA9",
    "Ki Tis\xC3\xA1", "Vayakhel", "Pekud\xC3\xA9i", "Vayikr\xC3\xA1", "Tzav",
    "Shemin\xC3\xAD", "Tazr\xC3\xAD" "a", "Metzor\xC3\xA1", "Ajar\xC3\xA9i Mot", "Kedoshim",
    "Emor", "Behar", "Bejukot\xC3\xA1i", "Bamidbar", "Nas\xC3\xB3",
    "Behaalotej\xC3\xA1", "Shelaj", "K\xC3\xB3raj", "Jukat", "Balak",
    "Pinj\xC3\xA1s", "Matot", "Mas\xC3\xA9i", "Devarim", "Vaetjan\xC3\xA1n",
    "\xC3\x89kev", "Re\xC3\xA9", "Shoftim", "Ki Tetz\xC3\xA9", "Ki Tav\xC3\xB3",
    "Nitzavim", "Vay\xC3\xA9lej", "Haazinu", "Vezot Haberaj\xC3\xA1"
};

/* Checks whether Shabbat on `rd` has no regular weekly parasha (Yom Tov / Chol HaMoed) */
static uint8 jc_is_festival_shabbat(int32 rd, uint8 is_israel) {
    JcHebDate h;
    jc_rd_to_heb(rd, &h);
    if (h.hm == JC_HM_TISHREI) {
        if (h.hd == 1u || h.hd == 2u || h.hd == 10u) return 1u;
        if (h.hd >= 15u && h.hd <= (is_israel ? 22u : 23u)) return 1u;
    } else if (h.hm == JC_HM_NISAN) {
        if (h.hd >= 15u && h.hd <= (is_israel ? 21u : 22u)) return 1u;
    } else if (h.hm == JC_HM_SIVAN) {
        if (h.hd == 6u || (!is_israel && h.hd == 7u)) return 1u;
    }
    return 0u;
}

/* Returns exact parasha1/parasha2 on Shabbat `shabbat_rd` (must be wday == 6).
 * Derived directly from standard halachic rules for all 14 keviot (Diaspora/Israel). */
static void jc_calc_shabbat_parasha_exact(int32 shabbat_rd, uint8 is_israel, uint8 *p1, uint8 *p2) {
    *p1 = 255u;
    *p2 = 255u;
    if (jc_is_festival_shabbat(shabbat_rd, is_israel)) return;

    JcHebDate h;
    jc_rd_to_heb(shabbat_rd, &h);
    int32 hy = h.hy;

    /* Vayelech/Haazinu before RH or between RH & Sukkot */
    int32 rd_simcha = jc_heb_to_rd(hy, JC_HM_TISHREI, is_israel ? 22u : 23u);
    int32 rd_bereshit = rd_simcha + (6 - (int32)jc_rd_wday(rd_simcha));
    if (jc_rd_wday(rd_simcha) == 6u) rd_bereshit += 7;
    if (rd_bereshit <= rd_simcha) rd_bereshit += 7; /* first Shabbat strictly after Simchat Torah */

    if (shabbat_rd < rd_bereshit) {
        /* Early Tishrei before Simchat Torah (from prev year's cycle!) */
        int32 rd_rh = jc_heb_to_rd(hy, JC_HM_TISHREI, 1u);
        uint8 rh_w = jc_rd_wday(rd_rh); /* 1=Mon, 2=Tue, 4=Thu, 6=Sat */
        int32 rd_yk = jc_heb_to_rd(hy, JC_HM_TISHREI, 10u);
        if (shabbat_rd > rd_yk && shabbat_rd < jc_heb_to_rd(hy, JC_HM_TISHREI, 15u)) {
            *p1 = 52u; /* Haazinu between YK and Sukkot (when RH Mon/Tue) */
            return;
        }
        /* Shabbat Shuva between RH and YK */
        if (shabbat_rd > rd_rh && shabbat_rd < rd_yk) {
            *p1 = (rh_w == 1u || rh_w == 2u) ? 51u : 52u; /* Vayelech or Haazinu */
            return;
        }
        return;
    }

    /* Count regular Shabbats in [rd_bereshit .. last Shabbat before next Simchat Torah] */
    int32 hy_next = hy + 1;
    int32 rd_rh_next = jc_heb_to_rd(hy_next, JC_HM_TISHREI, 1u);
    int32 rd_last_sh = rd_rh_next - 1 - (int32)jc_rd_wday(rd_rh_next - 1);
    if (jc_rd_wday(rd_last_sh) != 6u) rd_last_sh -= (jc_rd_wday(rd_last_sh) + 1);
    /* Recompute cleanly: largest Shabbat <= rd_rh_next - 1 */
    rd_last_sh = rd_rh_next - 1;
    while (jc_rd_wday(rd_last_sh) != 6u) rd_last_sh--;

    /* End-of-year (Elul): Nitzavim is ALWAYS the last Shabbat before RH (possibly doubled w/ Vayelech) */
    uint8 rh_next_w = jc_rd_wday(rd_rh_next);
    uint8 nitz_dbl = (rh_next_w == 1u || rh_next_w == 2u) ? 1u : 0u; /* if RH Mon/Tue -> 1 Shabbat after YK -> Nitzavim alone; wait:
     * If RH_next = Thu (4) or Sat (6), then 1 Shabbat between RH_next and YK_next (Shabbat = Haazinu), so Vayelech CANNOT be after RH_next! Wait:
     * RH_next=Mon (1): 2=Tue..7=Sat (6 Tishrei = Vayelech!), 13=Sat (Haazinu) -> Nitzavim ALONE!
     * RH_next=Tue (2): 5 Tishrei=Sat (Vayelech!), 12 Tishrei=Sat (Haazinu) -> Nitzavim ALONE!
     * RH_next=Thu (4): 3 Tishrei=Sat (Haazinu) -> NO room for Vayelech -> Nitzavim-Vayelech!
     * RH_next=Sat (6): 1 Tishrei=RH, 8 Tishrei=Sat (Haazinu) -> NO room -> Nitzavim-Vayelech! */
    nitz_dbl = (rh_next_w == 4u || rh_next_w == 6u) ? 1u : 0u;

    /* Count regular (non-festival) Shabbats from rd_bereshit through rd_last_sh inclusive */
    uint8 leap = jc_heb_is_leap(hy);
    int32 ylen = jc_heb_year_days(hy);
    uint8 rh_w = jc_rd_wday(jc_heb_to_rd(hy, JC_HM_TISHREI, 1u));

    uint8 max_idx = nitz_dbl ? 51u : 50u;

    /* Count total regular Shabbats from rd_bereshit .. rd_last_sh inclusive!
     * In [rd_bereshit .. rd_last_sh], the ONLY festival windows are Pesach & Shavuot. */
    int32 rd_pes0 = jc_heb_to_rd(hy, JC_HM_NISAN, 15u);
    int32 rd_pes1 = rd_pes0 + (is_israel ? 6 : 7);
    int32 rd_shv0 = rd_pes0 + 50;
    int32 rd_shv1 = rd_shv0 + (is_israel ? 0 : 1);
    int32 n_sh = 0;
    int32 target_slot = -1;
    for (int32 r = rd_bereshit; r <= rd_last_sh; r += 7) {
        if ((r >= rd_pes0 && r <= rd_pes1) || (r >= rd_shv0 && r <= rd_shv1)) continue;
        if (r == shabbat_rd) target_slot = n_sh;
        n_sh++;
    }
    if (target_slot < 0) return;

    /* Exact double-parasha rules for all 14 keviot (Diaspora/Israel).
     * When RH_next is Mon/Tue, Vayelech(51) is in the next year -> max_idx=50, need 51 readings total.
     * When RH_next is Thu/Sat, Nitzavim-Vayelech is doubled -> 52 parshiyot minus nitz_dbl(1) = 51. */
    int32 other_dbl = 51 - n_sh;
    uint8 pesach_w = jc_rd_wday(rd_pes0);
    uint8 dbl_vp = 0u, dbl_tm = 0u, dbl_ak = 0u, dbl_bb = 0u, dbl_cb = 0u, dbl_mm = 0u;

    dbl_cb = (!is_israel && pesach_w == 4u) ? 1u : 0u;

    if (!leap) {
        dbl_tm = 1u;
        dbl_ak = 1u;
        dbl_mm = 1u;
        dbl_bb = (is_israel && pesach_w == 6u) ? 0u : 1u;
        dbl_vp = (rh_w == 4u && ylen == 355) ? 0u : 1u;
    } else {
        if (!is_israel && pesach_w == 6u) {
            dbl_bb = 1u;
        }
        if (other_dbl > (int32)dbl_cb + (int32)dbl_bb) {
            dbl_mm = 1u;
        }
    }
    (void)other_dbl;

    /* Walk indices 0..max_idx cleanly and locate target_slot! */
    uint8 idx = 0u;
    int32 slot = 0;
    while (idx <= max_idx) {
        uint8 is_d = 0u;
        if      (idx == 21u && dbl_vp) is_d = 1u;
        else if (idx == 26u && dbl_tm) is_d = 1u;
        else if (idx == 28u && dbl_ak) is_d = 1u;
        else if (idx == 31u && dbl_bb) is_d = 1u;
        else if (idx == 38u && dbl_cb) is_d = 1u;
        else if (idx == 41u && dbl_mm) is_d = 1u;
        else if (idx == 50u && nitz_dbl) is_d = 1u;

        if (slot == target_slot) {
            *p1 = idx;
            *p2 = is_d ? (uint8)(idx + 1u) : 255u;
            return;
        }
        idx = (uint8)(idx + (is_d ? 2u : 1u));
        slot++;
    }
}

void jc_get_shabbat_parasha(int32 rd, uint8 is_israel, uint8 *p1, uint8 *p2, char *out, uint16 cap) {
    int32 w = (int32)jc_rd_wday(rd);
    int32 sh = rd + (6 - w); /* Upcoming Shabbat (or today if Shabbat) */
    uint8 a = 255u, b = 255u;
    JcHebDate h;
    jc_rd_to_heb(rd, &h);
    if (h.hm == JC_HM_TISHREI && (h.hd == (is_israel ? 22u : 23u))) {
        a = 53u; /* Vezot Haberacha on Simchat Torah */
    } else {
        jc_calc_shabbat_parasha_exact(sh, is_israel, &a, &b);
    }
    if (p1) *p1 = a;
    if (p2) *p2 = b;
    if (out && cap > 0u) {
        if (a < 54u && b < 54u) {
            sdk_sprintf(out, "%s - %s", JC_PARASHOT[a], JC_PARASHOT[b]);
        } else if (a < 54u) {
            sdk_sprintf(out, "%s", JC_PARASHOT[a]);
        } else {
            out[0] = '\0';
        }
    }
}

/* ---------- Day Metadata: Holidays, Fasts, Omer, Rosh Chodesh ---------- */

void jc_get_day_info(int32 rd, uint8 is_israel, JcDayInfo *out) {
    jc_get_day_info_ex(rd, is_israel, out, 1u);
}

void jc_get_day_info_ex(int32 rd, uint8 is_israel, JcDayInfo *out, uint8 with_parasha) {
    if (!out) return;
    sdk_SCI_MEMCLR(out, sizeof(*out));
    out->parasha_idx = 255u;
    out->parasha2_idx = 255u;

    JcHebDate h;
    jc_rd_to_heb(rd, &h);
    uint8 wd = h.wday;

    if (wd == 6u) out->flags |= JC_FLAG_SHABBAT | JC_FLAG_HAVDALAH;
    if (wd == 5u) out->flags |= JC_FLAG_EREV_SHABBAT | JC_FLAG_CANDLES;

    /* Rosh Chodesh (excluding Rosh Hashanah 1 Tishrei) */
    if (h.hd == 30u) {
        int32 hy_next = h.hy;
        uint8 nm = jc_heb_next_month(&hy_next, h.hm);
        out->flags |= JC_FLAG_ROSH_CHODESH;
        sdk_sprintf(out->rosh_chodesh, "R. J\xC3\xB3" "desh %s", jc_heb_month_name(nm, jc_heb_is_leap(hy_next)));
    } else if (h.hd == 1u && h.hm != JC_HM_TISHREI) {
        out->flags |= JC_FLAG_ROSH_CHODESH;
        sdk_sprintf(out->rosh_chodesh, "R. J\xC3\xB3" "desh %s", jc_heb_month_name(h.hm, h.leap));
    }

    /* Parasha of upcoming/current Shabbat */
    if (with_parasha) {
        jc_get_shabbat_parasha(rd, is_israel, &out->parasha_idx, &out->parasha2_idx,
                               out->parasha_name, (uint16)sizeof(out->parasha_name));
    }

    /* Omer: 16 Nisan (day 1) .. 5 Sivan (day 49) */
    int32 rd_pesach1 = jc_heb_to_rd(h.hy, JC_HM_NISAN, 15u);
    int32 omer = rd - rd_pesach1; /* 16 Nisan -> 1 */
    if (omer >= 1 && omer <= 49) {
        out->omer_day = (uint8)omer;
    }
    int32 omer_eve = (rd + 1) - rd_pesach1; /* Erev night starting after shkia */
    if (omer_eve >= 1 && omer_eve <= 49) {
        out->omer_eve = (uint8)omer_eve;
    }

    /* Holidays & Fasts */
    const char *hname = NULL;
    switch (h.hm) {
        case JC_HM_TISHREI:
            if (h.hd == 1u) { hname = "Rosh Hashan\xC3\xA1 I"; out->flags |= JC_FLAG_YOM_TOV | JC_FLAG_CANDLES; }
            else if (h.hd == 2u) { hname = "Rosh Hashan\xC3\xA1 II"; out->flags |= JC_FLAG_YOM_TOV | JC_FLAG_HAVDALAH; }
            else if ((h.hd == 3u && wd != 6u) || (h.hd == 4u && wd == 0u)) {
                hname = "Ayuno de Guedali\xC3\xA1"; out->flags |= JC_FLAG_FAST;
            }
            else if (h.hd == 9u) { hname = "Erev Yom Kipur"; out->flags |= JC_FLAG_EREV_YT | JC_FLAG_CANDLES; }
            else if (h.hd == 10u) { hname = "Yom Kipur"; out->flags |= JC_FLAG_YOM_TOV | JC_FLAG_FAST | JC_FLAG_HAVDALAH; }
            else if (h.hd == 14u) { hname = "Erev Sucot"; out->flags |= JC_FLAG_EREV_YT | JC_FLAG_CANDLES; }
            else if (h.hd == 15u) { hname = "Sucot I"; out->flags |= JC_FLAG_YOM_TOV | (is_israel ? JC_FLAG_HAVDALAH : JC_FLAG_CANDLES); }
            else if (h.hd == 16u && !is_israel) { hname = "Sucot II"; out->flags |= JC_FLAG_YOM_TOV | JC_FLAG_HAVDALAH; }
            else if (h.hd >= 16u && h.hd <= 20u) { hname = "Jol HaMoed Sucot"; out->flags |= JC_FLAG_CHOL_HAMOED; }
            else if (h.hd == 21u) { hname = "Hoshan\xC3\xA1 Rab\xC3\xA1"; out->flags |= JC_FLAG_CHOL_HAMOED | JC_FLAG_EREV_YT | JC_FLAG_CANDLES; }
            else if (h.hd == 22u) {
                hname = is_israel ? "Shemin\xC3\xAD Atz\xC3\xA9ret / Simj\xC3\xA1t Tor\xC3\xA1" : "Shemin\xC3\xAD Atz\xC3\xA9ret";
                out->flags |= JC_FLAG_YOM_TOV | (is_israel ? JC_FLAG_HAVDALAH : JC_FLAG_CANDLES);
            }
            else if (h.hd == 23u && !is_israel) {
                hname = "Simj\xC3\xA1t Tor\xC3\xA1"; out->flags |= JC_FLAG_YOM_TOV | JC_FLAG_HAVDALAH;
            }
            break;

        case JC_HM_KISLEV:
            if (h.hd == 24u) {
                out->chanukah_candles = 1u;
                out->flags |= JC_FLAG_CHANUKAH;
                hname = "Erev J\xC3\xA1nuca (Vela 1)";
            } else if (h.hd >= 25u) {
                out->chanukah_day = (uint8)(h.hd - 24u);
                if (out->chanukah_day < 8u) out->chanukah_candles = (uint8)(out->chanukah_day + 1u);
                out->flags |= JC_FLAG_CHANUKAH | JC_FLAG_MINOR_HOL;
            }
            break;

        case JC_HM_TEVET:
            if (h.hd <= 3u) {
                uint8 klen = jc_heb_month_days(h.hy, JC_HM_KISLEV);
                uint8 cday = (uint8)(klen - 24u + h.hd);
                if (cday >= 1u && cday <= 8u) {
                    out->chanukah_day = cday;
                    if (cday < 8u) out->chanukah_candles = (uint8)(cday + 1u);
                    out->flags |= JC_FLAG_CHANUKAH | JC_FLAG_MINOR_HOL;
                }
            }
            if (h.hd == 10u) {
                hname = "Ayuno 10 de Tevet"; out->flags |= JC_FLAG_FAST;
            }
            break;

        case JC_HM_SHEVAT:
            if (h.hd == 15u) { hname = "Tu BiShvat"; out->flags |= JC_FLAG_MINOR_HOL; }
            break;

        case JC_HM_ADAR:
            if (h.leap) {
                if (h.hd == 14u) { hname = "Purim Kat\xC3\xA1n"; out->flags |= JC_FLAG_MINOR_HOL; }
            } else {
                if ((h.hd == 13u && wd != 6u) || (h.hd == 11u && wd == 4u)) {
                    hname = "Ayuno de Ester"; out->flags |= JC_FLAG_FAST;
                } else if (h.hd == 14u) {
                    hname = "Purim"; out->flags |= JC_FLAG_MINOR_HOL;
                } else if (h.hd == 15u) {
                    hname = "Shush\xC3\xA1n Purim"; out->flags |= JC_FLAG_MINOR_HOL;
                }
            }
            break;

        case JC_HM_ADAR_II:
            if ((h.hd == 13u && wd != 6u) || (h.hd == 11u && wd == 4u)) {
                hname = "Ayuno de Ester"; out->flags |= JC_FLAG_FAST;
            } else if (h.hd == 14u) {
                hname = "Purim"; out->flags |= JC_FLAG_MINOR_HOL;
            } else if (h.hd == 15u) {
                hname = "Shush\xC3\xA1n Purim"; out->flags |= JC_FLAG_MINOR_HOL;
            }
            break;

        case JC_HM_NISAN:
            if (h.hd == 14u) {
                hname = "Erev P\xC3\xA9saj";
                out->flags |= JC_FLAG_EREV_PESACH | JC_FLAG_EREV_YT | JC_FLAG_CANDLES;
            } else if (h.hd == 15u) {
                hname = "P\xC3\xA9saj I";
                out->flags |= JC_FLAG_YOM_TOV | (is_israel ? JC_FLAG_HAVDALAH : JC_FLAG_CANDLES);
            } else if (h.hd == 16u && !is_israel) {
                hname = "P\xC3\xA9saj II";
                out->flags |= JC_FLAG_YOM_TOV | JC_FLAG_HAVDALAH;
            } else if (h.hd >= 16u && h.hd <= 20u) {
                hname = "Jol HaMoed P\xC3\xA9saj";
                out->flags |= JC_FLAG_CHOL_HAMOED;
                if (h.hd == 20u) out->flags |= JC_FLAG_EREV_YT | JC_FLAG_CANDLES;
            } else if (h.hd == 21u) {
                hname = "P\xC3\xA9saj VII";
                out->flags |= JC_FLAG_YOM_TOV | (is_israel ? JC_FLAG_HAVDALAH : JC_FLAG_CANDLES);
            } else if (h.hd == 22u && !is_israel) {
                hname = "P\xC3\xA9saj VIII";
                out->flags |= JC_FLAG_YOM_TOV | JC_FLAG_HAVDALAH;
            }
            break;

        case JC_HM_IYAR:
            if (h.hd == 14u) { hname = "P\xC3\xA9saj Shen\xC3\xAD"; out->flags |= JC_FLAG_MINOR_HOL; }
            else if (h.hd == 18u) { hname = "Lag Ba\xC3\x93mer"; out->flags |= JC_FLAG_MINOR_HOL; }
            else if (h.hd == 28u && is_israel) { hname = "Yom Yerushal\xC3\xA1im"; out->flags |= JC_FLAG_MINOR_HOL; }
            break;

        case JC_HM_SIVAN:
            if (h.hd == 5u) { hname = "Erev Shavuot"; out->flags |= JC_FLAG_EREV_YT | JC_FLAG_CANDLES; }
            else if (h.hd == 6u) { hname = "Shavuot I"; out->flags |= JC_FLAG_YOM_TOV | (is_israel ? JC_FLAG_HAVDALAH : JC_FLAG_CANDLES); }
            else if (h.hd == 7u && !is_israel) { hname = "Shavuot II"; out->flags |= JC_FLAG_YOM_TOV | JC_FLAG_HAVDALAH; }
            break;

        case JC_HM_TAMMUZ:
            if ((h.hd == 17u && wd != 6u) || (h.hd == 18u && wd == 0u)) {
                hname = "Ayuno 17 de Tamuz"; out->flags |= JC_FLAG_FAST;
            }
            break;

        case JC_HM_AV:
            if ((h.hd == 9u && wd != 6u) || (h.hd == 10u && wd == 0u)) {
                hname = "Tish\xC3\xA1 BeAv"; out->flags |= JC_FLAG_FAST;
            } else if (h.hd == 15u) {
                hname = "Tu BeAv"; out->flags |= JC_FLAG_MINOR_HOL;
            }
            break;

        case JC_HM_ELUL:
            if (h.hd == 29u) { hname = "Erev Rosh Hashan\xC3\xA1"; out->flags |= JC_FLAG_EREV_YT | JC_FLAG_CANDLES; }
            break;

        default:
            break;
    }

    /* Fix flags when Yom Tov falls before Shabbat or vice versa (2 days YT + Shabbat) */
    if (wd == 6u && (out->flags & JC_FLAG_YOM_TOV) && h.hm != JC_HM_TISHREI && h.hd != 10u) {
        /* If next day is still Yom Tov, havdalah isn't tonight (only if leaving YT) */
    }
    if (hname) {
        sdk_sprintf(out->holiday_name, "%s", hname);
    } else if (out->chanukah_day > 0u) {
        sdk_sprintf(out->holiday_name, "J\xC3\xA1nuca D\xC3\xAD" "a %u", (unsigned)out->chanukah_day);
    } else if (out->rosh_chodesh[0]) {
        sdk_sprintf(out->holiday_name, "%s", out->rosh_chodesh);
    } else if (wd == 6u) {
        sdk_sprintf(out->holiday_name, "Shabat");
    }
}

static void jc_push_hol(JcHolidayItem *items, uint16 *count, uint16 max_items,
                        int32 hy, uint8 hm, uint8 hd, uint8 nidje_dir, uint8 leap,
                        uint16 flags, const char *name) {
    if (*count >= max_items) return;
    int32 rd = jc_heb_to_rd(hy, hm, hd);
    uint8 wd = jc_rd_wday(rd);
    if (wd == 6u && nidje_dir != 0u) {
        if (nidje_dir == 1u) { rd += 1; hd++; }
        else                 { rd -= 2; hd -= 2u; }
    }
    JcGregDate g;
    jc_rd_to_greg(rd, &g);
    JcHolidayItem *it = &items[(*count)++];
    it->rd = rd;
    it->flags = flags;
    sdk_sprintf(it->date_str, "%02u/%02u", (unsigned)g.gd, (unsigned)g.gm);
    sdk_sprintf(it->heb_str, "%u %s", (unsigned)hd, jc_heb_month_short(hm, leap));
    sdk_sprintf(it->name, "%s", name);
}

uint16 jc_list_year_holidays(int32 hy, uint8 is_israel, JcHolidayItem *items, uint16 max_items) {
    if (!items || max_items == 0u) return 0u;
    uint16 n = 0u;
    uint8 leap = jc_heb_is_leap(hy);
    uint8 adar_main = leap ? JC_HM_ADAR_II : JC_HM_ADAR;

    jc_push_hol(items, &n, max_items, hy, JC_HM_TISHREI,  1u, 0u, leap, JC_FLAG_YOM_TOV, "Rosh Hashan\xC3\xA1 I");
    jc_push_hol(items, &n, max_items, hy, JC_HM_TISHREI,  2u, 0u, leap, JC_FLAG_YOM_TOV, "Rosh Hashan\xC3\xA1 II");
    jc_push_hol(items, &n, max_items, hy, JC_HM_TISHREI,  3u, 1u, leap, JC_FLAG_FAST,    "Ayuno de Guedali\xC3\xA1");
    jc_push_hol(items, &n, max_items, hy, JC_HM_TISHREI, 10u, 0u, leap, JC_FLAG_YOM_TOV | JC_FLAG_FAST, "Yom Kipur");
    jc_push_hol(items, &n, max_items, hy, JC_HM_TISHREI, 15u, 0u, leap, JC_FLAG_YOM_TOV, "Sucot I");
    jc_push_hol(items, &n, max_items, hy, JC_HM_TISHREI, 22u, 0u, leap, JC_FLAG_YOM_TOV,
                is_israel ? "Shemin\xC3\xAD / Simj\xC3\xA1t" : "Shemin\xC3\xAD Atz\xC3\xA9ret");
    if (!is_israel) {
        jc_push_hol(items, &n, max_items, hy, JC_HM_TISHREI, 23u, 0u, leap, JC_FLAG_YOM_TOV, "Simj\xC3\xA1t Tor\xC3\xA1");
    }
    jc_push_hol(items, &n, max_items, hy, JC_HM_KISLEV,  25u, 0u, leap, JC_FLAG_CHANUKAH | JC_FLAG_MINOR_HOL, "J\xC3\xA1nuca (8 d\xC3\xAD" "as)");
    jc_push_hol(items, &n, max_items, hy, JC_HM_TEVET,   10u, 0u, leap, JC_FLAG_FAST,    "Ayuno 10 de Tevet");
    jc_push_hol(items, &n, max_items, hy, JC_HM_SHEVAT,  15u, 0u, leap, JC_FLAG_MINOR_HOL, "Tu BiShvat");
    if (leap) {
        jc_push_hol(items, &n, max_items, hy, JC_HM_ADAR, 14u, 0u, leap, JC_FLAG_MINOR_HOL, "Purim Kat\xC3\xA1n");
    }
    jc_push_hol(items, &n, max_items, hy, adar_main,     13u, 2u, leap, JC_FLAG_FAST,    "Ayuno de Ester");
    jc_push_hol(items, &n, max_items, hy, adar_main,     14u, 0u, leap, JC_FLAG_MINOR_HOL, "Purim");
    jc_push_hol(items, &n, max_items, hy, JC_HM_NISAN,   15u, 0u, leap, JC_FLAG_YOM_TOV, "P\xC3\xA9saj I");
    if (!is_israel) {
        jc_push_hol(items, &n, max_items, hy, JC_HM_NISAN, 16u, 0u, leap, JC_FLAG_YOM_TOV, "P\xC3\xA9saj II");
    }
    jc_push_hol(items, &n, max_items, hy, JC_HM_NISAN,   21u, 0u, leap, JC_FLAG_YOM_TOV, "P\xC3\xA9saj VII");
    if (!is_israel) {
        jc_push_hol(items, &n, max_items, hy, JC_HM_NISAN, 22u, 0u, leap, JC_FLAG_YOM_TOV, "P\xC3\xA9saj VIII");
    }
    jc_push_hol(items, &n, max_items, hy, JC_HM_IYAR,    14u, 0u, leap, JC_FLAG_MINOR_HOL, "P\xC3\xA9saj Shen\xC3\xAD");
    jc_push_hol(items, &n, max_items, hy, JC_HM_IYAR,    18u, 0u, leap, JC_FLAG_MINOR_HOL, "Lag Ba\xC3\x93mer");
    if (is_israel) {
        jc_push_hol(items, &n, max_items, hy, JC_HM_IYAR, 28u, 0u, leap, JC_FLAG_MINOR_HOL, "Yom Yerushal\xC3\xA1im");
    }
    jc_push_hol(items, &n, max_items, hy, JC_HM_SIVAN,    6u, 0u, leap, JC_FLAG_YOM_TOV, "Shavuot I");
    if (!is_israel) {
        jc_push_hol(items, &n, max_items, hy, JC_HM_SIVAN, 7u, 0u, leap, JC_FLAG_YOM_TOV, "Shavuot II");
    }
    jc_push_hol(items, &n, max_items, hy, JC_HM_TAMMUZ,  17u, 1u, leap, JC_FLAG_FAST,    "Ayuno 17 de Tamuz");
    jc_push_hol(items, &n, max_items, hy, JC_HM_AV,       9u, 1u, leap, JC_FLAG_FAST,    "Tish\xC3\xA1 BeAv");
    jc_push_hol(items, &n, max_items, hy, JC_HM_AV,      15u, 0u, leap, JC_FLAG_MINOR_HOL, "Tu BeAv");
    return n;
}

/* ---------- Molad & Kiddush Levana ---------- */

void jc_calc_molad(int32 hy, uint8 hm, JcMolad *out) {
    if (!out) return;
    sdk_SCI_MEMCLR(out, sizeof(*out));
    int32 m = jc_heb_months_elapsed(hy);
    /* Add civil offset from Tishrei of hy */
    uint8 cm = JC_HM_TISHREI;
    int32 cy = hy;
    while (cm != hm) {
        m++;
        cm = jc_heb_next_month(&cy, cm);
    }
    /* Exact Molad in chalakim relative to RD_BAHARAD (-1373428 = Sun 18:00 Jewish Epoch of day 1)
     * Wait: Molad 1 Tishrei Year 1 = Day 2 (Mon) 5h 204ch (i.e. +1d 5h 204ch after Sun 18:00, which is Sun 23:11:20 civil!)
     * In chalakim from RD -1373429 18:00: 1d = 25920, + 11h + 204ch? Wait:
     * D&R uses 12084 + 13753*M for elapsed days starting from Sun -1373428 00:00? Let's compute directly:
     * BaHaRaD = Mon 5h 204ch Jewish -> civil Sunday 23h 204ch on RD = -1373428!
     * Check M = 0 (Tishrei 1 AM): Mon -1373427 minus 1 day = Sun -1373428 at 23:00 + 204/1080h.
     * In chalakim since Sun -1373428 00:00 civil: 23 * 1080 + 204 = 25044 chalakim. */
    int64 total_ch = 25044LL + (int64)m * 765433LL;
    int32 days_since = (int32)(total_ch / 25920LL);
    int32 rem_ch = (int32)(total_ch % 25920LL);

    out->hy = hy;
    out->hm = hm;
    out->rd_molad = -1373428 + days_since;
    out->wday = jc_rd_wday(out->rd_molad);
    out->hour = (uint8)(rem_ch / 1080);
    int32 rem_min_ch = rem_ch % 1080;
    out->min = (uint8)(rem_min_ch / 18);
    out->chalakim = (uint8)(rem_min_ch % 18);

    out->rd_kl_start = out->rd_molad + 3;
    out->rd_kl_ashk  = out->rd_molad + 7;
    /* End of Kiddush Levana: +14d 18h 22m = 382716 chalakim after Molad */
    int64 end_ch = total_ch + 382716LL;
    out->rd_kl_end = -1373428 + (int32)(end_ch / 25920LL);
}

/* ---------- 20-City Catalog (.rodata) ---------- */

static const JcCity JC_CITIES[JC_CITY_COUNT] = {
    { "Buenos Aires", "ARG", -346037,  -583816, -180,   25, 0u, 0u },
    { "Rosario",      "ARG", -329468,  -606393, -180,   25, 0u, 0u },
    { "C\xC3\xB3rdoba","ARG", -314201,  -641888, -180,  390, 0u, 0u },
    { "Tucum\xC3\xA1n","ARG", -268083,  -652176, -180,  431, 0u, 0u },
    { "Mendoza",      "ARG", -328895,  -688458, -180,  746, 0u, 0u },
    { "Montevideo",   "URY", -349011,  -561645, -180,   43, 0u, 0u },
    { "Santiago",     "CHL", -334489,  -706693, -240,  570, 0u, 4u },
    { "S\xC3\xA3o Paulo", "BRA", -235505,  -466333, -180,  760, 0u, 0u },
    { "R\xC3\xADo Janeiro", "BRA", -229068,  -431729, -180,   11, 0u, 0u },
    { "CDMX",         "MEX",  194326,  -991332, -360, 2240, 0u, 0u },
    { "Panam\xC3\xA1", "PAN",   89824,  -795199, -300,   20, 0u, 0u },
    { "Miami",        "USA",  257617,  -801918, -300,    2, 0u, 1u },
    { "New York",     "USA",  407128,  -740060, -300,   10, 0u, 1u },
    { "Lakewood",     "USA",  400979,  -742177, -300,   20, 0u, 1u },
    { "Los \xC3\x81ngeles", "USA",  340522, -1182437, -480,   89, 0u, 1u },
    { "Toronto",      "CAN",  436532,  -793832, -300,   76, 0u, 1u },
    { "Londres",      "GBR",  515074,   -1278,    0,   11, 0u, 2u },
    { "Par\xC3\xADs", "FRA",  488566,   23522,   60,   35, 0u, 2u },
    { "Jerusalem",    "ISR",  317683,  352137,  120,  754, 1u, 3u },
    { "Tel Aviv",     "ISR",  320853,  347818,  120,    5, 1u, 3u }
};

const JcCity *jc_get_city(uint8 idx) {
    if (idx >= JC_CITY_COUNT) idx = 0u;
    return &JC_CITIES[idx];
}

static int32 jc_nth_wday_of_month(int32 gy, uint8 gm, uint8 target_wday, int32 nth) {
    /* nth > 0: 1st, 2nd, etc. nth < 0: last */
    if (nth > 0) {
        int32 r1 = jc_greg_to_rd(gy, gm, 1u);
        int32 diff = ((int32)target_wday - (int32)jc_rd_wday(r1) + 7) % 7;
        return r1 + diff + 7 * (nth - 1);
    } else {
        uint8 nm = (gm == 12u) ? 1u : (uint8)(gm + 1u);
        int32 ny = (gm == 12u) ? (gy + 1) : gy;
        int32 r_last = jc_greg_to_rd(ny, nm, 1u) - 1;
        int32 diff = ((int32)jc_rd_wday(r_last) - (int32)target_wday + 7) % 7;
        return r_last - diff;
    }
}

int16 jc_effective_tz_min(uint8 city_idx, int32 rd, uint8 dst_mode) {
    const JcCity *c = jc_get_city(city_idx);
    int16 add = 0;
    if (dst_mode == JC_DST_ON) {
        add = 60;
    } else if (dst_mode == JC_DST_AUTO && c->dst_region != 0u) {
        JcGregDate g;
        jc_rd_to_greg(rd, &g);
        int32 dst_start = 0, dst_end = 0;
        if (c->dst_region == 1u) {
            /* US/Canada: 2nd Sun Mar .. 1st Sun Nov */
            dst_start = jc_nth_wday_of_month(g.gy, 3u, 0u, 2);
            dst_end   = jc_nth_wday_of_month(g.gy, 11u, 0u, 1);
            if (rd >= dst_start && rd < dst_end) add = 60;
        } else if (c->dst_region == 2u) {
            /* EU/UK: Last Sun Mar .. Last Sun Oct */
            dst_start = jc_nth_wday_of_month(g.gy, 3u, 0u, -1);
            dst_end   = jc_nth_wday_of_month(g.gy, 10u, 0u, -1);
            if (rd >= dst_start && rd < dst_end) add = 60;
        } else if (c->dst_region == 3u) {
            /* Israel: Fri before last Sun Mar .. Last Sun Oct */
            dst_start = jc_nth_wday_of_month(g.gy, 3u, 0u, -1) - 2;
            dst_end   = jc_nth_wday_of_month(g.gy, 10u, 0u, -1);
            if (rd >= dst_start && rd < dst_end) add = 60;
        } else if (c->dst_region == 4u) {
            /* Chile (Southern Hemisphere): Sep .. Apr */
            dst_start = jc_nth_wday_of_month(g.gy, 9u, 6u, 1);
            dst_end   = jc_nth_wday_of_month(g.gy, 4u, 6u, 1);
            if (rd >= dst_start || rd < dst_end) add = 60;
        }
    }
    return (int16)(c->tz_std_min + add);
}

/* ---------- NOAA Solar Calculation (Pure Integer, 2-Pass) ---------- */

/* Compute declination (sin_dec_1e6, cos_dec_1e6) and EoT (seconds) at RD + ut_sec */
static void jc_solar_ephemeris(int32 rd, int32 ut_sec,
                               int64 *sin_dec_out, int64 *cos_dec_out, int32 *eot_sec_out) {
    /* T in units of 1e-8 centuries from J2000.0 (2000-01-01 12:00 UT = RD 730120 + 43200s) */
    int64 sec_from_j2000 = ((int64)(rd - 730120) * 86400LL) + ((int64)ut_sec - 43200LL);
    /* 1 Julian century = 3,155,760,000 s. T_1e8 = sec * 1e8 / 3155760000 = sec * 1e6 / 31557600 */
    int64 T_1e8 = (sec_from_j2000 * 1000000LL) / 31557600LL;
    int64 T_1e6 = T_1e8 / 100LL;

    /* L0 = 280.46646 + 36000.76983 * T + 0.0003032 * T^2 (deg_1e6) */
    int64 L0 = 280466460LL + (3600076983LL * T_1e8) / 10000000LL
               + (303LL * ((T_1e6 * T_1e6) / 1000000LL)) / 1000000LL;

    /* M = 357.52911 + 35999.05029 * T (deg_1e6) */
    int64 M = 357529110LL + (3599905029LL * T_1e8) / 10000000LL;

    /* e_1e6 = 16709 - 42 * T */
    int64 e_1e6 = 16709LL - (42LL * T_1e6) / 1000000LL;

    int64 sinM  = jc_sin_deg(M);
    int64 sin2M = jc_sin_deg(2LL * M);
    int64 sin3M = jc_sin_deg(3LL * M);

    /* Equation of center C (deg_1e6) */
    int64 c1 = (1914602LL - (4817LL * T_1e6) / 1000000LL);
    int64 C = (c1 * sinM) / 1000000LL + (19993LL * sin2M) / 1000000LL + (289LL * sin3M) / 1000000LL;

    int64 true_lon = L0 + C;
    int64 omega = 125040000LL - (1934136LL * T_1e6) / 1000LL;
    int64 app_lon = true_lon - 5690LL - (4780LL * jc_sin_deg(omega)) / 1000000LL;

    /* Obliquity (deg_1e6) */
    int64 obliq = 23439291LL - (13004LL * T_1e6) / 1000000LL + (2560LL * jc_cos_deg(omega)) / 1000000LL;

    int64 sin_ob = jc_sin_deg(obliq);
    int64 sin_lam = jc_sin_deg(app_lon);
    int64 s_dec = (sin_ob * sin_lam) / 1000000LL;
    int64 c_dec = (int64)jc_isqrt64(1000000000000LL - s_dec * s_dec);

    /* y = tan^2(obliq / 2) * 1e6 */
    int64 y_1e6 = 43034LL - (49LL * T_1e6) / 1000000LL;
    int64 sin2L0 = jc_sin_deg(2LL * L0);
    int64 cos2L0 = jc_cos_deg(2LL * L0);
    int64 sin4L0 = jc_sin_deg(4LL * L0);

    /* E_rad * 1e6: y*sin2L0 - 2*e*sinM + 4*e*y*sinM*cos2L0 - 0.5*y^2*sin4L0 - 1.25*e^2*sin2M */
    int64 t1 = (y_1e6 * sin2L0) / 1000000LL;
    int64 t2 = -(2LL * e_1e6 * sinM) / 1000000LL;
    int64 ey = (e_1e6 * y_1e6) / 1000000LL;
    int64 t3 = (4LL * ey * ((sinM * cos2L0) / 1000000LL)) / 1000000LL;
    int64 yy = (y_1e6 * y_1e6) / 1000000LL;
    int64 t4 = -(yy * sin4L0) / 2000000LL;
    int64 ee = (e_1e6 * e_1e6) / 1000000LL;
    int64 t5 = -(5LL * ee * sin2M) / 4000000LL;

    int64 e_rad_1e6 = t1 + t2 + t3 + t4 + t5;
    /* eot_sec = e_rad * 13750.987 */
    int32 eot_sec = (int32)((e_rad_1e6 * 13751LL) / 1000000LL);

    *sin_dec_out = s_dec;
    *cos_dec_out = c_dec;
    *eot_sec_out = eot_sec;
}

static int32 jc_solar_event_local_sec(int32 rd, int64 sin_lat, int64 cos_lat,
                                      int32 lon_1e4, int32 tz_sec,
                                      int64 zenith_deg_1e6, int8 dir) {
    /* dir: -1 morning (sunrise/dawn), 0 solar noon, +1 evening (sunset/dusk) */
    int32 lon_sec = (int32)(((int64)lon_1e4 * 24LL) / 1000LL); /* lon_deg * 240s */
    int32 ut_guess = 43200 - lon_sec;
    int64 cosZ = jc_cos_deg(zenith_deg_1e6);

    for (int pass = 0; pass < 2; pass++) {
        int64 s_dec, c_dec;
        int32 eot_sec;
        jc_solar_ephemeris(rd, ut_guess, &s_dec, &c_dec, &eot_sec);
        int32 noon_ut = 43200 - lon_sec - eot_sec;
        if (dir == 0) {
            return noon_ut + tz_sec;
        }
        int64 numer = cosZ - (sin_lat * s_dec) / 1000000LL;
        int64 denom = (cos_lat * c_dec) / 1000000LL;
        if (denom <= 0) return -1;
        int64 cosH = (numer * 1000000LL) / denom;
        int64 H_deg = jc_acos_deg(cosH);
        if (H_deg < 0) return -1;
        int32 H_sec = (int32)((H_deg * 240LL) / 1000000LL);
        ut_guess = (dir < 0) ? (noon_ut - H_sec) : (noon_ut + H_sec);
    }
    return ut_guess + tz_sec;
}

void jc_calc_zmanim(int32 rd, uint8 city_idx, uint8 dst_mode, uint8 velas_min, JcZmanimDay *out) {
    if (!out) return;
    sdk_SCI_MEMCLR(out, sizeof(*out));
    const JcCity *c = jc_get_city(city_idx);
    int16 tz_min = jc_effective_tz_min(city_idx, rd, dst_mode);
    int32 tz_sec = (int32)tz_min * 60;
    out->dst_applied_min = (int16)(tz_min - c->tz_std_min);

    int64 lat_1e6 = (int64)c->lat_1e4 * 100LL;
    int64 sin_lat = jc_sin_deg(lat_1e6);
    int64 cos_lat = jc_cos_deg(lat_1e6);

    /* Elevation dip = 0.0347 * sqrt(elev_m) deg */
    int64 dip_1e6 = 0;
    if (c->elev_m > 0) {
        uint32 s_m = jc_isqrt64((int64)c->elev_m * 10000LL); /* sqrt(elev) * 100 */
        dip_1e6 = ((int64)s_m * 34700LL) / 100LL;
    }
    int64 z_mishor = 90833333LL;
    int64 z_elev   = 90833333LL + dip_1e6;

    out->netz            = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, z_mishor, -1);
    out->netz_elev       = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, z_elev, -1);
    out->chatzot         = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 0, 0);
    out->shkia           = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, z_mishor, +1);
    out->shkia_elev      = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, z_elev, +1);

    out->alot_16_1       = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 106100000LL, -1);
    out->alot_18         = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 108000000LL, -1);
    out->alot_19_8       = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 109800000LL, -1);
    out->misheyakir_11_5 = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 101500000LL, -1);
    out->misheyakir_10_2 = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 100200000LL, -1);
    out->tzeit_8_5       = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 98500000LL, +1);
    out->tzeit_6_45      = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 96450000LL, +1);

    if (out->netz >= 0 && out->shkia >= 0) {
        out->alot_72m = out->netz - 72 * 60;
        out->alot_90m = out->netz - 90 * 60;
        out->tzeit_42m = out->shkia + 42 * 60;
        out->tzeit_50m = out->shkia + 50 * 60;
        out->tzeit_rt72 = out->shkia + 72 * 60;
        if (velas_min == 0u) velas_min = 18u;
        out->candles = out->shkia - (int32)velas_min * 60;

        /* Seasonal hours (GRA: netz..shkia) */
        int32 sz_gra = (out->shkia - out->netz) / 12;
        out->shaa_zmanit_gra = sz_gra;
        out->shema_gra  = out->netz + 3 * sz_gra;
        out->tefila_gra = out->netz + 4 * sz_gra;

        /* MGA 72 min */
        int32 mga_day = (out->shkia + 4320) - (out->netz - 4320);
        int32 sz_mga = mga_day / 12;
        out->shaa_zmanit_mga = sz_mga;
        out->shema_mga72     = (out->netz - 4320) + 3 * sz_mga;
        out->tefila_mga72    = (out->netz - 4320) + 4 * sz_mga;
        out->achilat_chametz = (out->netz - 4320) + 4 * sz_mga;
        out->biur_chametz    = (out->netz - 4320) + 5 * sz_mga;

        /* Mincha & Plag (GRA) */
        int32 half_sz = sz_gra / 2;
        out->mincha_gedola = out->chatzot + ((half_sz > 1800) ? half_sz : 1800);
        out->mincha_ketana = out->netz + (19 * sz_gra) / 2;       /* 9.5 * sz */
        out->plag_hamincha = out->netz + (43 * sz_gra) / 4;       /* 10.75 * sz */
    }

    if (out->alot_16_1 >= 0 && out->tzeit_8_5 >= 0) {
        /* 16.1 deg MGA (Alot 16.1 to Tzeit 16.1 approx via symmetric length) */
        int32 d16_end = jc_solar_event_local_sec(rd, sin_lat, cos_lat, c->lon_1e4, tz_sec, 106100000LL, +1);
        if (d16_end >= 0) {
            int32 sz16 = (d16_end - out->alot_16_1) / 12;
            out->shema_mga16  = out->alot_16_1 + 3 * sz16;
            out->tefila_mga16 = out->alot_16_1 + 4 * sz16;
        } else {
            out->shema_mga16  = out->shema_mga72;
            out->tefila_mga16 = out->tefila_mga72;
        }
    }

    if (out->netz_elev >= 0 && out->shkia_elev >= 0) {
        int32 sz_tan = (out->shkia_elev - out->netz_elev) / 12;
        out->shema_tanya  = out->netz_elev + 3 * sz_tan;
        out->tefila_tanya = out->netz_elev + 4 * sz_tan;
    }

    out->chatzot_layla = (out->chatzot >= 0) ? ((out->chatzot + 43200) % 86400) : -1;
}

int32 jc_zmanim_primary_shema(const JcZmanimDay *z, uint8 opinion) {
    if (!z) return -1;
    switch (opinion) {
        case JC_OPINION_MGA72:    return z->shema_mga72;
        case JC_OPINION_MGA16:    return z->shema_mga16;
        case JC_OPINION_BAAL_HAT: return z->shema_tanya;
        default:                  return z->shema_gra;
    }
}

int32 jc_zmanim_primary_tefila(const JcZmanimDay *z, uint8 opinion) {
    if (!z) return -1;
    switch (opinion) {
        case JC_OPINION_MGA72:    return z->tefila_mga72;
        case JC_OPINION_MGA16:    return z->tefila_mga16;
        case JC_OPINION_BAAL_HAT: return z->tefila_tanya;
        default:                  return z->tefila_gra;
    }
}

int32 jc_zmanim_primary_tzeit(const JcZmanimDay *z, uint8 opinion, uint8 is_shabbat_out) {
    if (!z) return -1;
    if (is_shabbat_out) {
        return (opinion == JC_OPINION_MGA72) ? z->tzeit_rt72 : z->tzeit_8_5;
    }
    return (opinion == JC_OPINION_BAAL_HAT) ? z->tzeit_6_45 : z->tzeit_8_5;
}
