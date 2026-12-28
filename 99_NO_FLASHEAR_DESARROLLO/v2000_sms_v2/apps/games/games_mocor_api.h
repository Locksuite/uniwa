#ifndef GAMES_MOCOR_API_H
#define GAMES_MOCOR_API_H

/* Stock V05 (MOCOR 20A / UMS9117) adapter for ported Native Games Hub.
 * Zero raw 0x88xxxxxx literals: all addresses come from v2000_sdk.h.
 * Fixes upstream mocor-native-suite KEY_*, MSG_*, SFS_*, timer, and LCD_DEV_MAIN bugs. */

#include "v2000_sdk.h"

typedef uint32 SFS_HANDLE;
typedef uint32 MMI_WIN_ID_T;
typedef uint32 MMI_MESSAGE_ID_E;

typedef struct { uint32 msg_id; uint32 data; } MMI_WIN_TAB_ITEM_T;

/* Local LCD_DEV_MAIN in ROM (.rodata) — replaces OOB 0x88F0E68C */
static const GUI_LCD_DEV_INFO k_games_lcd_dev = { 0u, 0u };
#define LCD_DEV_MAIN (&k_games_lcd_dev)

/* ---- memory (ARM32 veneers via v2000_sdk.h) ---- */
#define FN_SCI_ALLOCA sdk_SCI_ALLOCA
#define FN_SCI_FREE   sdk_SCI_FREE

/* ---- windows / messages / timers ---- */
#define FN_MMK_CreateWin(tab, data)  sdk_MMK_CreateWin((const uint32 *)(tab), (uint32)(data))
#define FN_MMK_CloseWin(win)         sdk_MMK_CloseWin((win))
#define FN_MMK_GetWinAddData(win)    sdk_MMK_GetWinAddDataPtr((win))
#define FN_MMK_PostMsg(w, m, p, s)   sdk_MMK_PostMsg((w), (m), (p), (s))
#define FN_MMK_IsFocusWin(win)       sdk_MMK_IsFocusWin((win))
/* Stock V05 MMK_CreateWinTimer requires non-NULL __FILE__ and __LINE__ */
#define FN_MMK_CreateWinTimer(w, ms, per, f, l) sdk_MMK_StartWinTimer((w), (ms), (per), "games.c", (uint32)__LINE__)
#define FN_MMK_StopTimer(id)         sdk_MMK_StopTimer((id))

#define FN_MMIDEFAULT_TurnOnBackLight       sdk_MMIDEFAULT_TurnOnBackLight
#define FN_MMIDEFAULT_AllowTurnOffBackLight sdk_AllowTurnOffBackLight
#define FN_GUIWIN_SetTitleDisplay           sdk_GUIWIN_SetTitleDisplay
#define FN_GUIWIN_SetSoftkeyDisplay         sdk_GUIWIN_SetSoftkeyDisplay
#define FN_GUIWIN_SetStbState               sdk_GUIWIN_SetStbState

/* ---- LCD / text ---- */
#define FN_GUILCD_GetPixelFormat sdk_GUILCD_GetPixelFormat
#define FN_GUILCD_GetLayerInfo   sdk_GUILCD_GetLayerInfo
#define FN_GUILCD_InvalidateRect sdk_StoreUpdateRect
#define FN_GUISTR_STYLE_Init     sdk_GUISTR_STYLE_Init
#define FN_GUISTR_DrawTextInRect sdk_GUISTR_DrawTextInRect

/* ---- file system (SFS Internal — never calls forbidden sdk_SFS_CreateFile!) ---- */
#define FN_SFS_CreateFile      sdk_SFS_CreateFileInternal
#define FN_SFS_CloseFile       sdk_SFS_CloseFile
#define FN_SFS_ReadFile        sdk_SFS_ReadFileInternal
#define FN_SFS_WriteFile       sdk_SFS_WriteFileInternal
#define FN_SFS_CreateDirectory sdk_SFS_CreateDirectory

#define SFS_MODE_READ_EXIST    0x31u
#define SFS_MODE_WRITE_CREATE  0x22u

/* Physical UNIWA V2000 key mapping (Stock V05 verified):
 *   LSK = 0x16 (KEY_OK in v2000_sdk.h)
 *   Center D-Pad = 0x1B (KEY_WEB in v2000_sdk.h)
 *   RSK = 0x17 (KEY_CANCEL in v2000_sdk.h)
 *   0 = 0x12, * = 0x11, # = 0x13, RED = 0x18 */
#undef KEY_OK
#define KEY_LSK 0x16u
#define KEY_OK  0x1Bu
#define KEY_RSK 0x17u

#define ALIGN_LEFT_VMID   6u
#define ALIGN_RIGHT_VMID  7u
#define ALIGN_CENTER_VMID 8u
#define GUISTR_STATE_WORDBREAK 0x08u

#endif /* GAMES_MOCOR_API_H */
