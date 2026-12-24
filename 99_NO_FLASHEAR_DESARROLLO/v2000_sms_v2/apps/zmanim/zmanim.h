#ifndef ZMANIM_H
#define ZMANIM_H

#include "nokia_ui.h"
#include "sms_v2.h"
#include "../hebrew_cal/jewish_core.h"

/* =========================================================================
 * Zmanim (net.sf.times Halachic Times style) — MOCOR 20A App Module
 * - Zero .data / zero .bss / heap-on-demand / stack <= 512 B compliant
 * ========================================================================= */

#define WIN_ZMANIM_MAIN    0x003E0120u
#define WIN_ID_ZMANIM_MAIN MMI_WIN_ID(WIN_ZMANIM_MAIN)

#define CTRL_ZMANIM_EDIT   0x003E0128u

void  zmanim_open(void);
void  zmanim_open_for_rd(int32 rd);
uint8 zmanim_is_open(void);
void  zmanim_menu_entry(uint32 p1, uint32 p2);

#endif /* ZMANIM_H */
