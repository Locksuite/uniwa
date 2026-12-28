#ifndef GAMES_APP_H
#define GAMES_APP_H

#include "v2000_sdk.h"

#define WIN_GAMES_MAIN 0x003E0140u

void games_open(void);
void games_menu_entry(uint32 p1, uint32 p2);

#endif /* GAMES_APP_H */
