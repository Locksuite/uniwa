#include "kiwix_fonts.h"
#include "utf8_hebrew.h"

static const kx_theme_palette_t g_themes[KX_THEME_COUNT] = {
    /* KX_THEME_DAY */
    {
        KX_THEME_DAY,
        "\xD7\x99\xD7\x95\xD7\x9D (\xD7\x91\xD7\x94\xD7\x99\xD7\xA8)", /* יום (בהיר) */
        PAL_RGB565(255, 255, 255), /* bg */
        PAL_RGB565(242, 245, 251), /* surface */
        PAL_RGB565(22, 26, 34),    /* fg */
        PAL_RGB565(98, 108, 124),  /* muted */
        PAL_RGB565(204, 212, 224), /* border */
        PAL_RGB565(20, 68, 134),   /* header_bg */
        PAL_RGB565(58, 142, 240),  /* header_accent */
        PAL_RGB565(255, 255, 255), /* header_fg */
        PAL_RGB565(14, 50, 104),   /* heading_fg */
        PAL_RGB565(36, 110, 212),  /* heading_bar */
        PAL_RGB565(16, 86, 194),   /* link_fg */
        PAL_RGB565(234, 242, 254), /* link_bg_tint */
        PAL_RGB565(24, 96, 198),   /* sel_bg */
        PAL_RGB565(255, 255, 255), /* sel_fg */
        PAL_RGB565(255, 232, 120), /* find_bg */
        PAL_RGB565(20, 20, 20),    /* find_fg */
        PAL_RGB565(232, 237, 245), /* softkey_bg */
        PAL_RGB565(24, 30, 40),    /* softkey_fg */
        PAL_RGB565(36, 102, 188),  /* badge_bg */
        PAL_RGB565(255, 255, 255)  /* badge_fg */
    },
    /* KX_THEME_SEPIA */
    {
        KX_THEME_SEPIA,
        "\xD7\xA1\xD7\xA4\xD7\x99\xD7\x94 (\xD7\xA0\xD7\x99\xD7\x99\xD7\xA8)", /* ספיה (נייר) */
        PAL_RGB565(248, 240, 222), /* bg */
        PAL_RGB565(239, 228, 204), /* surface */
        PAL_RGB565(56, 42, 26),    /* fg */
        PAL_RGB565(126, 106, 84),  /* muted */
        PAL_RGB565(208, 192, 164), /* border */
        PAL_RGB565(102, 70, 38),   /* header_bg */
        PAL_RGB565(194, 140, 68),  /* header_accent */
        PAL_RGB565(255, 248, 236), /* header_fg */
        PAL_RGB565(88, 50, 18),    /* heading_fg */
        PAL_RGB565(172, 112, 44),  /* heading_bar */
        PAL_RGB565(142, 64, 16),   /* link_fg */
        PAL_RGB565(242, 224, 192), /* link_bg_tint */
        PAL_RGB565(132, 78, 30),   /* sel_bg */
        PAL_RGB565(255, 248, 236), /* sel_fg */
        PAL_RGB565(248, 210, 96),  /* find_bg */
        PAL_RGB565(40, 24, 10),    /* find_fg */
        PAL_RGB565(232, 220, 194), /* softkey_bg */
        PAL_RGB565(56, 42, 26),    /* softkey_fg */
        PAL_RGB565(148, 96, 44),   /* badge_bg */
        PAL_RGB565(255, 248, 236)  /* badge_fg */
    },
    /* KX_THEME_NIGHT */
    {
        KX_THEME_NIGHT,
        "\xD7\x9C\xD7\x99\xD7\x9C\xD7\x94 (\xD7\x9B\xD7\x94\xD7\x94)", /* לילה (כהה) */
        PAL_RGB565(18, 22, 28),    /* bg */
        PAL_RGB565(28, 34, 44),    /* surface */
        PAL_RGB565(226, 232, 240), /* fg */
        PAL_RGB565(136, 148, 168), /* muted */
        PAL_RGB565(54, 64, 80),    /* border */
        PAL_RGB565(14, 38, 72),    /* header_bg */
        PAL_RGB565(68, 148, 248),  /* header_accent */
        PAL_RGB565(238, 244, 255), /* header_fg */
        PAL_RGB565(130, 190, 255), /* heading_fg */
        PAL_RGB565(74, 152, 248),  /* heading_bar */
        PAL_RGB565(104, 184, 255), /* link_fg */
        PAL_RGB565(26, 44, 68),    /* link_bg_tint */
        PAL_RGB565(36, 106, 198),  /* sel_bg */
        PAL_RGB565(255, 255, 255), /* sel_fg */
        PAL_RGB565(186, 138, 24),  /* find_bg */
        PAL_RGB565(255, 255, 255), /* find_fg */
        PAL_RGB565(24, 30, 38),    /* softkey_bg */
        PAL_RGB565(216, 224, 236), /* softkey_fg */
        PAL_RGB565(46, 98, 168),   /* badge_bg */
        PAL_RGB565(255, 255, 255)  /* badge_fg */
    },
    /* KX_THEME_EMERALD */
    {
        KX_THEME_EMERALD,
        "\xD7\x90\xD7\x9E\xD7\xA8\xD7\x9C\xD7\x93 (\xD7\x99\xD7\xA8\xD7\x95\xD7\xA7)", /* אמרלד (ירוק) */
        PAL_RGB565(242, 250, 245), /* bg */
        PAL_RGB565(226, 242, 232), /* surface */
        PAL_RGB565(18, 42, 28),    /* fg */
        PAL_RGB565(82, 118, 96),   /* muted */
        PAL_RGB565(178, 212, 190), /* border */
        PAL_RGB565(16, 102, 64),   /* header_bg */
        PAL_RGB565(52, 211, 153),  /* header_accent */
        PAL_RGB565(255, 255, 255), /* header_fg */
        PAL_RGB565(12, 82, 50),    /* heading_fg */
        PAL_RGB565(22, 163, 98),   /* heading_bar */
        PAL_RGB565(14, 118, 72),   /* link_fg */
        PAL_RGB565(214, 242, 224), /* link_bg_tint */
        PAL_RGB565(16, 128, 78),   /* sel_bg */
        PAL_RGB565(255, 255, 255), /* sel_fg */
        PAL_RGB565(253, 224, 71),  /* find_bg */
        PAL_RGB565(20, 30, 20),    /* find_fg */
        PAL_RGB565(216, 236, 224), /* softkey_bg */
        PAL_RGB565(18, 42, 28),    /* softkey_fg */
        PAL_RGB565(22, 132, 82),   /* badge_bg */
        PAL_RGB565(255, 255, 255)  /* badge_fg */
    },
    /* KX_THEME_AMOLED */
    {
        KX_THEME_AMOLED,
        "\xD7\xA9\xD7\x97\xD7\x95\xD7\xA8 \xD7\x9E\xD7\x95\xD7\x97\xD7\x9C\xD7\x98", /* שחור מוחלט */
        PAL_RGB565(0, 0, 0),       /* bg */
        PAL_RGB565(14, 18, 24),    /* surface */
        PAL_RGB565(240, 246, 255), /* fg */
        PAL_RGB565(120, 140, 160), /* muted */
        PAL_RGB565(36, 48, 64),    /* border */
        PAL_RGB565(8, 24, 48),     /* header_bg */
        PAL_RGB565(56, 189, 248),  /* header_accent */
        PAL_RGB565(255, 255, 255), /* header_fg */
        PAL_RGB565(125, 211, 252), /* heading_fg */
        PAL_RGB565(56, 189, 248),  /* heading_bar */
        PAL_RGB565(96, 200, 255),  /* link_fg */
        PAL_RGB565(12, 28, 44),    /* link_bg_tint */
        PAL_RGB565(14, 116, 184),  /* sel_bg */
        PAL_RGB565(255, 255, 255), /* sel_fg */
        PAL_RGB565(202, 138, 4),   /* find_bg */
        PAL_RGB565(255, 255, 255), /* find_fg */
        PAL_RGB565(12, 16, 22),    /* softkey_bg */
        PAL_RGB565(220, 232, 248), /* softkey_fg */
        PAL_RGB565(24, 128, 196),  /* badge_bg */
        PAL_RGB565(255, 255, 255)  /* badge_fg */
    },
    /* KX_THEME_ROYAL */
    {
        KX_THEME_ROYAL,
        "\xD7\x9E\xD7\x9C\xD7\x9B\xD7\x95\xD7\xAA\xD7\x99 (\xD7\xA1\xD7\x92\xD7\x95\xD7\x9C)", /* מלכותי (סגול) */
        PAL_RGB565(250, 247, 255), /* bg */
        PAL_RGB565(238, 232, 250), /* surface */
        PAL_RGB565(36, 22, 58),    /* fg */
        PAL_RGB565(112, 92, 142),  /* muted */
        PAL_RGB565(204, 190, 228), /* border */
        PAL_RGB565(76, 29, 149),   /* header_bg */
        PAL_RGB565(245, 158, 11),  /* header_accent */
        PAL_RGB565(255, 255, 255), /* header_fg */
        PAL_RGB565(91, 33, 182),   /* heading_fg */
        PAL_RGB565(217, 119, 6),   /* heading_bar */
        PAL_RGB565(109, 40, 217),  /* link_fg */
        PAL_RGB565(236, 224, 254), /* link_bg_tint */
        PAL_RGB565(109, 40, 217),  /* sel_bg */
        PAL_RGB565(255, 255, 255), /* sel_fg */
        PAL_RGB565(253, 224, 71),  /* find_bg */
        PAL_RGB565(36, 22, 58),    /* find_fg */
        PAL_RGB565(232, 222, 248), /* softkey_bg */
        PAL_RGB565(36, 22, 58),    /* softkey_fg */
        PAL_RGB565(124, 58, 237),  /* badge_bg */
        PAL_RGB565(255, 255, 255)  /* badge_fg */
    }
};

static const kx_font_profile_t g_fonts[PAL_FONT_COUNT] = {
    {
        PAL_FONT_COMPACT,
        "\xD7\xA7\xD7\x95\xD7\x9E\xD7\xA4\xD7\xA7\xD7\x98\xD7\x99 (12px)", /* קומפקטי */
        "\xD7\xA6\xD7\xA4\xD7\x95\xD7\xA3, \xD7\x9E\xD7\xA7\xD7\xA1\xD7\x99\xD7\x9E\xD7\x95\xD7\x9D \xD7\x98\xD7\xA7\xD7\xA1\xD7\x98",
        12, 26, KX_FALSE
    },
    {
        PAL_FONT_RECOMMENDED,
        "\xD7\x9E\xD7\x95\xD7\x9E\xD7\x9C\xD7\xA5 (14px)", /* מומלץ */
        "\xD7\x90\xD7\x99\xD7\x96\xD7\x95\xD7\x9F \xD7\x90\xD7\x99\xD7\x93\xD7\x99\xD7\x90\xD7\x9C\xD7\x99 \xD7\x9C\xD7\x9E\xD7\xA1\xD7\x9A V2000",
        14, 22, KX_TRUE
    },
    {
        PAL_FONT_COMFORTABLE,
        "\xD7\xA0\xD7\x95\xD7\x97 (16px)", /* נוח */
        "\xD7\xA7\xD7\xA8\xD7\x99\xD7\x90 \xD7\x95\xD7\x91\xD7\xA8\xD7\x95\xD7\xA8 \xD7\x9C\xD7\xA7\xD7\xA8\xD7\x99\xD7\x90\xD7\x94 \xD7\x90\xD7\xA8\xD7\x95\xD7\x9B\xD7\x94",
        16, 19, KX_TRUE
    },
    {
        PAL_FONT_LARGE,
        "\xD7\x92\xD7\x93\xD7\x95\xD7\x9C (20px)", /* גדול */
        "\xD7\x90\xD7\x95\xD7\xAA \xD7\x92\xD7\x93\xD7\x95\xD7\x9C\xD7\x94 \xD7\x95\xD7\x91\xD7\x95\xD7\x9C\xD7\x98\xD7\xAA",
        20, 15, KX_FALSE
    },
    { PAL_FONT_TINY, "קטן מאוד (10px)", "יותר טקסט בכל שורה", 10, 32, KX_FALSE }
};

const kx_theme_palette_t *kx_get_theme(kx_theme_id_t id)
{
    int idx = (int)id;
    if (idx < 0 || idx >= KX_THEME_COUNT) idx = 0;
    return &g_themes[idx];
}

const kx_font_profile_t *kx_get_font_profile(pal_font_size_t size)
{
    int idx = (int)size;
    if (idx < 0 || idx >= PAL_FONT_COUNT) idx = (int)PAL_FONT_RECOMMENDED;
    return &g_fonts[idx];
}

const char *kx_get_spacing_label(kx_spacing_id_t sp)
{
    switch (sp) {
    case KX_SPACE_COMPACT:
        return "\xD7\xA6\xD7\xA4\xD7\x95\xD7\xA3 (+2px)";
    case KX_SPACE_RELAXED:
        return "\xD7\x9E\xD7\xA8\xD7\x95\xD7\x95\xD7\x97 (+6px)";
    case KX_SPACE_RECOMMENDED:
    default:
        return "\xD7\x9E\xD7\x95\xD7\x9E\xD7\x9C\xD7\xA5 (+4px)";
    }
}

int kx_get_line_spacing_px(kx_spacing_id_t sp)
{
    switch (sp) {
    case KX_SPACE_COMPACT:     return 2;
    case KX_SPACE_RELAXED:     return 6;
    case KX_SPACE_RECOMMENDED:
    default:                   return 4;
    }
}

void kx_ui_draw_card(int x, int y, int w, int h, kx_u16 fill, kx_u16 border)
{
    if (w < 4 || h < 4) return;
    /* Fill interior with 1px chamfered corners */
    pal_lcd_fill_rect(x + 1, y + 1, w - 2, h - 2, fill);
    pal_lcd_draw_hline(x + 1, y, w - 2, border);
    pal_lcd_draw_hline(x + 1, y + h - 1, w - 2, border);
    pal_lcd_draw_vline(x, y + 1, h - 2, border);
    pal_lcd_draw_vline(x + w - 1, y + 1, h - 2, border);
}

void kx_ui_draw_badge(int x, int y, int w, int h,
                      const char *text, kx_u16 bg, kx_u16 fg)
{
    kx_ui_draw_card(x, y, w, h, bg, bg);
    pal_lcd_draw_text_utf8(x + 2, y + 1, w - 4, h - 2, text, -1,
                           fg, bg, PAL_FONT_COMPACT, PAL_ALIGN_CENTER, KX_TRUE);
}

void kx_ui_draw_scrollbar(int x, int y, int h,
                          int total_items, int visible_items, int scroll_pos,
                          kx_u16 track_col, kx_u16 thumb_col)
{
    int thumb_h;
    int thumb_y;
    int max_scroll;

    if (h < 10 || total_items <= visible_items || total_items <= 0) {
        return;
    }
    pal_lcd_fill_rect(x, y, 3, h, track_col);
    thumb_h = (h * visible_items) / total_items;
    if (thumb_h < 12) thumb_h = 12;
    if (thumb_h > h) thumb_h = h;
    max_scroll = total_items - visible_items;
    thumb_y = y + ((h - thumb_h) * scroll_pos) / max_scroll;
    pal_lcd_fill_rect(x, thumb_y, 3, thumb_h, thumb_col);
}

/* 10x10 1bpp pixel-art icon bitmaps (MSB = left pixel, 10 bits per row) */
static const kx_u16 g_icon_bits[12][10] = {
    /* KX_ICON_BOOK */
    { 0x1FE, 0x3FF, 0x333, 0x333, 0x333, 0x333, 0x333, 0x3FF, 0x1FE, 0x000 },
    /* KX_ICON_SEARCH */
    { 0x0E0, 0x110, 0x208, 0x208, 0x110, 0x0F0, 0x018, 0x00C, 0x006, 0x000 },
    /* KX_ICON_HOME */
    { 0x020, 0x070, 0x0F8, 0x1FC, 0x3FE, 0x1FC, 0x1CC, 0x1CC, 0x1FC, 0x000 },
    /* KX_ICON_DICE */
    { 0x1FE, 0x201, 0x285, 0x201, 0x221, 0x201, 0x285, 0x201, 0x1FE, 0x000 },
    /* KX_ICON_STAR */
    { 0x020, 0x020, 0x070, 0x3FE, 0x1FC, 0x0F8, 0x0F8, 0x18C, 0x202, 0x000 },
    /* KX_ICON_FOLDER */
    { 0x3C0, 0x220, 0x3FF, 0x201, 0x201, 0x201, 0x201, 0x201, 0x3FF, 0x000 },
    /* KX_ICON_LINK */
    { 0x03E, 0x041, 0x09D, 0x040, 0x038, 0x004, 0x172, 0x102, 0x0FC, 0x000 },
    /* KX_ICON_TOC */
    { 0x300, 0x37E, 0x000, 0x300, 0x37E, 0x000, 0x300, 0x37E, 0x000, 0x000 },
    /* KX_ICON_FIND */
    { 0x3FE, 0x000, 0x3C0, 0x060, 0x090, 0x090, 0x06C, 0x006, 0x380, 0x000 },
    /* KX_ICON_FONT */
    { 0x040, 0x0E0, 0x1B0, 0x110, 0x3F8, 0x208, 0x208, 0x208, 0x000, 0x000 },
    /* KX_ICON_THEME */
    { 0x0E0, 0x1F0, 0x3B8, 0x388, 0x388, 0x388, 0x1F0, 0x0E0, 0x000, 0x000 },
    /* KX_ICON_SETTINGS */
    { 0x070, 0x154, 0x0F8, 0x39E, 0x0F8, 0x154, 0x070, 0x000, 0x000, 0x000 }
};

void kx_ui_draw_icon(int x, int y, kx_icon_id_t icon, kx_u16 fg)
{
    int idx = (int)icon;
    int r, c;
    if (idx < 0 || idx >= 12) return;
    for (r = 0; r < 10; r++) {
        kx_u16 bits = g_icon_bits[idx][r];
        if (bits == 0) continue;
        for (c = 0; c < 10; c++) {
            if (bits & (1u << (9 - c))) {
                pal_lcd_fill_rect(x + c, y + r, 1, 1, fg);
            }
        }
    }
}

void kx_ui_draw_progress_bar(int x, int y, int w, int h,
                             int cur, int total, kx_u16 track_col, kx_u16 fill_col)
{
    int fw;
    if (w <= 0 || h <= 0) return;
    pal_lcd_fill_rect(x, y, w, h, track_col);
    if (total <= 0) return;
    if (cur < 0) cur = 0;
    if (cur > total) cur = total;
    fw = (cur * w) / total;
    if (fw < 2 && cur > 0) fw = 2;
    if (fw > w) fw = w;
    if (fw > 0) pal_lcd_fill_rect(x, y, fw, h, fill_col);
}

void kx_ui_draw_pill(int x, int y, int w, int h,
                     const char *text, kx_u16 bg, kx_u16 fg, kx_u16 border)
{
    if (w < 6 || h < 6) return;
    pal_lcd_fill_rect(x + 1, y + 1, w - 2, h - 2, bg);
    pal_lcd_draw_hline(x + 2, y, w - 4, border);
    pal_lcd_draw_hline(x + 2, y + h - 1, w - 4, border);
    pal_lcd_draw_vline(x, y + 2, h - 4, border);
    pal_lcd_draw_vline(x + w - 1, y + 2, h - 4, border);
    if (text && text[0]) {
        pal_lcd_draw_text_utf8(x + 4, y + 1, w - 8, h - 2, text, -1,
                               fg, bg, PAL_FONT_TINY, PAL_ALIGN_CENTER, KX_TRUE);
    }
}

void kx_ui_draw_divider(int x, int y, int w, kx_u16 color, kx_u16 accent)
{
    int aw;
    if (w <= 0) return;
    pal_lcd_draw_hline(x, y, w, color);
    aw = w / 3;
    if (aw > 4) {
        pal_lcd_fill_rect(x + (w - aw) / 2, y, aw, 2, accent);
    }
}
