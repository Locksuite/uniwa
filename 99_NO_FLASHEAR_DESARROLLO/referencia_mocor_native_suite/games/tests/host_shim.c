/* Host-side shim: compiles a game source file natively (clang/gcc on the Mac) with the hub services stubbed,
 * so pure game logic can be tested from Python (ctypes) without the firmware UI.
 * Build: cc -shared -fPIC -DGAME_SRC='"../g_action.c"' -I.. host_shim.c -o libgame.dylib */
#include "../games.h"
#include GAME_SRC

static app_t g_app;
static int g_finished = -100;

void g_zero(void *p, uint32_t n) { uint8_t *d = p; while (n--) *d++ = 0; }
uint32_t g_rnd(app_t *a, uint32_t n) {
    uint32_t x = a->rng ? a->rng : 0x2545F491u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5; a->rng = x;
    return n ? x % n : x;
}
void g_fill(app_t *a, int x, int y, int w, int h, uint16_t c) { (void)a; (void)x; (void)y; (void)w; (void)h; (void)c; }
void g_rrect(app_t *a, int x, int y, int w, int h, uint16_t c) { (void)a; (void)x; (void)y; (void)w; (void)h; (void)c; }
void g_text(app_t *a, int x, int y, int w, int h, const char *u8, uint16_t col, uint32_t font, uint32_t align) {
    (void)a; (void)x; (void)y; (void)w; (void)h; (void)u8; (void)col; (void)font; (void)align;
}
void g_num(app_t *a, int x, int y, int w, int h, uint32_t v, uint16_t col, uint32_t font, uint32_t align) {
    (void)a; (void)x; (void)y; (void)w; (void)h; (void)v; (void)col; (void)font; (void)align;
}
void g_icon(app_t *a, const uint16_t *bm, int x, int y, int sc, uint16_t col) { (void)a; (void)bm; (void)x; (void)y; (void)sc; (void)col; }
int g_dir(int k) {                                          /* same mapping as hub.c */
    if (k == KEY_UP || k == KEY_2) return D_UP;
    if (k == KEY_RIGHT || k == KEY_6) return D_RIGHT;
    if (k == KEY_DOWN || k == KEY_8) return D_DOWN;
    if (k == KEY_LEFT || k == KEY_4) return D_LEFT;
    return D_NONE;
}
int g_is_ok(int k) { return k == KEY_OK || k == KEY_5; }
void g_finish(app_t *a, int result) { a->over = 1; g_finished = result; }
void g_save(app_t *a) { (void)a; }
void g_kick(app_t *a) { (void)a; }
void g_kick_ms(app_t *a, uint32_t ms) { (void)a; (void)ms; }

/* exported to Python */
app_t *h_app(void) { return &g_app; }
int h_finished(void) { return g_finished; }
void h_reset(void) { g_zero(&g_app, sizeof g_app); g_finished = -100; }
