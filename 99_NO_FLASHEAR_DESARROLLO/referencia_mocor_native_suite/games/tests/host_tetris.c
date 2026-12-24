/* Host build of the falling-blocks game (g_action.c) for tests/test_tetris_host.py. */
#define GAME_SRC "../g_action.c"
#include "host_shim.c"
blocks_t *h_bl(void) { return &g_app.u.bl; }
void h_init(void) { h_reset(); game_blocks.init(&g_app); }
void h_key(int k) { game_blocks.key(&g_app, k); }
void h_step(void) { game_blocks.step(&g_app); }
uint32_t h_score(void) { return g_app.score; }
void h_set_score(uint32_t s) { g_app.score = s; }
const uint8_t *h_kpos(void) { return &k_pos[0][0][0]; }
