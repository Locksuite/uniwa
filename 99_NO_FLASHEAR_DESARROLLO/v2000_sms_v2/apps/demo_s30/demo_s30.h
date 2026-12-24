#ifndef DEMO_S30_H
#define DEMO_S30_H

#include "nokia_ui.h"

/* =========================================================================
 * Nokia UI Demo — MOCOR 20A App Module (Safe 0x003E0100+ Window ID)
 * Zero .data / zero .bss / heap-on-demand / stack <= 512 B compliant.
 * ========================================================================= */

#define WIN_DEMO_S30_MAIN   0x003E0100u
#define WIN_ID_DEMO_S30_MAIN MMI_WIN_ID(WIN_DEMO_S30_MAIN)

#define CTRL_DEMO_S30_EDIT  0x003E0108u

void  demo_s30_open(void);
uint8 demo_s30_is_open(void);

#endif /* DEMO_S30_H */
