#ifndef HEBREW_CAL_H
#define HEBREW_CAL_H

#include "nokia_ui.h"
#include "sms_v2.h"
#include "jewish_core.h"

/* =========================================================================
 * Calendario Hebreo (Luaj) — MOCOR 20A App Module
 * - Zero .data / zero .bss / heap-on-demand / stack <= 512 B compliant
 * ========================================================================= */

#define WIN_HEBREW_CAL_MAIN   0x003E0110u
#define WIN_ID_HEBREW_CAL_MAIN MMI_WIN_ID(WIN_HEBREW_CAL_MAIN)

#define CTRL_HEBREW_CAL_EDIT  0x003E0118u

void  hebrew_cal_open(void);
void  hebrew_cal_open_for_rd(int32 rd);
uint8 hebrew_cal_is_open(void);
void  hebrew_cal_menu_entry(uint32 p1, uint32 p2);

#endif /* HEBREW_CAL_H */
