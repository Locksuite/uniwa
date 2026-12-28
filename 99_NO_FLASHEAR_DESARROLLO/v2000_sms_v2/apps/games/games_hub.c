/* Games collection - hub core: drawing services, per-game records, timers, window. */
#include "games_ui.h"

const game_t *const k_games[N_GAMES] = {
    &game_snake, &game_blocks, &game_breakout, &game_shooter,
    &game_2048, &game_soko, &game_mines, &game_sudoku, &game_fifteen, &game_flip, &game_same,
    &game_chess, &game_c4, &game_reversi, &game_checkers,
};

/* ---------------- basic services ---------------- */
void g_zero(void *p, uint32_t n) { volatile uint8_t *d = (volatile uint8_t *)p; while (n--) *d++ = 0; }
static void g_copy(void *dst, const void *src, uint32_t n) {
    volatile uint8_t *d = (volatile uint8_t *)dst; const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
}

uint32_t g_rnd(app_t *a, uint32_t n) {
    uint32_t x = a->rng ? a->rng : 0x2545F491u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    a->rng = x;
    return n ? x % n : x;
}

int g_dir(int k) {
    if (k == KEY_UP || k == KEY_2) return D_UP;
    if (k == KEY_RIGHT || k == KEY_6) return D_RIGHT;
    if (k == KEY_DOWN || k == KEY_8) return D_DOWN;
    if (k == KEY_LEFT || k == KEY_4) return D_LEFT;
    return D_NONE;
}
int g_is_ok(int k) { return k == KEY_OK || k == KEY_5; }

static int get_fb(app_t *a) {
    uint32_t s = 0, w = 0, h = 0; void *fb = 0;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) || !fb || w < LCD_W || h < LCD_H || s < w) return 0;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->bpp32 = (fmt == 0 || fmt == 9);
    return 1;
}

void g_fill(app_t *a, int x, int y, int w, int h, uint16_t c) {
    if (!a->fb) return;
    y += a->dy;
    if (x < 0) { w += x; x = 0; }
    if (y < STATUS_H) { h -= STATUS_H - y; y = STATUS_H; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;
    if (a->bpp32) {
        uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
        uint32_t c32 = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
        for (int yy = y; yy < y + h; yy++) {
            uint32_t *row = (uint32_t *)a->fb + (uint32_t)yy * a->stride + x;
            for (int xx = 0; xx < w; xx++) row[xx] = c32;
        }
    } else {
        for (int yy = y; yy < y + h; yy++) {
            uint16_t *row = (uint16_t *)a->fb + (uint32_t)yy * a->stride + x;
            for (int xx = 0; xx < w; xx++) row[xx] = c;
        }
    }
}

void g_rrect(app_t *a, int x, int y, int w, int h, uint16_t c) {
    static const uint8_t in[3] = { 3, 1, 1 };
    if (w < 8 || h < 8) { g_fill(a, x, y, w, h, c); return; }
    for (int i = 0; i < 3; i++) {
        g_fill(a, x + in[i], y + i, w - 2 * in[i], 1, c);
        g_fill(a, x + in[i], y + h - 1 - i, w - 2 * in[i], 1, c);
    }
    g_fill(a, x, y + 3, w, h - 6, c);
}

void g_icon(app_t *a, const uint16_t *bm, int x, int y, int sc, uint16_t col) {
    for (int r = 0; r < 12; r++) {
        uint16_t v = bm[r];
        for (int c = 0; c < 12; c++)
            if (v & (0x800 >> c)) g_fill(a, x + c * sc, y + r * sc, sc, sc, col);
    }
}

static void draw_w(app_t *a, int x, int y, int w, int h, const uint16_t *ws, uint32_t len, uint16_t col, uint32_t font, uint32_t align) {
    if (!len || w <= 0) return;
    y += a->dy;
    if (y < STATUS_H) { h -= STATUS_H - y; y = STATUS_H; }
    if (y + h > LCD_H) h = LCD_H - y;
    if (h <= 0) return;
    GUI_RECT_T r = { (int16_t)x, (int16_t)y, (int16_t)(x + w - 1), (int16_t)(y + h - 1) };
    MMI_STRING_T ms = { (const wchar *)ws, (uint16)len, 0u };
    GUISTR_STYLE_T st;
    g_zero(&st, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, align, font, col);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &r, &r, &ms, &st, 0x01u | GUISTR_STATE_WORDBREAK, -1);
}

/* UTF-8 (1..3 byte sequences) -> UTF-16 into a->wbuf */
static uint32_t u8_to_w(app_t *a, const char *s) {
    const uint8_t *p = (const uint8_t *)s; uint32_t n = 0;
    while (*p && n < 199) {
        uint32_t c = *p++;
        if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
        else if (c >= 0xC0 && p[0]) { c = ((c & 0x1F) << 6) | (p[0] & 0x3F); p += 1; }
        a->wbuf[n++] = (uint16_t)c;
    }
    return n;
}
void g_text(app_t *a, int x, int y, int w, int h, const char *u8, uint16_t col, uint32_t font, uint32_t align) {
    draw_w(a, x, y, w, h, a->wbuf, u8_to_w(a, u8), col, font, align);
}
void g_num(app_t *a, int x, int y, int w, int h, uint32_t v, uint16_t col, uint32_t font, uint32_t align) {
    uint16_t t[11]; int n = 0;
    do { t[10 - n] = (uint16_t)('0' + v % 10); v /= 10; n++; } while (v && n < 10);
    draw_w(a, x, y, w, h, t + 11 - n, (uint32_t)n, col, font, align);
}

/* ---------------- records: one file pair per game ---------------- */
static uint32_t crc_fnv(const uint8_t *p, uint32_t n) {
    uint32_t h = 2166136261u;
    while (n--) { h ^= *p++; h *= 16777619u; }
    return h;
}
/* "?:\Games\gNNs.dat"; g < 0: legacy file "?:\Games\scores_s.dat"; slot < 0: directory only */
static void rec_path(app_t *a, char drive, int g, int slot) {
    static const char base[] = "?:\\Games\\g00a.dat";
    static const char old[] = "?:\\Games\\scores_a.dat";
    const char *b = g < 0 ? old : base; uint32_t i = 0;
    for (; b[i]; i++) a->wpath[i] = (uint8_t)b[i];
    a->wpath[i] = 0;
    a->wpath[0] = (uint8_t)drive;
    if (g >= 0) { a->wpath[10] = (uint16_t)('0' + g / 10); a->wpath[11] = (uint16_t)('0' + g % 10); a->wpath[12] = (uint16_t)('a' + slot); }
    else a->wpath[16] = (uint16_t)('a' + slot);
    if (slot < 0) a->wpath[8] = 0;
}
static int read_file(app_t *a, void *buf, uint32_t n) {
    SFS_HANDLE h = FN_SFS_CreateFile(a->wpath, SFS_MODE_READ_EXIST, 0, 0);
    if (!h) return 0;
    uint32_t rd = 0, rc = FN_SFS_ReadFile(h, buf, n, &rd, 0);
    FN_SFS_CloseFile(h);
    return !rc && rd == n;
}
static int rec_load(app_t *a, int g, rec_t *out) {
    rec_t tmp; int found = 0;
    for (int d = 0; d < 2; d++) for (int s = 0; s < 2; s++) {
        rec_path(a, d ? 'E' : 'D', g, s);
        if (!read_file(a, &tmp, sizeof(tmp))) continue;
        if (tmp.magic != REC_MAGIC || tmp.game != g || tmp.crc != crc_fnv((const uint8_t *)&tmp, sizeof(tmp) - 4)) continue;
        if (!found || tmp.seq > out->seq) { g_copy(out, &tmp, sizeof(tmp)); found = 1; }
    }
    return found;
}
void hub_save_rec(app_t *a, int g) {
    rec_t *r = &a->rec[g];
    r->magic = REC_MAGIC; r->game = (uint8_t)g; r->ver = 1; r->seq++;
    r->crc = crc_fnv((const uint8_t *)r, sizeof(*r) - 4);
    for (int d = 0; d < 2; d++) {
        rec_path(a, d ? 'E' : 'D', g, -1);
        FN_SFS_CreateDirectory(a->wpath, 0);       /* fails harmlessly if it exists */
        rec_path(a, d ? 'E' : 'D', g, (int)(r->seq & 1));
        SFS_HANDLE h = FN_SFS_CreateFile(a->wpath, SFS_MODE_WRITE_CREATE, 0, 0);
        if (!h) continue;
        uint32_t wr = 0, rc = FN_SFS_WriteFile(h, r, sizeof(*r), &wr, 0);
        FN_SFS_CloseFile(h);
        if (!rc && wr == sizeof(*r)) return;
    }
}
void g_save(app_t *a) { hub_save_rec(a, a->game); }

static void load_records(app_t *a) {
    legacy_save_t old; int have_old = 0;
    for (int g = 0; g < N_GAMES; g++) {
        rec_t *r = &a->rec[g];
        if (rec_load(a, g, r)) continue;
        g_zero(r, sizeof(*r));
        r->magic = REC_MAGIC; r->game = (uint8_t)g;
        if (!have_old) {                                  /* migrate legacy records once */
            uint32_t best_seq = 0; legacy_save_t t; have_old = -1;
            for (int d = 0; d < 2; d++) for (int s = 0; s < 2; s++) {
                rec_path(a, d ? 'E' : 'D', -1, s);
                if (!read_file(a, &t, sizeof(t)) || t.magic != SAVE_MAGIC || t.crc != crc_fnv((const uint8_t *)&t, sizeof(t) - 4)) continue;
                if (have_old < 0 || t.seq > best_seq) { g_copy(&old, &t, sizeof(t)); best_seq = t.seq; have_old = 1; }
            }
        }
        if (have_old > 0) {
            r->best = old.best[g];
            if (g == 0) r->opt[0] = (uint8_t)((old.sn_speed & 3) | ((old.sn_walls & 1) << 2) | ((old.sn_grow & 1) << 3));
            if (g == 5) r->opt[0] = old.soko_level;
        }
    }
    if (SOKO_LEVEL(a) >= SOKO_LEVELS) SOKO_LEVEL(a) = 0;
}

void hub_reset(app_t *a, int g) {
    for (int i = 0; i < N_GAMES; i++) {
        if (g >= 0 && i != g) continue;
        rec_t *r = &a->rec[i]; uint32_t seq = r->seq; uint8_t o = r->opt[0];
        g_zero(r, sizeof(*r));
        r->seq = seq; r->opt[0] = (uint8_t)(i == 0 ? o : 0);   /* snake keeps its settings */
        hub_save_rec(a, i);                                     /* a zero record, not a deleted file */
    }
}

/* ---------------- timers ---------------- */
static void stop_id(uint8_t *id) { if (*id) { FN_MMK_StopTimer(*id); *id = 0; } }
static int playing(app_t *a) { return a->screen == SC_PLAY && !a->over && !a->paused && a->win; }
static void timer_start(app_t *a) {
    const game_t *g = k_games[a->game];
    stop_id(&a->timer);
    if (!playing(a)) return;
    if (a->kick) a->timer = FN_MMK_CreateWinTimer(a->win, (uint32_t)a->kick * 10u, 0, 0, 0); /* one-shot */
    else if (g->tick) a->timer = FN_MMK_CreateWinTimer(a->win, (uint32_t)g->tick * 10u, 1, 0, 0);
}
static void clock_start(app_t *a) {
    if (!a->clock && playing(a)) a->clock = FN_MMK_CreateWinTimer(a->win, 1000u, 1, 0, 0);
}
static void timers_stop(app_t *a) { stop_id(&a->timer); stop_id(&a->clock); }
static void timers_resume(app_t *a) { timer_start(a); clock_start(a); }

void g_kick_ms(app_t *a, uint32_t ms) {
    uint32_t t = ms / 10u;
    a->kick = (uint8_t)(t ? (t > 255u ? 255u : t) : 1u);
    timer_start(a);
}
void g_kick(app_t *a) { g_kick_ms(a, 30); }

void hub_anim(app_t *a, int kind, int frames) {
    a->fxkind = (uint8_t)kind; a->fx = (uint8_t)frames;
    stop_id(&a->utimer);
    if (a->win && frames) a->utimer = FN_MMK_CreateWinTimer(a->win, 35u, 0, 0, 0);
}

void hub_pause(app_t *a, int on) {
    a->paused = (uint8_t)on;
    if (on) timers_stop(a); else timers_resume(a);
}

/* ---------------- sessions ---------------- */
static void hist_push(rec_t *r, uint32_t kind, uint32_t v) {
    for (int i = REC_HIST - 1; i > 0; i--) r->hist[i] = r->hist[i - 1];
    r->hist[0] = (v > 0x0FFFFFFFu ? 0x0FFFFFFFu : v) | (kind << 28);
}
/* result: R_* or -1 (left unfinished) */
static void session_end(app_t *a, int result) {
    rec_t *r = &a->rec[a->game]; uint8_t fl = k_games[a->game]->flags; uint32_t kind = H_SCORE;
    timers_stop(a);
    if (result < 0 && !a->active) return;
    a->active = 0;
    if (r->plays < 0xFFFF) r->plays++;
    r->secs += a->secs; r->last = a->score; r->total += a->score;
    if (result == R_WIN) {
        kind = H_WIN; r->wins++; r->streak++;
        if (r->streak > r->best_streak) { r->best_streak = r->streak; if (fl & GF_WINS && r->streak > 1) a->newrec = 1; }
        if (a->secs && (!r->best_time || a->secs < r->best_time)) r->best_time = a->secs;
    } else {
        r->streak = 0;
        if (result == R_DRAW) { kind = H_DRAW; r->draws++; }
        else if (result == R_LOSS && fl) { kind = H_LOSS; r->losses++; }
    }
    if (fl & GF_WINS) { if (result == R_WIN) r->best++; }
    else if (fl & GF_LOWER) { if (result == R_WIN && (!r->best || a->score < r->best)) { r->best = a->score; a->newrec = 1; } }
    else if (a->score > r->best) { r->best = a->score; a->newrec = 1; }
    hist_push(r, kind, a->score);
    hub_save_rec(a, a->game);
}

void g_finish(app_t *a, int result) {
    a->over = result == R_WIN ? 2 : result == R_DRAW ? 3 : 1;
    session_end(a, result);
    hub_anim(a, FX_POP, 5);
}

void hub_abandon(app_t *a) {
    if (a->screen == SC_PLAY && !a->over) session_end(a, -1);
    timers_stop(a);
    a->paused = 0; a->menu = 0;
}

void hub_start(app_t *a, uint8_t gi) {
    hub_abandon(a);
    a->game = gi; a->screen = SC_PLAY;
    a->over = 0; a->paused = 0; a->menu = 0; a->score = 0; a->moves = 0; a->kick = 0;
    a->secs = 0; a->active = 0; a->newrec = 0;
    g_zero(&a->u, sizeof(a->u));
    k_games[gi]->init(a);
    timers_resume(a);
}

uint32_t hub_cat_games(uint8_t cat, uint8_t *idx) {
    uint32_t n = 0;
    for (uint8_t i = 0; i < N_GAMES; i++) if (k_games[i]->cat == cat) { if (idx) idx[n] = i; n++; }
    return n;
}

/* ---------------- window ---------------- */
static void render(app_t *a) {
    if (!a->win || !FN_MMK_IsFocusWin(a->win) || !get_fb(a)) return;
    if (!a->recs_loaded) { a->recs_loaded = 1u; load_records(a); }
    a->dy = 0;
    ui_render(a);
    a->dy = 0;
    GUI_RECT_T inv = { 0, STATUS_H, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

static uint32_t games_win_proc(uint32_t win, uint32_t msg, uint32_t param) {
    app_t *a = (app_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != APP_MAGIC) return 0;
    switch (msg) {
    case MSG_OPEN_WINDOW:
        a->win = win;
        a->rng = win ^ sdk_GetTickMs() ^ 0xA5A55A5Au;
        FN_GUIWIN_SetStbState(win);
        FN_GUIWIN_SetSoftkeyDisplay(win, 2, 1);
        FN_GUIWIN_SetTitleDisplay(win, 1);
        a->recs_loaded = 0u;
        return 1;
    case MSG_FULL_PAINT: render(a); return 1;
    case MSG_GET_FOCUS:
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        timers_resume(a);
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, 0, 0);
        return 1;
    case MSG_LOSE_FOCUS:
        /* real-time games open the pause menu; turn-based ones keep their position */
        if (a->screen == SC_PLAY && k_games[a->game]->tick && !a->over) { a->paused = 1; a->menu = 1; a->msel = 0; }
        timers_stop(a);
        stop_id(&a->utimer); a->fx = 0;
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        return 1;
    case MSG_CLOSE_WINDOW:
        hub_abandon(a);
        stop_id(&a->utimer);
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        a->magic = 0;
        FN_SCI_FREE(a, "games.c", 1);
        return 1;
    case MSG_TIMER: {
        uint8_t id = param ? *(volatile uint8_t *)param : 0;
        if (id && id == a->utimer) {                  /* UI animation frame (one-shot) */
            a->utimer = 0;
            if (a->fx && --a->fx) a->utimer = FN_MMK_CreateWinTimer(win, 35u, 0, 0, 0);
            render(a);
            return 1;
        }
        if (id && id == a->clock) {                   /* 1 s play clock */
            if (a->secs < 359999u) a->secs++;
            if (!k_games[a->game]->tick) render(a);   /* time shown in the header */
            return 1;
        }
        if (a->timer && playing(a)) {
            if (a->kick) { a->kick = 0; a->timer = 0; }   /* one-shot timers free themselves */
            a->rng += 0x9E3779B9u;               /* time-dependent entropy */
            k_games[a->game]->step(a);
            render(a);
        }
        return 1;
    }
    }
    if ((msg & 0xFB00u) == 0xFA00u) {
        uint8_t k = (uint8_t)(msg & 0xFFu);
        if (k == KEY_WEB) k = KEY_OK;
        if (k == KEY_RED) return 0;
        a->rng ^= (uint32_t)k * 0x01000193u;
        if (ui_key(a, k)) { FN_MMK_CloseWin(win); return 1; }   /* a is freed on close */
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, 0, 0);
        return 1;
    }
    return 0;
}

void games_open(void) {
    if (sdk_MMK_IsOpenWin(WIN_GAMES_MAIN)) return;
    app_t *a = (app_t *)FN_SCI_ALLOCA(sizeof(app_t), "games.c", 1u);
    if (!a) return;
    g_zero(a, sizeof(*a));
    a->magic = APP_MAGIC;
    static const MMI_WIN_TAB_ITEM_T tab[3] = {
        { 0x0000F001u, (uint32_t)games_win_proc },
        { 0x0000F002u, WIN_ID_GAMES },
        { 0x0000F030u, 0 }
    };
    if (!FN_MMK_CreateWin(tab, a)) { a->magic = 0; FN_SCI_FREE(a, "games.c", 1u); }
}

void games_menu_entry(uint32 p1, uint32 p2) {
    (void)p1;
    (void)p2;
    games_open();
}

