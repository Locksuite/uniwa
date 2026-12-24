/* Games - interface between the hub core (hub.c) and the screens (ui.c). */
#pragma once
#include "games.h"

enum { FX_SLIDE = 1, FX_POP };

/* hub.c */
void     hub_start(app_t *a, uint8_t gi);     /* new session of game gi (records an unfinished one) */
void     hub_abandon(app_t *a);               /* leave the current session (recorded if it had input) */
void     hub_pause(app_t *a, int on);
void     hub_reset(app_t *a, int g);          /* g < 0: every game */
void     hub_save_rec(app_t *a, int g);
void     hub_anim(app_t *a, int kind, int frames);
uint32_t hub_cat_games(uint8_t cat, uint8_t *idx);

/* ui.c */
void     ui_render(app_t *a);
int      ui_key(app_t *a, uint8_t k);         /* returns 1: close the window */
