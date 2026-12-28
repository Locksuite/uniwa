/* Games collection - screens: home, game list, game card, statistics, records,
 * settings, confirm dialog, play header, pause menu and result card. */
#define ASSET_ICONS
#include "games_ui.h"

#define C_BG1   RGB(14,20,36)
#define C_BG2   RGB(30,40,68)
#define C_CARD  RGB(36,46,74)
#define C_CARD2 RGB(50,63,98)
#define C_BAR2  RGB(10,14,26)
#define C_RED   RGB(214,70,64)
#define C_GREEN RGB(46,160,90)

static const char *const k_cat_name[CAT_COUNT] = { "פעולה", "חשיבה ופאזלים", "משחקי לוח" };
static const char *const k_cat_desc[CAT_COUNT + 1] = { "נחש, בלוקים, שובר לבנים וחלל", "2048, סודוקו, מוקשים ועוד",
                                                       "שחמט, דמקה, רברסי וארבע בשורה", "שיאים, היסטוריה ואיפוס" };
static const uint8_t  k_cat_icon[CAT_COUNT] = { IC_SHOOTER, IC_SOKO, IC_CHESS };
static const uint16_t k_cat_acc[CAT_COUNT + 1] = { RGB(226,96,70), RGB(64,146,226), RGB(70,176,104), RGB(206,156,44) };

/* ---------------- drawing helpers ---------------- */
static uint16_t mix(uint16_t c1, uint16_t c2, int t) {          /* t: 0 = c1 .. 16 = c2 */
    int r = (((c1 >> 11) & 31) * (16 - t) + ((c2 >> 11) & 31) * t) >> 4;
    int g = (((c1 >> 5) & 63) * (16 - t) + ((c2 >> 5) & 63) * t) >> 4;
    int b = ((c1 & 31) * (16 - t) + (c2 & 31) * t) >> 4;
    return (uint16_t)((r << 11) | (g << 5) | b);
}
static void grad(app_t *a, int x, int y, int w, int h, uint16_t c1, uint16_t c2) {
    for (int i = 0; i < h; i += 2) g_fill(a, x, y + i, w, h - i < 2 ? 1 : 2, mix(c1, c2, i * 16 / h));
}
static void content(app_t *a) { a->dy = (uint8_t)(a->fxkind == FX_SLIDE ? a->fx * 12 : 0); }

static void header(app_t *a, const char *title, const char *sub, uint16_t acc) {
    a->dy = 0;
    grad(a, 0, STATUS_H, LCD_W, BOT - STATUS_H, C_BG1, C_BG2);
    grad(a, 0, HDR_Y, LCD_W, 36, mix(acc, C_BLACK, 5), mix(acc, C_BLACK, 9));
    g_fill(a, 0, HDR_Y + 34, LCD_W, 2, acc);
    if (sub) {
        g_text(a, 6, HDR_Y + 1, 228, 20, title, C_WHITE, 18, ALIGN_CENTER_VMID);
        g_text(a, 6, HDR_Y + 20, 228, 14, sub, C_DIM, 12, ALIGN_CENTER_VMID);
    } else g_text(a, 6, HDR_Y, 228, 34, title, C_WHITE, 20, ALIGN_CENTER_VMID);
    content(a);
}

/* ok = 1: the square centre key (OK) does what the left soft key does -> shown in the middle */
static void softkeys(app_t *a, const char *l, const char *r, int ok) {
    a->dy = 0;
    g_fill(a, 0, BOT, LCD_W, LCD_H - BOT, C_BAR2);
    g_fill(a, 0, BOT, LCD_W, 1, C_CARD2);
    g_text(a, 4, BOT, ok ? 78 : 110, LCD_H - BOT, l, C_WHITE, 16, ALIGN_LEFT_VMID);
    if (ok) {
        g_rrect(a, 84, BOT + 6, 12, 12, C_WHITE);
        g_fill(a, 87, BOT + 9, 6, 6, C_BAR2);
        g_text(a, 98, BOT, 60, LCD_H - BOT, "אישור", C_DIM, 14, ALIGN_CENTER_VMID);
    }
    g_text(a, ok ? 158 : 126, BOT, ok ? 78 : 110, LCD_H - BOT, r, C_WHITE, 16, ALIGN_RIGHT_VMID);
}

static void tile(app_t *a, int x, int y, int s, uint16_t col, int icon) {
    int sc = (s - 4) / 12;
    g_rrect(a, x, y, s, s, col);
    g_fill(a, x + 3, y + 2, s - 6, s / 3, mix(col, C_WHITE, 3));          /* soft gloss */
    g_icon(a, g_icons[icon], x + (s - 12 * sc) / 2, y + (s - 12 * sc) / 2, sc, C_WHITE);
}

/* selectable card: accent frame when selected */
static void card(app_t *a, int x, int y, int w, int h, int on, uint16_t acc) {
    if (on) { g_rrect(a, x, y, w, h, acc); g_rrect(a, x + 2, y + 2, w - 4, h - 4, mix(acc, C_CARD, 11)); }
    else g_rrect(a, x, y, w, h, C_CARD);
}

static char *put_u(char *p, uint32_t v) {
    char t[10]; int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 10);
    while (n) *p++ = t[--n];
    *p = 0;
    return p;
}
static char *put_time(char *p, uint32_t s) {
    uint32_t h = s / 3600, m = (s / 60) % 60;
    if (h) { p = put_u(p, h); *p++ = ':'; *p++ = (char)('0' + m / 10); *p++ = (char)('0' + m % 10); }
    else p = put_u(p, m);
    *p++ = ':'; *p++ = (char)('0' + (s % 60) / 10); *p++ = (char)('0' + s % 10); *p = 0;
    return p;
}
static void txt_time(app_t *a, int x, int y, int w, int h, uint32_t s, uint16_t col, uint32_t font, uint32_t align) {
    char t[16]; put_time(t, s); g_text(a, x, y, w, h, t, col, font, align);
}

static int is_win_game(int g) { return (k_games[g]->flags & (GF_WINS | GF_LOWER)) != 0; }
static uint32_t total_plays(app_t *a, int cat) {
    uint32_t n = 0;
    for (int g = 0; g < N_GAMES; g++) if (cat < 0 || k_games[g]->cat == cat) n += a->rec[g].plays;
    return n;
}

/* ---------------- screens ---------------- */
static void render_home(app_t *a) {
    header(a, "משחקים", "15 משחקים  |  שיאים וסטטיסטיקה לכל משחק", RGB(80,100,170));
    for (int c = 0; c <= CAT_COUNT; c++) {
        int y = 60 + c * 58, on = (c == a->cat); uint16_t acc = k_cat_acc[c];
        card(a, 8, y, 224, 52, on, acc);
        tile(a, 182, y + 5, 42, acc, c < CAT_COUNT ? k_cat_icon[c] : IC_SUDOKU);
        g_text(a, 54, y + 4, 124, 24, c < CAT_COUNT ? k_cat_name[c] : "שיאים וסטטיסטיקה", C_WHITE, 17, ALIGN_RIGHT_VMID);
        g_text(a, 54, y + 28, 124, 20, k_cat_desc[c], on ? C_WHITE : C_DIM, 12, ALIGN_RIGHT_VMID);
        g_rrect(a, 14, y + 12, 34, 28, on ? acc : C_CARD2);
        g_num(a, 14, y + 12, 34, 28, c < CAT_COUNT ? hub_cat_games((uint8_t)c, 0) : total_plays(a, -1), C_WHITE, 15, ALIGN_CENTER_VMID);
    }
    softkeys(a, "בחר", "יציאה", 1);
}

static void best_cell(app_t *a, int x, int y, int w, int g, uint16_t col) {
    uint32_t b = a->rec[g].best;
    if (b) g_num(a, x, y, w, 18, b, col, 15, ALIGN_CENTER_VMID);
    else g_text(a, x, y, w, 18, "---", C_DIM, 13, ALIGN_CENTER_VMID);
    g_text(a, x, y + 16, w, 14, (k_games[g]->flags & GF_WINS) ? "ניצחונות" : (k_games[g]->flags & GF_LOWER) ? "הכי מעט" : "שיא", C_DIM, 11, ALIGN_CENTER_VMID);
}

static void render_list(app_t *a) {
    uint8_t idx[N_GAMES]; uint32_t n = hub_cat_games(a->cat, idx); uint16_t acc = k_cat_acc[a->cat];
    header(a, k_cat_name[a->cat], "אישור: פרטי משחק  |  1-7: התחלה מהירה  |  #: שיאים", acc);
    for (uint32_t i = 0; i < n; i++) {
        const game_t *g = k_games[idx[i]];
        int y = 58 + (int)i * 34, on = (i == a->sel);
        card(a, 6, y, 228, 32, on, acc);
        tile(a, 204, y + 3, 26, g->bar, g->icon);
        g_text(a, 64, y, 136, 32, g->name, C_WHITE, 16, ALIGN_RIGHT_VMID);
        best_cell(a, 10, y + 1, 52, idx[i], C_GOLD);
    }
    softkeys(a, "פתח", "חזור", 1);
}

static void stat_box(app_t *a, int x, int y, const char *label, uint32_t v, int is_time, uint16_t acc) {
    g_rrect(a, x, y, 72, 48, C_CARD);
    g_fill(a, x + 6, y + 2, 60, 2, acc);
    if (is_time) txt_time(a, x, y + 4, 72, 24, v, C_WHITE, 16, ALIGN_CENTER_VMID);
    else if (v || is_time < 0) g_num(a, x, y + 4, 72, 24, v, C_WHITE, 17, ALIGN_CENTER_VMID);
    else g_text(a, x, y + 4, 72, 24, "---", C_DIM, 15, ALIGN_CENTER_VMID);
    g_text(a, x, y + 28, 72, 18, label, C_DIM, 12, ALIGN_CENTER_VMID);
}

static void render_card(app_t *a) {
    const game_t *g = k_games[a->game]; rec_t *r = &a->rec[a->game];
    header(a, g->name, k_cat_name[g->cat], g->bar);
    g_rrect(a, 80, 60, 80, 80, mix(g->bar, C_WHITE, 4));
    tile(a, 84, 64, 72, g->bar, g->icon);
    g_text(a, 8, 60, 70, 20, "<", C_DIM, 16, ALIGN_CENTER_VMID);
    g_text(a, 162, 60, 70, 20, ">", C_DIM, 16, ALIGN_CENTER_VMID);
    g_rrect(a, 8, 146, 224, 68, C_CARD);
    g_text(a, 14, 148, 212, 64, g->help, C_WHITE, 13, ALIGN_RIGHT_VMID);
    stat_box(a, 160, 220, (g->flags & GF_WINS) ? "ניצחונות" : (g->flags & GF_LOWER) ? "שיא (מעט)" : "שיא", r->best, 0, C_GOLD);
    stat_box(a, 84, 220, "משחקים", r->plays, -1, k_cat_acc[g->cat]);
    if (a->game == 5) stat_box(a, 8, 220, "שלב נוכחי", (uint32_t)SOKO_LEVEL(a) + 1, -1, g->bar);
    else stat_box(a, 8, 220, "זמן משחק", r->secs, 1, g->bar);
    g_text(a, 8, 272, 224, 22, a->game == 0 ? "#: סטטיסטיקה   0: הגדרות   חצים: משחק אחר" : "#: סטטיסטיקה מלאה   חצים: משחק אחר",
           C_DIM, 12, ALIGN_CENTER_VMID);
    softkeys(a, "שחק", "חזור", 1);
}

static void stat_row(app_t *a, int i, const char *label, const char *val, uint16_t col) {
    int y = 60 + i * 22;
    g_rrect(a, 8, y, 224, 20, (i & 1) ? C_CARD : C_CARD2);
    g_text(a, 110, y, 116, 20, label, C_DIM, 13, ALIGN_RIGHT_VMID);
    g_text(a, 14, y, 96, 20, val, col, 15, ALIGN_LEFT_VMID);
}

static void render_stats(app_t *a) {
    const game_t *g = k_games[a->game]; rec_t *r = &a->rec[a->game]; char t[24], *p; int i = 0;
    header(a, "סטטיסטיקה", g->name, g->bar);
    if (r->best) put_u(t, r->best); else { t[0] = '-'; t[1] = '-'; t[2] = 0; }
    stat_row(a, i++, (g->flags & GF_WINS) ? "ניצחונות (שיא)" : (g->flags & GF_LOWER) ? "שיא (הכי מעט)" : "שיא אישי", t, C_GOLD);
    put_u(t, r->plays); stat_row(a, i++, "משחקים ששוחקו", t, C_WHITE);
    if (is_win_game(a->game) || r->wins) {
        p = put_u(t, r->wins); *p++ = '/'; p = put_u(p, r->losses); *p++ = '/'; put_u(p, r->draws);
        stat_row(a, i++, "ניצחון/הפסד/תיקו", t, C_WHITE);
        p = put_u(t, r->plays ? (uint32_t)r->wins * 100u / r->plays : 0); *p++ = '%'; *p = 0;
        stat_row(a, i++, "אחוז הצלחה", t, C_GREEN);
        p = put_u(t, r->streak); *p++ = '/'; put_u(p, r->best_streak);
        stat_row(a, i++, "רצף נוכחי/שיא", t, C_WHITE);
    } else {
        put_u(t, r->plays ? r->total / r->plays : 0); stat_row(a, i++, "תוצאה ממוצעת", t, C_WHITE);
        put_u(t, r->last); stat_row(a, i++, "תוצאה אחרונה", t, C_WHITE);
        put_u(t, r->total); stat_row(a, i++, "ניקוד מצטבר", t, C_WHITE);
    }
    put_time(t, r->secs); stat_row(a, i++, "זמן משחק כולל", t, C_WHITE);
    if (r->best_time) put_time(t, r->best_time); else { t[0] = '-'; t[1] = '-'; t[2] = 0; }
    stat_row(a, i++, "ניצחון מהיר ביותר", t, C_WHITE);
    g_text(a, 8, 216, 224, 18, "5 המשחקים האחרונים (החדש מימין)", C_DIM, 12, ALIGN_RIGHT_VMID);
    for (int h = 0; h < REC_HIST; h++) {
        uint32_t e = r->hist[h], kind = e >> 28; int x = 188 - h * 45;
        static const uint16_t kc[5] = { RGB(40,50,80), RGB(46,160,90), RGB(200,64,60), RGB(110,116,140), RGB(60,110,200) };
        g_rrect(a, x, 236, 42, 40, kc[kind < 5 ? kind : 0]);
        if (!kind) { g_text(a, x, 236, 42, 40, "-", C_DIM, 14, ALIGN_CENTER_VMID); continue; }
        g_num(a, x, 238, 42, 20, e & 0x0FFFFFFFu, C_WHITE, 14, ALIGN_CENTER_VMID);
        g_text(a, x, 256, 42, 18, kind == H_WIN ? "ניצחון" : kind == H_LOSS ? "הפסד" : kind == H_DRAW ? "תיקו" : "ניקוד", C_WHITE, 11, ALIGN_CENTER_VMID);
    }
    softkeys(a, "איפוס", "חזור", 0);
}

static void render_confirm(app_t *a) {
    header(a, "איפוס נתונים", 0, C_RED);
    a->dy = 0;
    g_rrect(a, 16, 88, 208, 140, C_RED);
    g_rrect(a, 18, 90, 204, 136, C_CARD);
    g_text(a, 24, 98, 192, 24, "למחוק את כל הנתונים של:", C_WHITE, 15, ALIGN_CENTER_VMID);
    g_text(a, 24, 124, 192, 30, a->confirm < N_GAMES ? k_games[a->confirm]->name : "כל המשחקים", C_GOLD, 19, ALIGN_CENTER_VMID);
    g_text(a, 24, 156, 192, 36, "שיאים, היסטוריה, זמנים וסטטיסטיקה", C_DIM, 13, ALIGN_CENTER_VMID);
    g_text(a, 24, 192, 192, 26, "לא ניתן לבטל פעולה זו", RGB(255,150,140), 13, ALIGN_CENTER_VMID);
    softkeys(a, "מחק", "ביטול", 0);
}

static void render_scores(app_t *a) {
    uint8_t idx[N_GAMES]; uint32_t n = hub_cat_games(a->cat, idx); uint16_t acc = k_cat_acc[CAT_COUNT];
    header(a, "שיאים וסטטיסטיקה", k_cat_name[a->cat], acc);
    g_text(a, 8, 56, 40, 16, "<", C_DIM, 14, ALIGN_LEFT_VMID);
    g_text(a, 192, 56, 40, 16, ">", C_DIM, 14, ALIGN_RIGHT_VMID);
    for (uint32_t i = 0; i < n; i++) {
        uint8_t gi = idx[i]; const game_t *g = k_games[gi]; int y = 58 + (int)i * 31, on = (i == a->ssel);
        card(a, 6, y, 228, 29, on, acc);
        tile(a, 206, y + 2, 25, g->bar, g->icon);
        g_text(a, 88, y, 114, 29, g->name, C_WHITE, 15, ALIGN_RIGHT_VMID);
        uint32_t b = a->rec[gi].best;
        if (b) g_num(a, 46, y, 42, 29, b, C_GOLD, 15, ALIGN_CENTER_VMID);
        else g_text(a, 46, y, 42, 29, "---", C_DIM, 13, ALIGN_CENTER_VMID);
        g_num(a, 10, y, 34, 29, a->rec[gi].plays, C_DIM, 13, ALIGN_CENTER_VMID);
    }
    g_text(a, 104, 276, 128, 18, "משחקים בקטגוריה:", C_DIM, 12, ALIGN_RIGHT_VMID);
    g_num(a, 10, 276, 92, 18, total_plays(a, a->cat), C_WHITE, 14, ALIGN_LEFT_VMID);
    softkeys(a, "איפוס הכל", "חזור", 0);
}

static void render_snake_set(app_t *a) {
    static const char *const labels[4] = { "מהירות", "קירות המסך", "גדילה וניקוד", "התחל משחק" };
    static const char *const spds[4] = { "רגיל", "איטי", "מהיר", "טורבו" };
    uint16_t acc = RGB(40,140,60);
    header(a, "הגדרות נחש", "ימינה/שמאלה לשינוי  |  נשמר אוטומטית", acc);
    for (int i = 0; i < 4; i++) {
        int y = 64 + i * 46, on = (i == a->sel);
        card(a, 10, y, 220, 40, on, acc);
        g_text(a, 112, y, 110, 40, labels[i], C_WHITE, 16, ALIGN_RIGHT_VMID);
        const char *val = "";
        if (i == 0) val = spds[SN_SPEED(a)];
        else if (i == 1) val = SN_WALLS(a) ? "חוסמים" : "פתוחים";
        else if (i == 2) val = SN_GROW(a) ? "כפול (+2)" : "רגיל (+1)";
        if (val[0]) g_text(a, 18, y, 92, 40, val, C_GOLD, 15, ALIGN_LEFT_VMID);
    }
    softkeys(a, "שנה", "חזור", 1);
}

/* ---------------- play screen ---------------- */
static void overlay_box(app_t *a, int x, int y, int w, int h, uint16_t frame) {
    if (a->fxkind == FX_POP && a->fx) { int d = a->fx * h / 12; y += d; h -= 2 * d; d = a->fx * w / 12; x += d; w -= 2 * d; }
    g_rrect(a, x - 2, y - 2, w + 4, h + 4, C_BLACK);
    g_rrect(a, x, y, w, h, frame);
    g_rrect(a, x + 2, y + 2, w - 4, h - 4, C_CARD);
}

static void render_menu(app_t *a, const game_t *g) {
    static const char *const items[4] = { "המשך משחק", "משחק חדש", "איך משחקים?", "יציאה" };
    if (a->menu == 2) {
        overlay_box(a, 14, 66, 212, 196, g->bar);
        if (a->fx > 1) return;
        g_text(a, 20, 70, 200, 28, "איך משחקים", C_GOLD, 18, ALIGN_CENTER_VMID);
        g_text(a, 22, 100, 196, 156, g->help, C_WHITE, 14, ALIGN_RIGHT_VMID);
        return;
    }
    overlay_box(a, 32, 78, 176, 164, g->bar);
    if (a->fx > 1) return;
    g_text(a, 36, 82, 168, 28, "המשחק מושהה", C_WHITE, 18, ALIGN_CENTER_VMID);
    for (int i = 0; i < 4; i++) {
        int y = 114 + i * 31, on = (i == a->msel);
        if (on) g_rrect(a, 40, y, 160, 28, g->bar);
        g_text(a, 44, y, 128, 28, items[i], C_WHITE, 16, ALIGN_RIGHT_VMID);
        g_num(a, 174, y, 22, 28, (uint32_t)i + 1, on ? C_WHITE : C_DIM, 13, ALIGN_CENTER_VMID);
    }
}

static void render_result(app_t *a, const game_t *g) {
    rec_t *r = &a->rec[a->game];
    uint16_t fr = a->over == 2 ? C_GREEN : a->over == 3 ? RGB(120,126,150) : (g->flags ? C_RED : g->bar);
    const char *title = a->over == 2 ? (a->game == 5 ? "השלב הושלם!" : "ניצחון!") : a->over == 3 ? "תיקו" : (g->flags ? "הפסד" : "המשחק נגמר");
    overlay_box(a, 22, 82, 196, 172, fr);
    if (a->fx > 1) return;
    g_fill(a, 24, 84, 192, 30, fr);
    g_text(a, 24, 84, 192, 30, title, C_WHITE, 20, ALIGN_CENTER_VMID);
    int y = 118;
    if (a->newrec) {
        g_rrect(a, 40, y, 160, 22, (a->fx & 1) ? C_WHITE : C_GOLD);
        g_text(a, 40, y, 160, 22, (g->flags & GF_WINS) ? "רצף ניצחונות שיא!" : "שיא חדש!", C_BLACK, 15, ALIGN_CENTER_VMID);
        y += 26;
    } else y += 6;
    g_text(a, 120, y, 90, 20, "תוצאה", C_DIM, 14, ALIGN_RIGHT_VMID);
    g_num(a, 30, y, 88, 20, a->score, C_WHITE, 16, ALIGN_LEFT_VMID);
    g_text(a, 120, y + 22, 90, 20, (g->flags & GF_WINS) ? "ניצחונות" : "שיא", C_DIM, 14, ALIGN_RIGHT_VMID);
    g_num(a, 30, y + 22, 88, 20, r->best, C_GOLD, 16, ALIGN_LEFT_VMID);
    g_text(a, 120, y + 44, 90, 20, "זמן", C_DIM, 14, ALIGN_RIGHT_VMID);
    txt_time(a, 30, y + 44, 88, 20, a->secs, C_WHITE, 16, ALIGN_LEFT_VMID);
    g_text(a, 26, 226, 188, 24, "אישור: שוב   |   ימני: יציאה", C_DIM, 12, ALIGN_CENTER_VMID);
}

static void render_play(app_t *a) {
    const game_t *g = k_games[a->game];
    a->dy = 0;
    g_fill(a, 0, STATUS_H, LCD_W, BOT - STATUS_H, g->bg);
    grad(a, 0, HDR_Y, LCD_W, 32, mix(g->bar, C_WHITE, 2), mix(g->bar, C_BLACK, 4));
    g_num(a, 4, HDR_Y, 64, 20, a->score, C_WHITE, 18, ALIGN_LEFT_VMID);
    g_text(a, 4, HDR_Y + 19, 64, 13, "ניקוד", C_DIM, 11, ALIGN_LEFT_VMID);
    g_num(a, 172, HDR_Y, 64, 20, a->rec[a->game].best, C_GOLD, 16, ALIGN_RIGHT_VMID);
    g_text(a, 172, HDR_Y + 19, 64, 13, (g->flags & GF_WINS) ? "ניצחונות" : "שיא", C_DIM, 11, ALIGN_RIGHT_VMID);
    g_text(a, 68, HDR_Y, 104, 19, g->name, C_WHITE, 14, ALIGN_CENTER_VMID);
    txt_time(a, 68, HDR_Y + 18, 104, 14, a->secs, C_DIM, 12, ALIGN_CENTER_VMID);
    g->draw(a);
    if (a->over) { render_result(a, g); softkeys(a, "שוב", "יציאה", 1); }
    else if (a->menu == 2) softkeys(a, "", "חזור", 0);
    else if (a->menu) { render_menu(a, g); softkeys(a, "בחר", "המשך", 1); }
    else softkeys(a, "תפריט", "השהה", 0);
    if (a->menu == 2) render_menu(a, g);
}

void ui_render(app_t *a) {
    switch (a->screen) {
    case SC_HOME: render_home(a); break;
    case SC_LIST: render_list(a); break;
    case SC_SCORES: render_scores(a); break;
    case SC_SNAKE_SET: render_snake_set(a); break;
    case SC_CARD: render_card(a); break;
    case SC_STATS: render_stats(a); break;
    case SC_CONFIRM: render_confirm(a); break;
    default: render_play(a); break;
    }
}

/* ---------------- input ---------------- */
static int up(int k) { return k == KEY_UP || k == KEY_2; }
static int down(int k) { return k == KEY_DOWN || k == KEY_8; }
static int left(int k) { return k == KEY_LEFT || k == KEY_4; }
static int right(int k) { return k == KEY_RIGHT || k == KEY_6; }
static uint8_t wrap(int v, uint32_t n) { return (uint8_t)((v + (int)n) % (int)n); }

static void open_card(app_t *a, uint8_t gi) { a->game = gi; a->screen = SC_CARD; }
static void list_pos(app_t *a) {                     /* a->cat / a->sel follow a->game */
    uint8_t idx[N_GAMES]; uint32_t n;
    a->cat = k_games[a->game]->cat; n = hub_cat_games(a->cat, idx);
    for (uint32_t i = 0; i < n; i++) if (idx[i] == a->game) a->sel = (uint8_t)i;
}
static void ask_reset(app_t *a, uint8_t target) { a->confirm = target; a->back = a->screen; a->screen = SC_CONFIRM; }

static int key_play(app_t *a, int k) {
    const game_t *g = k_games[a->game];
    if (a->over) {
        if (g_is_ok(k) || k == KEY_LSK) hub_start(a, a->game);
        else if (k == KEY_RSK) open_card(a, a->game);
        return 0;
    }
    if (a->menu == 2) { a->menu = 1; return 0; }
    if (a->menu) {
        int pick = -1;
        if (up(k)) a->msel = wrap(a->msel - 1, 4);
        else if (down(k)) a->msel = wrap(a->msel + 1, 4);
        else if (k >= (int)KEY_1 && k <= (int)KEY_4) pick = k - (int)KEY_1;
        else if (g_is_ok(k) || k == KEY_LSK) pick = a->msel;
        else if (k == KEY_RSK) pick = 0;
        if (pick == 0) { a->menu = 0; hub_pause(a, 0); }
        else if (pick == 1) hub_start(a, a->game);
        else if (pick == 2) { a->menu = 2; hub_anim(a, FX_POP, 3); }
        else if (pick == 3) { hub_abandon(a); open_card(a, a->game); }
        return 0;
    }
    if (k == KEY_LSK || k == KEY_RSK) {
        a->menu = 1; a->msel = k == KEY_RSK ? 3 : 0;
        hub_pause(a, 1); hub_anim(a, FX_POP, 3);
        return 0;
    }
    a->active = 1;
    g->key(a, k);
    return 0;
}

int ui_key(app_t *a, uint8_t k) {
    uint8_t idx[N_GAMES]; uint8_t old = a->screen;
    switch (a->screen) {
    case SC_HOME:
        if (up(k)) a->cat = wrap(a->cat - 1, CAT_COUNT + 1);
        else if (down(k)) a->cat = wrap(a->cat + 1, CAT_COUNT + 1);
        else if (k == KEY_RSK) return 1;
        else if (k == KEY_HASH) { a->back = SC_HOME; a->cat = a->cat < CAT_COUNT ? a->cat : 0; a->ssel = 0; a->screen = SC_SCORES; }
        else if (g_is_ok(k) || k == KEY_LSK || (k >= KEY_1 && k <= KEY_4)) {
            if (k >= KEY_1 && k <= KEY_4) a->cat = (uint8_t)(k - KEY_1);
            if (a->cat == CAT_COUNT) { a->back = SC_HOME; a->cat = 0; a->ssel = 0; a->screen = SC_SCORES; }
            else { a->screen = SC_LIST; a->sel = 0; }
        }
        break;
    case SC_LIST: {
        uint32_t n = hub_cat_games(a->cat, idx);
        if (up(k)) a->sel = wrap(a->sel - 1, n);
        else if (down(k)) a->sel = wrap(a->sel + 1, n);
        else if (k == KEY_HASH) { a->back = SC_LIST; a->ssel = a->sel; a->screen = SC_SCORES; }
        else if (k == KEY_0 && idx[a->sel] == 0) { a->game = 0; a->screen = SC_SNAKE_SET; a->sel = 0; }
        else if (k >= KEY_1 && k <= KEY_9 && (uint32_t)(k - KEY_1) < n) { a->sel = (uint8_t)(k - KEY_1); hub_start(a, idx[a->sel]); }
        else if (g_is_ok(k) || k == KEY_LSK) open_card(a, idx[a->sel]);
        else if (k == KEY_RSK) a->screen = SC_HOME;
        break;
    }
    case SC_CARD: {
        uint32_t n = hub_cat_games(k_games[a->game]->cat, idx);
        list_pos(a);
        if (g_is_ok(k) || k == KEY_LSK) hub_start(a, a->game);
        else if (k == KEY_HASH) { a->back = SC_CARD; a->screen = SC_STATS; }
        else if (k == KEY_0 && a->game == 0) { a->screen = SC_SNAKE_SET; a->sel = 0; }
        else if (left(k) || right(k)) { a->sel = wrap(a->sel + (left(k) ? 1 : -1), n); a->game = idx[a->sel]; hub_anim(a, FX_SLIDE, 2); }
        else if (k == KEY_RSK) { a->screen = SC_LIST; }
        break;
    }
    case SC_STATS:
        if (k == KEY_LSK) ask_reset(a, a->game);
        else if (k == KEY_RSK || g_is_ok(k)) a->screen = a->back == SC_SCORES ? SC_SCORES : SC_CARD;
        break;
    case SC_CONFIRM:
        if (k == KEY_LSK || g_is_ok(k)) hub_reset(a, a->confirm < N_GAMES ? a->confirm : -1);
        if (k == KEY_LSK || g_is_ok(k) || k == KEY_RSK) a->screen = a->back;
        if (a->screen == SC_STATS) a->back = SC_CARD;
        break;
    case SC_SCORES: {
        uint32_t n = hub_cat_games(a->cat, idx);
        if (a->ssel >= n) a->ssel = 0;
        if (left(k)) { a->cat = wrap(a->cat + 1, CAT_COUNT); a->ssel = 0; }
        else if (right(k)) { a->cat = wrap(a->cat - 1, CAT_COUNT); a->ssel = 0; }
        else if (up(k)) a->ssel = wrap(a->ssel - 1, n);
        else if (down(k)) a->ssel = wrap(a->ssel + 1, n);
        else if (g_is_ok(k)) { a->game = idx[a->ssel]; a->screen = SC_STATS; a->back = SC_SCORES; }
        else if (k == KEY_LSK) { a->back = SC_SCORES; a->confirm = 0xFF; a->screen = SC_CONFIRM; }
        else if (k == KEY_RSK) { a->screen = SC_HOME; if (a->cat > CAT_COUNT) a->cat = 0; }
        break;
    }
    case SC_SNAKE_SET:
        if (up(k)) a->sel = wrap(a->sel - 1, 4);
        else if (down(k)) a->sel = wrap(a->sel + 1, 4);
        else if (k == KEY_RSK) { a->game = 0; a->screen = SC_CARD; }
        else if (left(k) || right(k) || g_is_ok(k) || k == KEY_LSK) {
            uint8_t *o = &a->rec[0].opt[0];
            if (a->sel == 0) *o = (uint8_t)((*o & ~3u) | ((*o + (left(k) ? 3u : 1u)) & 3u));
            else if (a->sel == 1) *o ^= 4u;
            else if (a->sel == 2) *o ^= 8u;
            else { hub_start(a, 0); break; }
            hub_save_rec(a, 0);
        }
        break;
    default:
        key_play(a, k);
        break;
    }
    if (a->screen != old && a->screen != SC_PLAY) hub_anim(a, FX_SLIDE, 3);
    return 0;
}
