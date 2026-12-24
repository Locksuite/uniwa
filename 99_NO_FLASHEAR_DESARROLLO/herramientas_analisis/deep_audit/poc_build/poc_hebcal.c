/*
 * poc_hebcal.c - Conversor Calendario Gregoriano -> Hebreo + Festividades
 * PoC freestanding ARM Cortex-A7 Thumb-2 para UNIWA V2000 (0 bytes .data / .bss).
 *
 * Convencion de meses (Dershowitz-Reingold):
 *   1=Nisan, 2=Iyar, 3=Sivan, 4=Tamuz, 5=Av, 6=Elul,
 *   7=Tishrei, 8=Jeshvan, 9=Kislev, 10=Tevet, 11=Shevat,
 *   12=Adar (o Adar I en ano bisiesto), 13=Adar II (solo en ano bisiesto).
 *
 * dow: 0=Domingo, 1=Lunes, 2=Martes, 3=Miercoles, 4=Jueves, 5=Viernes, 6=Shabat.
 */
#include <stdint.h>

typedef struct {
    uint16_t hy;
    uint8_t  hm;
    uint8_t  hd;
    uint8_t  is_leap;
    uint8_t  dow;
    uint16_t year_days;
} heb_date_t;

enum {
    HOL_NONE           = 0,
    HOL_ROSH_HASHANA   = 1,  /* 1-2 Tishrei */
    HOL_YOM_KIPUR      = 2,  /* 10 Tishrei */
    HOL_SUKOT          = 3,  /* 15-21 Tishrei */
    HOL_SHEMINI_ATZERET= 4,  /* 22 Tishrei */
    HOL_SIMJAT_TORA    = 5,  /* 23 Tishrei (diaspora) */
    HOL_JANUCA         = 6,  /* 25 Kislev .. 2/3 Tevet */
    HOL_TU_BISHVAT     = 7,  /* 15 Shevat */
    HOL_PURIM          = 8,  /* 14 Adar (o Adar II) */
    HOL_PESAJ          = 9,  /* 15-22 Nisan */
    HOL_LAG_BAOMER     = 10, /* 18 Iyar */
    HOL_SHAVUOT        = 11, /* 6-7 Sivan */
    HOL_TISHA_BAV      = 12  /* 9 Av (o 10 Av si Shabat) */
};

#define HEBREW_EPOCH_RD (-1373427)

static int32_t greg_is_leap(int32_t gy) {
    return ((gy % 4 == 0) && (gy % 100 != 0)) || (gy % 400 == 0);
}

static int32_t greg_to_rd(int32_t gy, int32_t gm, int32_t gd) {
    int32_t y1 = gy - 1;
    int32_t d = 365 * y1 + (y1 / 4) - (y1 / 100) + (y1 / 400);
    d += (367 * gm - 362) / 12;
    if (gm > 2) {
        d -= greg_is_leap(gy) ? 1 : 2;
    }
    return d + gd;
}

static int32_t heb_is_leap(int32_t hy) {
    return ((7 * hy + 1) % 19) < 7;
}

static int32_t heb_elapsed_days(int32_t hy) {
    int32_t months = (235 * hy - 234) / 19;
    int32_t parts  = 204 + 793 * (months % 1080);
    int32_t hours  = 5 + 12 * months + 793 * (months / 1080) + (parts / 1080);
    int32_t day    = 1 + 29 * months + (hours / 24);
    int32_t alt_parts = (hours % 24) * 1080 + (parts % 1080);

    if ((alt_parts >= 19440) ||
        ((day % 7 == 2) && (alt_parts >= 9924) && !heb_is_leap(hy)) ||
        ((day % 7 == 1) && (alt_parts >= 16789) && (hy > 1) && heb_is_leap(hy - 1))) {
        day += 1;
    }
    if ((day % 7 == 0) || (day % 7 == 3) || (day % 7 == 5)) {
        day += 1;
    }
    return day - 1;
}

static int32_t heb_year_start_rd(int32_t hy) {
    return HEBREW_EPOCH_RD + heb_elapsed_days(hy);
}

static int32_t heb_month_days(int32_t hm, int32_t year_len, int32_t leap) {
    switch (hm) {
        case 1: case 3: case 5: case 7: case 11:
            return 30;
        case 2: case 4: case 6: case 10: case 13:
            return 29;
        case 12:
            return leap ? 30 : 29;
        case 8: /* Jeshvan: 30 solo en ano completo (355 o 385) */
            return (year_len == 355 || year_len == 385) ? 30 : 29;
        case 9: /* Kislev: 29 solo en ano deficiente (353 o 383) */
            return (year_len == 353 || year_len == 383) ? 29 : 30;
        default:
            return 0;
    }
}

__attribute__((section(".text")))
int32_t heb_greg_to_hebrew(uint32_t gy, uint32_t gm, uint32_t gd, heb_date_t *out) {
    int32_t rd, hy, y_start, y_next, year_len, leap, rem, m;
    int32_t dow;
    uint8_t idx;

    if (!out || gy < 1900 || gy > 2200 || gm < 1 || gm > 12 || gd < 1 || gd > 31) {
        return -1;
    }

    rd = greg_to_rd((int32_t)gy, (int32_t)gm, (int32_t)gd);
    hy = (rd - HEBREW_EPOCH_RD) / 365;
    if (hy < 1) hy = 1;

    while (heb_year_start_rd(hy) > rd) {
        hy--;
    }
    while (heb_year_start_rd(hy + 1) <= rd) {
        hy++;
    }

    y_start = heb_year_start_rd(hy);
    y_next  = heb_year_start_rd(hy + 1);
    year_len = y_next - y_start;
    leap = heb_is_leap(hy);
    rem = rd - y_start;

    /* Recorre los meses empezando por Tishrei (7) */
    m = 7;
    for (idx = 0; idx < 13; idx++) {
        int32_t md = heb_month_days(m, year_len, leap);
        if (rem < md) {
            break;
        }
        rem -= md;
        if (m == 12 && leap) {
            m = 13;
        } else if (m == 12 || m == 13) {
            m = 1;
        } else {
            m++;
        }
    }

    dow = rd % 7;
    if (dow < 0) dow += 7;

    out->hy        = (uint16_t)hy;
    out->hm        = (uint8_t)m;
    out->hd        = (uint8_t)(rem + 1);
    out->is_leap   = (uint8_t)leap;
    out->dow       = (uint8_t)dow;
    out->year_days = (uint16_t)year_len;
    return 0;
}

__attribute__((section(".text")))
uint32_t heb_get_holiday(uint32_t hy, uint32_t hm, uint32_t hd) {
    int32_t leap = heb_is_leap((int32_t)hy);
    int32_t y_len = heb_year_start_rd((int32_t)hy + 1) - heb_year_start_rd((int32_t)hy);
    int32_t kislev_days = (y_len == 353 || y_len == 383) ? 29 : 30;
    int32_t januca_tevet_last = (kislev_days == 29) ? 3 : 2;
    uint32_t purim_month = leap ? 13U : 12U;

    if (hm == 7) {
        if (hd == 1 || hd == 2) return HOL_ROSH_HASHANA;
        if (hd == 10) return HOL_YOM_KIPUR;
        if (hd >= 15 && hd <= 21) return HOL_SUKOT;
        if (hd == 22) return HOL_SHEMINI_ATZERET;
        if (hd == 23) return HOL_SIMJAT_TORA;
    } else if (hm == 9 && hd >= 25) {
        return HOL_JANUCA;
    } else if (hm == 10 && hd <= (uint32_t)januca_tevet_last) {
        return HOL_JANUCA;
    } else if (hm == 11 && hd == 15) {
        return HOL_TU_BISHVAT;
    } else if (hm == purim_month && hd == 14) {
        return HOL_PURIM;
    } else if (hm == 1 && hd >= 15 && hd <= 22) {
        return HOL_PESAJ;
    } else if (hm == 2 && hd == 18) {
        return HOL_LAG_BAOMER;
    } else if (hm == 3 && (hd == 6 || hd == 7)) {
        return HOL_SHAVUOT;
    } else if (hm == 5 && hd == 9) {
        return HOL_TISHA_BAV;
    }
    return HOL_NONE;
}
