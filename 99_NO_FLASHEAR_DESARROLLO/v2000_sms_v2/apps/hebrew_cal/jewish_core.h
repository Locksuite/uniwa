#ifndef JEWISH_CORE_H
#define JEWISH_CORE_H

#include "v2000_sdk_strict.h"

/* =========================================================================
 * Jewish Calendar & NOAA Solar Zmanim Engine (Pure Integer Fixed-Point)
 * - Zero .data, zero .bss, zero floating-point / libm dependencies
 * - All tables in .rodata, stack <= 512 B per function
 * ========================================================================= */

#define JC_CITY_COUNT       20u
#define JC_OPINION_GRA      0u
#define JC_OPINION_MGA72    1u
#define JC_OPINION_MGA16    2u
#define JC_OPINION_BAAL_HAT 3u  /* Baal HaTanya */

#define JC_DST_OFF          0u
#define JC_DST_ON           1u
#define JC_DST_AUTO         2u

/* Dershowitz-Reingold month numbers (Nisan = 1) */
#define JC_HM_NISAN         1u
#define JC_HM_IYAR          2u
#define JC_HM_SIVAN         3u
#define JC_HM_TAMMUZ        4u
#define JC_HM_AV            5u
#define JC_HM_ELUL          6u
#define JC_HM_TISHREI       7u
#define JC_HM_CHESHVAN      8u
#define JC_HM_KISLEV        9u
#define JC_HM_TEVET         10u
#define JC_HM_SHEVAT        11u
#define JC_HM_ADAR          12u  /* Adar (common) or Adar I (leap) */
#define JC_HM_ADAR_II       13u

/* Special day / holiday bitflags */
#define JC_FLAG_SHABBAT     (1u << 0)
#define JC_FLAG_YOM_TOV     (1u << 1)
#define JC_FLAG_CHOL_HAMOED (1u << 2)
#define JC_FLAG_ROSH_CHODESH (1u << 3)
#define JC_FLAG_FAST        (1u << 4)
#define JC_FLAG_MINOR_HOL   (1u << 5)
#define JC_FLAG_CHANUKAH    (1u << 6)
#define JC_FLAG_EREV_SHABBAT (1u << 7)
#define JC_FLAG_EREV_YT     (1u << 8)
#define JC_FLAG_CANDLES     (1u << 9)
#define JC_FLAG_HAVDALAH    (1u << 10)
#define JC_FLAG_EREV_PESACH (1u << 11)

typedef struct {
    int32 gy;
    uint8 gm;   /* 1..12 */
    uint8 gd;   /* 1..31 */
    uint8 wday; /* 0=Dom..6=Sab */
    uint8 _pad;
} JcGregDate;

typedef struct {
    int32 hy;
    uint8 hm;   /* 1=Nisan..13=Adar II */
    uint8 hd;   /* 1..30 */
    uint8 wday; /* 0=Dom..6=Sab */
    uint8 leap; /* 1 if leap year */
} JcHebDate;

typedef struct {
    uint16 flags;
    uint8  omer_day;        /* 1..49 on day 16 Nisan..5 Sivan, 0 otherwise */
    uint8  omer_eve;        /* 1..49 on evening starting at 15 Nisan..4 Sivan */
    uint8  chanukah_day;    /* 1..8 (lights at night starting eve before day 1) */
    uint8  chanukah_candles;/* 1..8 if evening requires lighting */
    uint8  parasha_idx;     /* 0..53 or 255 if none/festival */
    uint8  parasha2_idx;    /* 0..53 if double parasha, else 255 */
    char   holiday_name[36];
    char   parasha_name[36];
    char   rosh_chodesh[28];
} JcDayInfo;

typedef struct {
    const char *name;
    const char *country;
    int32 lat_1e4;      /* degrees * 10000 (North +, South -) */
    int32 lon_1e4;      /* degrees * 10000 (East +, West -) */
    int16 tz_std_min;   /* UTC offset in minutes */
    int16 elev_m;       /* elevation in meters */
    uint8 is_israel;
    uint8 dst_region;   /* 0=none, 1=US, 2=EU/UK, 3=Israel, 4=Chile */
} JcCity;

typedef struct {
    int32 alot_16_1;        /* Alot HaShachar 16.1 deg */
    int32 alot_18;          /* Alot 18 deg */
    int32 alot_19_8;        /* Alot 19.8 deg */
    int32 alot_72m;         /* Netz - 72 min */
    int32 alot_90m;         /* Netz - 90 min */
    int32 misheyakir_11_5;  /* Tallit/Tefillin 11.5 deg */
    int32 misheyakir_10_2;  /* Tallit/Tefillin 10.2 deg */
    int32 netz;             /* Sunrise (sea level 90.833 deg) */
    int32 netz_elev;        /* Sunrise adjusted for elevation */
    int32 shema_gra;        /* Sof Zman Shema GRA */
    int32 shema_mga72;      /* Sof Zman Shema MGA 72 min */
    int32 shema_mga16;      /* Sof Zman Shema MGA 16.1 deg */
    int32 shema_tanya;      /* Sof Zman Shema Baal HaTanya (netz_elev..shkia_elev) */
    int32 tefila_gra;
    int32 tefila_mga72;
    int32 tefila_mga16;
    int32 tefila_tanya;
    int32 achilat_chametz;  /* Hour 4 (Erev Pesach) */
    int32 biur_chametz;     /* Hour 5 (Erev Pesach) */
    int32 chatzot;          /* Solar noon */
    int32 mincha_gedola;    /* +0.5 shaa zmanit or +30m max */
    int32 mincha_ketana;    /* +3.5 shaa zmanit */
    int32 plag_hamincha;    /* +4.75 shaa zmanit */
    int32 candles;          /* Hadlakat Nerot (Shkia - velas_min) */
    int32 shkia;            /* Sunset (sea level) */
    int32 shkia_elev;       /* Sunset (elevated horizon) */
    int32 tzeit_8_5;        /* Tzeit HaKochavim 8.5 deg */
    int32 tzeit_6_45;       /* Tzeit 6.45 deg (Geonim/3 stars ~30m) */
    int32 tzeit_42m;        /* Shkia + 42 min */
    int32 tzeit_50m;        /* Shkia + 50 min */
    int32 tzeit_rt72;       /* Rabbeinu Tam Shkia + 72 min */
    int32 chatzot_layla;    /* Solar midnight (00:00..23:59 wrapped, or >86400 flag) */
    int32 shaa_zmanit_gra;  /* Length of seasonal hour (seconds) */
    int32 shaa_zmanit_mga;  /* Length of MGA72 seasonal hour (seconds) */
    int16 dst_applied_min;  /* 0 or 60 */
} JcZmanimDay;

typedef struct {
    int32 hy;
    uint8 hm;           /* 1=Nisan..13=Adar II */
    uint8 wday;         /* 0=Dom..6=Sab */
    uint8 hour;         /* 0..23 (Jewish 18:00-based -> converted to civil!) */
    uint8 min;          /* 0..59 */
    uint8 chalakim;     /* 0..17 remaining parts within minute */
    int32 rd_molad;     /* Civil RD of Molad */
    int32 rd_kl_start;  /* Earliest Kiddush Levana (+3 days) */
    int32 rd_kl_ashk;   /* Ashkenazi Kiddush Levana (+7 days) */
    int32 rd_kl_end;    /* Latest Kiddush Levana (Molad + 14d 18h 22m) */
} JcMolad;

typedef struct {
    int32 rd;
    char  date_str[16];     /* e.g. "03/12/2026" */
    char  heb_str[24];      /* e.g. "23 Kislev 5787" */
    char  name[32];
    uint16 flags;
} JcHolidayItem;

/* Calendar conversions */
int32 jc_greg_to_rd(int32 gy, uint8 gm, uint8 gd);
void  jc_rd_to_greg(int32 rd, JcGregDate *out);
uint8 jc_rd_wday(int32 rd);
int32 jc_today_rd(void);

uint8 jc_heb_is_leap(int32 hy);
uint8 jc_heb_last_month(int32 hy);
uint8 jc_heb_month_days(int32 hy, uint8 hm);
int32 jc_heb_year_days(int32 hy);
int32 jc_heb_to_rd(int32 hy, uint8 hm, uint8 hd);
void  jc_rd_to_heb(int32 rd, JcHebDate *out);
uint8 jc_heb_next_month(int32 *hy, uint8 hm);
uint8 jc_heb_prev_month(int32 *hy, uint8 hm);

/* Names & formatting */
const char *jc_heb_month_name(uint8 hm, uint8 is_leap);
const char *jc_heb_month_short(uint8 hm, uint8 is_leap);
const char *jc_greg_month_short(uint8 gm);
const char *jc_wday_name(uint8 wday);
const char *jc_wday_short(uint8 wday);
void jc_heb_day_gematria(uint8 hd, char *out, uint16 cap);
void jc_format_sec(int32 sec, uint8 show_seconds, char *out, uint16 cap);
void jc_format_countdown(int32 delta_sec, char *out, uint16 cap);

/* Parasha, holidays, Omer, Rosh Chodesh */
void jc_get_day_info(int32 rd, uint8 is_israel, JcDayInfo *out);
void jc_get_day_info_ex(int32 rd, uint8 is_israel, JcDayInfo *out, uint8 with_parasha);
void jc_get_shabbat_parasha(int32 rd, uint8 is_israel, uint8 *p1, uint8 *p2, char *out, uint16 cap);
uint16 jc_list_year_holidays(int32 hy, uint8 is_israel, JcHolidayItem *items, uint16 max_items);

/* Molad & Kiddush Levana */
void jc_calc_molad(int32 hy, uint8 hm, JcMolad *out);

/* Cities & Solar Zmanim */
const JcCity *jc_get_city(uint8 idx);
int16 jc_effective_tz_min(uint8 city_idx, int32 rd, uint8 dst_mode);
void jc_calc_zmanim(int32 rd, uint8 city_idx, uint8 dst_mode, uint8 velas_min, JcZmanimDay *out);
int32 jc_zmanim_primary_shema(const JcZmanimDay *z, uint8 opinion);
int32 jc_zmanim_primary_tefila(const JcZmanimDay *z, uint8 opinion);
int32 jc_zmanim_primary_tzeit(const JcZmanimDay *z, uint8 opinion, uint8 is_shabbat_out);

#endif /* JEWISH_CORE_H */
