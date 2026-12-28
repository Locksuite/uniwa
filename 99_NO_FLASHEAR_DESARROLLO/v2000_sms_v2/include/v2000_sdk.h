#ifndef V2000_SDK_H
#define V2000_SDK_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* =========================================================================
 * Stock V05 (CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025) SDK Bindings
 * Verified addresses on UMS9117 / MOCOR 20A (u5 base 0x88000000, k5 0x80a05e00)
 * ========================================================================= */

typedef uint8_t  uint8;
typedef uint16_t uint16;
typedef uint32_t uint32;
typedef uint64_t uint64;
typedef int8_t   int8;
typedef int16_t  int16;
typedef int32_t  int32;
typedef int64_t  int64;
typedef uint16_t wchar;
typedef uint8_t  BOOLEAN;

#ifndef TRUE
#define TRUE  1
#define FALSE 0
#endif

#ifndef PNULL
#define PNULL ((void *)0)
#endif

#define LCD_W 240
#define LCD_H 320

/* --- Color helpers (RGB565 for GUI_FillRect & GUISTR_STYLE_T.font_color) --- */
#define RGB565(r, g, b) ((uint16)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | (((b) & 0xF8u) >> 3)))
#define RGB888(r, g, b) ((uint32)((((uint32)(r) & 0xFFu) << 16) | (((uint32)(g) & 0xFFu) << 8) | ((uint32)(b) & 0xFFu)))
#define RGB888_TO_565(c) ((uint16)(((((uint32)(c) >> 16) & 0xF8u) << 8) | ((((uint32)(c) >> 8) & 0xFCu) << 3) | (((uint32)(c) & 0xF8u) >> 3)))

/* --- Fundamental Structures (verified from Stock V05 u5 disassembly) --- */
typedef struct {
    int16 left;
    int16 top;
    int16 right;
    int16 bottom;
} GUI_RECT_T;

typedef struct {
    GUI_RECT_T v_rect;
    GUI_RECT_T h_rect;
} GUI_BOTH_RECT_T;

typedef struct {
    uint32 lcd_id;
    uint32 block_id;
} GUI_LCD_DEV_INFO;

typedef struct {
    const wchar *wstr_ptr;
    uint16       wstr_len;
    uint16       _pad;
} MMI_STRING_T;

/* GUISTR_STYLE_T = 44 bytes (0x2c) verified from 0x885e92b4..0x885e92e2 & E2a3 */
typedef struct {
    uint32 font;        /* +0x00: px height (10..200) */
    uint16 font_color;  /* +0x04: RGB565! (0x885e92de ldrh r1, [r4, #4]) */
    uint16 _pad06;      /* +0x06 */
    uint32 align;       /* +0x08: 0=left, 1=right, 2=center */
    uint32 effect;      /* +0x0c */
    uint16 edge_color;  /* +0x10 */
    uint16 bg_color;    /* +0x12 */
    uint16 line_space;  /* +0x14 */
    uint16 char_space;  /* +0x16 */
    uint16 region_num;  /* +0x18 */
    uint16 _pad1a;      /* +0x1a */
    uint32 _pad1c;      /* +0x1c */
    void  *region_ptr;  /* +0x20 */
    uint16 region_cnt;  /* +0x24 */
    uint16 _pad26;      /* +0x26 */
    uint32 _pad28;      /* +0x28 */
} GUISTR_STYLE_T;

_Static_assert(sizeof(GUISTR_STYLE_T) == 0x2c, "GUISTR_STYLE_T must be 0x2c bytes");

#define GUISTR_STATE_V05         0x00000019u
#define GUISTR_STATE_SINGLE_LINE 0x00000019u
#define GUISTR_STATE_MULTILINE   0x00000019u

#define ALIGN_LEFT   0u
#define ALIGN_RIGHT  1u
#define ALIGN_HMIDDLE 2u

/* TM structs verified from MMISMS_GetCurTimeSec (0x880b2b88) */
typedef struct {
    uint8  mday;
    uint8  mon;
    uint16 year;
    uint8  wday;
    uint8  _pad[3];
} SCI_DATE_T;

typedef struct {
    uint8 sec;
    uint8 min;
    uint8 hour;
    uint8 _pad;
} SCI_TIME_T;

typedef struct {
    uint8  tm_sec;   /* +0 */
    uint8  tm_min;   /* +1 */
    uint8  tm_hour;  /* +2 */
    uint8  tm_mday;  /* +3 */
    uint8  tm_mon;   /* +4 */
    uint8  tm_wday;  /* +5 */
    uint16 _pad6;    /* +6 */
    uint16 tm_year;  /* +8 */
    uint8  _rest[14];
} MMI_TM_T; /* 24 bytes total per Second2Tm (0x880c37c6) */

/* --- MMISMS Types & Structures --- */
#define MMISMS_MAX_ME_NUM_V2   1500u
#define MMISMS_NV_MAX_ME_V2    1500u
#define NV_SMS_BASE_ME_ID      0xC380u
#define NV_SMS_LOCK_ITEM_ID    0x00070008u /* 200 bytes */
#define NV_SMS_PARAM_ITEM_ID   0x00070011u /* 800 bytes */

#define MMISMS_RAM_NV17_ADDR   0x81AD05A0u /* 800 bytes in RAM */
#define MMISMS_ORDER_LIST_ADDR 0x81ACE798u /* g_mmisms_order struct (+0xc8 = master head) */
#define MMISMS_ORDER_HEAD_PTR  (*(MMISMS_STATE_T * volatile *)(MMISMS_ORDER_LIST_ADDR + 0xC8u))
#define MMISMS_UNREAD_MT_SIM(s) (*(volatile uint16 *)(MMISMS_ORDER_LIST_ADDR + 0x2Au + ((uint32)(s) * 2u)))
#define MMISMS_UNREAD_MT_ALL    (*(volatile uint16 *)(MMISMS_ORDER_LIST_ADDR + 0x36u))

/* MN_SMS_STORAGE_E verified directly from 0x88b5b7ee & 0x88b3d8aa: 1=ME, 2=SIM */
#define MN_SMS_STORAGE_NONE 0u
#define MN_SMS_STORAGE_ME   1u
#define MN_SMS_STORAGE_SIM  2u

/* MN_SMS_STATUS_E (MNSMS_UpdateSmsStatusEx 0x8809dfb4) */
#define MN_SMS_FREE_SPACE       0u
#define MN_SMS_MT_READED        1u
#define MN_SMS_MT_TO_BE_READ    2u
#define MN_SMS_MO_TO_BE_SEND    3u
#define MN_SMS_MO_SENT          4u
#define MN_SMS_MO_SR_NOT_RECV   5u
#define MN_SMS_MO_SR_NOT_STORE  6u
#define MN_SMS_MO_SR_STORE      7u
#define MN_SMS_SR_READED        8u  /* informe de entrega; Stock guarda 8 en 0x883d084e y 0x88b5c634 */
#define MN_SMS_SR_TO_BE_READ    9u

/* MMISMS_MO_MT_TYPE_E in MMISMS_STATE_T.flags bits [6:3] */
#define MMISMS_MT_NOT_READ      1u
#define MMISMS_MT_HAVE_READ     2u
#define MMISMS_MT_SR_NOT_READ   3u
#define MMISMS_MT_SR_HAVE_READ  4u
#define MMISMS_MO_SEND_SUCC     5u  /* 0x88b3c4b6: NV 4..7 (enviado) -> 5, NV 3 -> 6; bandeja 2 = 5, bandeja 3 = 6 */
#define MMISMS_MO_SEND_FAIL     6u
#define MMISMS_MO_DRAFT         7u
#define MMISMS_ES_MIO(m)        ((m) >= MMISMS_MO_SEND_SUCC)

/* Flag helpers inside MMISMS_STATE_T.flag (+0x0c) verified from 0x88b5b7ec..0x88b5b962 */
#define STATE_STORAGE(f)      ((uint32)(f) & 0x3u)           /* 1=ME, 2=SIM */
#define STATE_IS_UCS2(f)      (((uint32)(f) >> 7) & 0x1u)
#define STATE_MO_MT(f)        (((uint32)(f) >> 3) & 0xFu)
#define STATE_SET_MO_MT(f, v) ((((uint32)(f)) & ~(0xFu << 3)) | (((uint32)(v) & 0xFu) << 3))
#define STATE_BOX(f)          (((uint32)(f) >> 9) & 0x7u)
/* La SIM esta en 12-14 para telefono y SIM (BootRead 0x88b5b800, GetAddrByOrder 0x88389088); 18-20 es la carpeta */
#define STATE_DUAL_SYS(f)     (((uint32)(f) >> 12) & 0x7u)
#define STATE_LARGO(f)         (((f) >> 7) & 1u)  /* es parte de un mensaje largo (0x88b3b548) */
#define STATE_IS_LOCKED(f)    (((uint32)(f) >> 16) & 0x1u)

/* Verified MMISMS_STATE_T (0x74 = 116 bytes) from 0x88389050 & 0x88af7c53 */
typedef struct MMISMS_STATE_TAG {
    /* Mensaje largo: 0x88b3b4b0 compara referencia, total y grupo ((parte-1)/6); 0x88b3f452 ordena por parte.
     * Stock encadena de a 6 partes: uno de 10 son dos entradas de la lista (1..6 y 7..10). */
    uint16 longsms_seq;     /* +0x00 */
    uint8  longsms_max;     /* +0x02 */
    uint8  longsms_cur;     /* +0x03 desde 1 */
    uint32 time;            /* +0x04 */
    uint16 record_id;       /* +0x08 */
    uint16 pad0a;           /* +0x0a */
    uint32 flag;            /* +0x0c */
    uint8  addr_raw[42];    /* +0x10..0x39 ([0]=bcd_len, [1]=ton, [2..]=bcd_digits) */
    uint8  preview_len;     /* +0x3a (<= 28 bytes / 14 wchars) */
    uint8  pad3b;           /* +0x3b */
    wchar  preview[14];     /* +0x3c..0x57 (14 wchars preview) */
    uint8  _pad58[8];       /* +0x58 (NOT content_len) */
    struct MMISMS_STATE_TAG *next_ptr;      /* +0x60 */
    uint8  head_number_info[12];            /* +0x64..0x6f */
    struct MMISMS_STATE_TAG *longsms_next;  /* +0x70 */
} MMISMS_STATE_T;

_Static_assert(sizeof(MMISMS_STATE_T) == 0x74, "MMISMS_STATE_T must be 0x74 bytes");
_Static_assert(__builtin_offsetof(MMISMS_STATE_T, next_ptr) == 0x60 || sizeof(void *) != 4, "next_ptr");

/* Stock ME NV record size = 0xE8 (232 bytes), TPDU +0x12..+0xc0, SPARE UNUSED +0xc2..+0xcf */
typedef struct {
    uint8  raw[0xE8];
} MMISMS_NV_RECORD_T;

/* MMK Window Table tags verified from 0x8815c48c, 0x880594ee & 0x88bf5b2c */
#define WIN_TAG_FUNC        0x0000F001u
#define WIN_TAG_ID          0x0000F002u
#define WIN_TAG_LIST        0x0000F009u
#define WIN_TAG_EDIT_TEXT   0x0000F00Au
#define WIN_TAG_SOFTKEY     0x0000F020u
#define WIN_TAG_TITLE       0x0000F021u
#define WIN_TAG_HIDE_STATUS 0x0000F029u
#define WIN_TAG_END         0x0000F030u

/* MMK Control Create struct (24 B) verified from 0x88b63078 */
typedef struct {
    uint32           ctrl_id;
    uint32           guid;
    uint32           parent_win_handle;
    uint32           parent_ctrl_handle;
    void            *init_data_ptr;
    uint32           is_active;
} MMI_CONTROL_CREATE_T;

/* TEXTEDIT GUID = 0x3e8 (remapped by 0x88b4d134 with type=1 to 0x40b SPRD_GUI_TEXTEDIT_ID),
 * init data = 28 bytes (0x1c) verified from 0x88058cac & 0x88b4d114 */
#define SPRD_GUI_TEXTEDIT_ID 0x000003E8u
#define GUIEDIT_TYPE_TEXT    1u
typedef struct {
    uint16          add_data;      /* +0x00: 0 */
    uint16          str_max_len;   /* +0x02: max wchars */
    GUI_BOTH_RECT_T both_rect;     /* +0x04..+0x13 (16 B) */
    uint32          type;          /* +0x14: 1 = GUIEDIT_TYPE_TEXT -> remaps to 0x40B */
    uint32          pad18;         /* +0x18: 0 */
} GUIEDIT_INIT_DATA_T;

_Static_assert(sizeof(GUIEDIT_INIT_DATA_T) == 28, "GUIEDIT_INIT_DATA_T must be 28 bytes");

/* MMK Messages & Keycodes verified from MMK_DispatchMsg (0x88b2919e), 0x88014ad0 & CTRLLIST/CTRLBASEEDIT */
#define MSG_TIMER         0xF020u
#define MSG_OPEN_WINDOW   0xF021u
#define MSG_CLOSE_WINDOW  0xF022u
#define MSG_LOSE_FOCUS    0xF023u
#define MSG_GET_FOCUS     0xF024u
#define MSG_FULL_PAINT    0xF025u
#define MSG_CTL_GET_ACTIVE  0xF032u
#define MSG_CTL_LOSE_ACTIVE 0xF033u
#define MSG_CTL_PAINT       0xF035u

#define MSG_NOTIFY_OK_ALT 0xE000u
#define MSG_NOTIFY_OK     0xE001u
#define MSG_NOTIFY_CANCEL 0xE002u
#define MSG_NOTIFY_MIDSK  0xE004u
#define MSG_EDIT_UPDATE   0xE030u /* MSG_NOTIFY_EDITBOX_UPDATE_STRNUM */
#define MSG_EDIT_MAXTEXT  0xE031u
#define MSG_EDIT_IMSYNC   0xE093u

#define KEY_UP            0x01u
#define KEY_DOWN          0x02u
#define KEY_LEFT          0x03u
#define KEY_RIGHT         0x04u
#define KEY_GREEN         0x05u
#define KEY_1             0x08u
#define KEY_2             0x09u
#define KEY_3             0x0Au
#define KEY_4             0x0Bu
#define KEY_5             0x0Cu
#define KEY_6             0x0Du
#define KEY_7             0x0Eu
#define KEY_8             0x0Fu
#define KEY_9             0x10u
#define KEY_STAR          0x11u
#define KEY_0             0x12u
#define KEY_HASH          0x13u
#define KEY_OK            0x16u /* LSK */
#define KEY_CANCEL        0x17u /* RSK */
#define KEY_RED           0x18u
#define KEY_WEB           0x1Bu /* Center D-Pad / CSK */

#define MSG_KEYDOWN_BASE    0xFA00u
#define MSG_KEYUP_BASE      0xFB00u
#define MSG_KEYLONG_BASE    0xFC00u
#define MSG_KEYPRESSUP_BASE 0xFD00u
#define MSG_KEYREPEAT_BASE  0xFE00u

#define MSG_KEYDOWN_UP     (MSG_KEYDOWN_BASE | KEY_UP)
#define MSG_KEYDOWN_DOWN   (MSG_KEYDOWN_BASE | KEY_DOWN)
#define MSG_KEYDOWN_LEFT   (MSG_KEYDOWN_BASE | KEY_LEFT)
#define MSG_KEYDOWN_RIGHT  (MSG_KEYDOWN_BASE | KEY_RIGHT)
#define MSG_KEYDOWN_GREEN  (MSG_KEYDOWN_BASE | KEY_GREEN)
#define MSG_KEYDOWN_RED    (MSG_KEYDOWN_BASE | KEY_RED)
#define MSG_KEYDOWN_STAR   (MSG_KEYDOWN_BASE | KEY_STAR)
#define MSG_KEYDOWN_0      (MSG_KEYDOWN_BASE | KEY_0)
#define MSG_KEYDOWN_1      (MSG_KEYDOWN_BASE | KEY_1)
#define MSG_KEYDOWN_2      (MSG_KEYDOWN_BASE | KEY_2)
#define MSG_KEYDOWN_3      (MSG_KEYDOWN_BASE | KEY_3)
#define MSG_KEYDOWN_4      (MSG_KEYDOWN_BASE | KEY_4)
#define MSG_KEYDOWN_5      (MSG_KEYDOWN_BASE | KEY_5)
#define MSG_KEYDOWN_6      (MSG_KEYDOWN_BASE | KEY_6)
#define MSG_KEYDOWN_7      (MSG_KEYDOWN_BASE | KEY_7)
#define MSG_KEYDOWN_8      (MSG_KEYDOWN_BASE | KEY_8)
#define MSG_KEYDOWN_9      (MSG_KEYDOWN_BASE | KEY_9)
#define MSG_KEYDOWN_HASH   (MSG_KEYDOWN_BASE | KEY_HASH)
#define MSG_KEYDOWN_OK     (MSG_KEYDOWN_BASE | KEY_OK)
#define MSG_KEYDOWN_CANCEL (MSG_KEYDOWN_BASE | KEY_CANCEL)
#define MSG_KEYDOWN_WEB    (MSG_KEYDOWN_BASE | KEY_WEB)

#define MSG_KEYREPEAT_UP     (MSG_KEYREPEAT_BASE | KEY_UP)
#define MSG_KEYREPEAT_DOWN   (MSG_KEYREPEAT_BASE | KEY_DOWN)
#define MSG_KEYREPEAT_CANCEL (MSG_KEYREPEAT_BASE | KEY_CANCEL)
#define MSG_KEYLONG_0        (MSG_KEYLONG_BASE | KEY_0)
#define MSG_KEYLONG_GREEN    (MSG_KEYLONG_BASE | KEY_GREEN)
#define MSG_KEYLONG_CANCEL   (MSG_KEYLONG_BASE | KEY_CANCEL)
#define MSG_KEYLONG_HASH     (MSG_KEYLONG_BASE | KEY_HASH)
#define MSG_KEYLONG_STAR     (MSG_KEYLONG_BASE | KEY_STAR)

/* =========================================================================
 * ARM32 Veneers (call via fn pointers -> blx rN)
 * ========================================================================= */
#define sdk_SCI_ALLOCA   ((void *(*)(uint32, const char *, uint32))0x8809e1fcu)
#define sdk_SCI_ALLOC    ((void *(*)(uint32, const char *, uint32))0x8809e42cu)
#define sdk_SCI_FREE     ((void  (*)(void *, const char *, uint32))0x8809e444u)
#define sdk_SCI_MEMCPY   ((void *(*)(void *, const void *, uint32))0x8809e48cu)
#define sdk_SCI_MEMCLR   ((void  (*)(void *, uint32))0x8809e45cu)
#define sdk_strlen       ((uint32(*)(const char *))0x8809e494u)
#define sdk_memcmp       ((int32 (*)(const void *, const void *, uint32))0x8809e424u)
#define sdk_sprintf      ((int32 (*)(char *, const char *, ...))0x8809e4acu)
#define sdk_TraceLow     ((void  (*)(const char *, ...))0x8809e464u)
#define sdk_TM_GetTime   ((void  (*)(SCI_TIME_T *))0x8809e1c4u)
#define sdk_TM_GetDate   ((void  (*)(SCI_DATE_T *))0x8809e204u)
#define sdk_EFS_NvRead   ((uint32(*)(uint16 id, uint16 len, void *buf))0x8809e1b4u)
#define sdk_EFS_NvWrite  ((uint32(*)(uint16 id, uint16 len, const void *buf, uint8 async))0x8809de04u)
#define sdk_MNSMS_ReadSms          ((uint32(*)(uint32 dual_sys, uint32 storage, uint16 rec_id))0x8809df3cu)
#define sdk_MNSMS_GetSmsNum        ((uint32(*)(uint32 dual_sys, uint32 storage, uint16 *max_out, uint16 *used_out))0x8809df94u)
#define sdk_MNSMS_UpdateSmsStatus  ((uint32(*)(uint32 dual_sys, uint32 storage, uint16 rec_id, uint32 mn_status))0x8809dfb4u)

/* =========================================================================
 * Thumb Firmware Functions (all OR'd with | 1)
 * ========================================================================= */
#define sdk_Tm2Second         ((uint32 (*)(uint32, uint32, uint32, uint32, uint32, uint32))0x880c36a3u)
#define sdk_Second2Tm         ((void   (*)(MMI_TM_T *out, uint32 sec))0x880c37c7u)
#define sdk_GetCurTimeSec     ((uint32 (*)(void))0x880b2b89u)

#define sdk_MMINV_Read        ((uint32 (*)(uint32 item_id, void *buf))0x885fac35u)
#define sdk_MMINV_Write       ((uint32 (*)(uint32 item_id, const void *buf))0x885fad19u)

#define sdk_GUI_FillRect          ((void   (*)(const GUI_LCD_DEV_INFO *dev, GUI_RECT_T r, uint16 rgb565))0x880b0311u)
#define sdk_GUISTR_DrawTextInRect ((void   (*)(const GUI_LCD_DEV_INFO *dev, const GUI_RECT_T *disp_r, const GUI_RECT_T *clip_r, const MMI_STRING_T *str, const GUISTR_STYLE_T *st, uint32 state, int32 dir))0x885eb3dbu)
#define sdk_GUISTR_Width          ((uint16 (*)(const GUISTR_STYLE_T *st, const MMI_STRING_T *str, uint32 state))0x885e9a81u)
#define sdk_StoreUpdateRect       ((void   (*)(const GUI_LCD_DEV_INFO *dev, GUI_RECT_T rect))0x88ad21cdu)
#define sdk_GetStringWidth        ((uint16 (*)(uint16 font, const wchar *wstr, uint16 len, uint16 char_space))0x8801bda7u)
#define sdk_GetFontHeight         ((uint16 (*)(uint16 font, const wchar *wstr, uint16 len))0x8801c165u)

#define sdk_MMK_CreateWin         ((uint32 (*)(const uint32 *win_tab, uint32 add_data))0x88b2745du)
#define sdk_MMK_CloseWin          ((uint8  (*)(uint32 win_id))0x885fa243u)
#define sdk_MMK_IsOpenWin         ((uint8  (*)(uint32 win_id))0x88b280e7u)
#define sdk_MMK_GetFocusWin       ((uint32 (*)(void))0x88b28655u)
#define sdk_MMK_IsFocusWin        ((uint8  (*)(uint32 win_id))0x88b28683u)
#define sdk_MMK_SetActiveCtrl     ((uint8  (*)(uint32 ctrl_handle, uint8 is_paint))0x8835c025u)
#define sdk_MMK_SetAtvCtrl        ((void   (*)(uint32 win_id, uint32 ctrl_id))0x8835c12du)
#define sdk_MMK_SetCtrlDisableActive ((void (*)(uint32 ctrl_handle, uint32 is_disable))0x8835c423u)
#define sdk_MMK_GetCtrlHandle     ((uint32 (*)(uint32 win_id, uint32 ctrl_id))0x8835bec1u)
#define sdk_MMK_GetCtrlPtr        ((void  *(*)(uint32 ctrl_handle))0x8835be9bu)
#define sdk_IGUICTRL_GetCtrlHandle ((uint32 (*)(const void *ctrl_ptr))0x88b4d25du)
#define sdk_MMK_GetWinAddData     ((uint32 (*)(uint32 win_id))0x88b287e3u)
#define sdk_MMK_GetWinAddDataPtr  ((void  *(*)(uint32 win_id))0x88b28725u)
#define sdk_MMK_SetWinAddData     ((void   (*)(uint32 win_id, uint32 data))0x88b287cbu)
#define sdk_MMK_SendMsg           ((uint8  (*)(uint32 handle, uint32 msg_id, const void *param))0x8835a553u)
#define sdk_MMK_PostMsg           ((uint8  (*)(uint32 handle, uint32 msg_id, const void *param, uint32 sz))0x8835a611u)
#define sdk_MMK_CreateControl     ((void  *(*)(const MMI_CONTROL_CREATE_T *cr))0x8835bc05u)
#define sdk_MMK_StartWinTimer     ((uint8  (*)(uint32 win_id, uint32 ms, uint32 is_period, const char *file, uint32 line))0x88b29c5du)
#define sdk_MMK_StopTimer         ((void   (*)(uint8 timer_id))0x88b29c9bu)
#define sdk_MMK_ConvIdToHandle    ((uint32 (*)(uint32 id))0x88b27503u)
#define sdk_GUIAPICTRL_SetRect    ((void   (*)(uint32 ctrl, const GUI_RECT_T *rect))0x887e5babu)
#define sdk_GUIAPICTRL_SetBothRect ((uint8 (*)(uint32 ctrl_handle, const GUI_BOTH_RECT_T *br))0x887e5c41u)

/* CTRLTEXTEDIT APIs (verified from 0x880aa19f..0x880aa6c5 & 0x88af75af..0x88af7603) */
#define sdk_EDIT_GetString        ((void   (*)(uint32 ctrl, MMI_STRING_T *out))0x880aa19fu)
#define sdk_EDIT_SetString        ((void   (*)(uint32 ctrl, const wchar *wstr, uint16 len))0x880aa1dbu)
#define sdk_EDIT_ClearAllStr      ((uint32 (*)(uint32 ctrl))0x880aa2cdu)
#define sdk_EDIT_SetDividingLine  ((void   (*)(uint32 ctrl, uint16 width, uint16 color565))0x880aa553u)
#define sdk_EDIT_SetHandleRedKey  ((void   (*)(uint32 flag, uint32 ctrl))0x880aa573u)
#define sdk_EDIT_SetSoftkey       ((void   (*)(uint32 ctrl, uint32 idx, uint16 mode, uint32 text_id, uint32 icon_or_str, void *p5))0x880aa621u)
#define sdk_EDIT_SetStyle         ((void   (*)(uint32 ctrl, uint32 style))0x880aa6c5u)
#define sdk_EDIT_SetDispImIcon    ((uint32 (*)(uint32 ctrl, uint32 is_disp))0x88af75afu)
#define sdk_EDIT_SetFont          ((void   (*)(uint32 ctrl, const uint32 *font_ptr, const uint16 *color565_ptr))0x88af7603u)
#define sdk_IM_GetType            ((uint32 (*)(uint32 im_handle))0x88064d1bu)
#define sdk_IM_GetMethod          ((uint32 (*)(uint32 im_handle))0x88064d2du)

/* MMISMS / Phonebook / SIM / Call / Native Submenus */
#define sdk_SMS_IsInit            ((uint32 (*)(void))0x885e7dcfu)
#define sdk_SMS_IsOrderReady      ((uint32 (*)(void))0x885e8a6fu)
#define sdk_GetBoxCount           ((uint16 (*)(uint32 box))0x88b3cdc1u)
/* Sacar un mensaje de la lista de Stock, o cambiarlo de estado (sacar + insertar una copia). El nodo
 * viejo queda en cero y su memoria se reutiliza: despues de llamarlas no se puede volver a mirar.
 * La sublista se elige por el estado que dice el nodo: nunca tocar flag antes de llamarlas. */
#define sdk_UnlinkOrder           ((uint32 (*)(MMISMS_STATE_T *st))0x88b3c389u)
#define sdk_ChangeOrder           ((uint32 (*)(MMISMS_STATE_T *st, MMISMS_STATE_T *copia))0x88b3cd93u)
#define sdk_GetOrderByBox         ((MMISMS_STATE_T *(*)(uint32 box, uint16 idx))0x88b3be1bu)
#define sdk_GetAddrByOrder        ((uint32 (*)(const MMISMS_STATE_T *st, uint32 *sim_out, char *ascii_out, uint32 max_len))0x88388ffdu)
#define sdk_PB_GetNameByNumber    ((uint32 (*)(const void *bcd_len_ton_digits, MMI_STRING_T *out, uint32 max_len, uint32 zero))0x88af7c53u)
#define sdk_GetPBName_Stock       ((void   (*)(const MMISMS_STATE_T *st, MMI_STRING_T *out, uint16 max_len))0x88b3b80du)
#define sdk_SMS_ReadByOrder       ((uint32 (*)(const MMISMS_STATE_T *st, void (*cb)(void *), uint32 zero, uint32 win_id))0x880b84e9u)
#define sdk_SMS_GetReadContent    ((void   (*)(void *blk_0x728))0x885e9019u)
#define sdk_SMS_ExtractReadBody   ((void   (*)(const void *blk, wchar *w_out, uint16 *len_out))0x885c74afu)
#define sdk_GetCurOrderId         ((MMISMS_STATE_T *(*)(void))0x885e8733u)
#define sdk_ShowNewMsgPrompt      ((void   (*)(void))0x885c8995u)
#define sdk_WriteMsgWithData_Stock ((void  (*)(uint32 dual_sys, const MMI_STRING_T *msg, uint32 r2, const uint8 *dest, uint32 len))0x88b64df7u)
#define sdk_EnterStockSmsInit     ((void   (*)(void))0x8836f6d3u)
#define sdk_MMISMS_RefreshOrder1  ((void   (*)(void))0x88b3d425u)
#define sdk_MMISMS_RefreshOrder2  ((void   (*)(void))0x88b3d4adu)
#define sdk_MMISMS_SetOrderMarked ((void   (*)(const MMISMS_STATE_T *st, uint32 marked))0x88b3eb45u)
#define sdk_MMISMS_SetAllOrderMarked ((void (*)(uint32 marked))0x88b3eb57u)
#define sdk_MMISMS_GetBoxTypeByOrder ((uint32 (*)(const MMISMS_STATE_T *st))0x88b3b43bu)
#define sdk_MMISMS_EnterDelWaitWin ((void  (*)(const uint32 *win_tab, uint32 (*cb)(void *, void *), void *p))0x885c9425u)

#define sdk_NV_ReadSmsItem    ((uint8  (*)(uint16 rec_id, MMISMS_NV_RECORD_T *out))0x88aae34bu)
#define sdk_DecodeSmsTpdu     ((uint32 (*)(uint32 dual_sys, uint32 tpdu_type, uint16 tpdu_len, const uint8 *tpdu, void *out_ud, void *out_udh))0x8835131cu) /* ARM32 veneer */
#define sdk_DecodeContent     ((void   (*)(uint32 dual_sys, uint8 is_ucs2, uint16 tpdu_len, const uint8 *tpdu, void *out_content))0x88b5af0fu)
#define sdk_ClearDestList     ((void   (*)(void))0x88b4116du)
#define sdk_AppendDestAddr    ((uint8  (*)(const char *num_ascii, uint8 num_len, void *dest_list_plus2))0x88b41179u)
#define sdk_SendSmsWithData   ((uint32 (*)(uint32 dual_sys, uint8 is_resend, const void *dest_info_0x1034, const wchar *wptr, uint32 wlen, const void *cb))0x880b8ec1u)
#define sdk_IsSimOk           ((uint8  (*)(uint32 dual_sys))0x88360e4bu)
#define sdk_GetSimAvailNum    ((uint16 (*)(uint16 *first_sim_out))0x88360e87u)
#define sdk_GetAnsOrigSim     ((uint8  (*)(void))0x88b04241u)
#define sdk_GetPrefSim        ((uint32 (*)(void))0x88b0435bu)
#define sdk_GetPBName         ((uint8  (*)(const uint8 *ascii_num, MMI_STRING_T *name_out, uint16 max_len))0x88b5bfe9u)
#define sdk_OpenPBPicker      ((void   (*)(uint32 list_type, uint32 sel_type, uint32 mode, uint16 max_cnt, uint32 caller_win_id, void (*cb)(uint32)))0x88af7b53u)
#define sdk_PB_GetSelectCount ((uint32 (*)(uint32 handle))0x88af7d2bu)
#define sdk_PB_GetSelectNumber ((void  (*)(uint32 handle, uint8 *out, uint32 max_len, uint16 idx))0x88af7b89u)
#define sdk_MMIPB_ExtractToDest ((uint8 (*)(void *dest_buf_0x1034, uint32 pb_handle, uint32 msg_id_0x500))0x88b656a5u)
#define sdk_MakeCall          ((uint32 (*)(uint32 dual_sys, const uint8 *num_ascii, uint16 len, uint32 a3, uint32 a4, uint32 a5, uint32 a6, uint32 a7))0x88349f17u)
#define sdk_MMISMS_SaveNumToPB ((void  (*)(const MMISMS_STATE_T *st, const char *ascii_num))0x88389411u)
#define sdk_UpdateSmsIcon     ((void   (*)(uint32 flag))0x885e9041u)
#define sdk_MainMenu_GetStaticItemData ((uint32 (*)(uint32 menu_id, uint32 group_id, void *out))0x8839fcc9u)

/* Stock native sub-windows callable straight from Thread List Options / Settings */
#define sdk_EnterTemplatesWin ((void   (*)(void))0x88b7241du)
#define sdk_EnterSimMsgWin    ((void   (*)(void))0x8838dd9du)
#define sdk_EnterVoicemailWin ((void   (*)(void))0x88384f47u)
#define sdk_EnterCellBcastWin ((void   (*)(void))0x88b55f21u)
#define sdk_EnterStockSetWin  ((void   (*)(void))0x88b73011u)
#define sdk_EnterClassicSms   ((void   (*)(uint8 is_reenter))0x88b72ce7u)

/* Stock SFS (kept declared, never invoked at boot or MSG_OPEN_WINDOW) */
#define sdk_SFS_CreateFile    ((uint32 (*)(const wchar *name, uint32 access_mode, uint32 a, uint32 b))0x88351cf3u)
#define sdk_SFS_CloseFile     ((uint32 (*)(uint32 h))0x8835262du)
#define sdk_SFS_ReadFile      ((uint32 (*)(uint32 h, void *buf, uint32 to_read, uint32 *read_out, void *ov))0x883526abu)
#define sdk_SFS_WriteFile     ((uint32 (*)(uint32 h, const void *buf, uint32 to_write, uint32 *written_out, void *ov))0x88352701u)

/* --- Dictado por 4G: microfono, datos moviles y sockets -------------------------------------------
 * Direcciones del Stock V05 trazadas en el binario y ejecutadas en Unicorn con el codigo real del
 * firmware (herramientas en dictado/verificacion/). Las pares son veneers ARM: se llaman sin bit 0.
 * Solo las usa src/sms_v2_voice_red.c, y solo si el dictado esta configurado. */
#define sdk_PDP_Active        ((uint32 (*)(const void *info_0x6c))0x88b093ffu)
#define sdk_PDP_Deactive      ((uint32 (*)(uint32 app_handler))0x88b095cbu)
#define sdk_PDP_LinkIndex     ((uint32 (*)(uint32 dual_sys))0x887e3655u)
#define sdk_PDP_LinkItem      ((const uint8 *(*)(uint32 dual_sys, uint32 index))0x8808d25bu)
#define sdk_sock_socket       ((uint32 (*)(uint32 family, uint32 type, uint32 proto, uint32 netid))0x8832f533u)
#define sdk_sock_setsockopt   ((int32  (*)(uint32 so, uint32 name, void *val))0x8832f8bdu)
#define sdk_sock_connect      ((int32  (*)(uint32 so, const void *addr, uint32 len))0x8832f885u)
#define sdk_sock_send         ((int32  (*)(uint32 so, const void *buf, uint32 len, uint32 flags))0x8832f917u)
#define sdk_sock_recv         ((int32  (*)(uint32 so, void *buf, uint32 len, uint32 flags))0x8832f8f7u)
#define sdk_sock_errno        ((int32  (*)(uint32 so))0x8832f949u)
#define sdk_sock_close        ((int32  (*)(uint32 so))0x8832f945u)
/* Una consulta DNS sin esperar: *err > 0 = todavia no. La funcion publica (0x8832f2bd) hace esto mismo en
 * un lazo de hasta 10 s dentro de la tarea que la llama: desde la pantalla congela las teclas. */
#define sdk_dns_consulta      ((const uint8 *(*)(const char *name, uint32 af, uint32 netif, int32 *err, void *cero))0x882de9a1u)
#define sdk_dns_netif         ((uint32 (*)(uint32 netid))0x882a2fadu)
#define sdk_AUDIO_CreateRec   ((uint32 (*)(uint32 codec, uint32 a1, uint32 dev, uint32 a3, void *buf, uint32 len, uint32 a6, uint32 a7, uint32 a8))0x883513fcu)
#define sdk_AUDIO_Play        ((uint32 (*)(uint32 h, uint32 zero))0x8835142cu)
#define sdk_AUDIO_Stop        ((uint32 (*)(uint32 h))0x88351424u)
#define sdk_AUDIO_Close       ((uint32 (*)(uint32 h))0x8835145cu)
#define sdk_AUDIO_GetObject   ((uint32 *(*)(uint32 h))0x8809e32cu)
#define sdk_AUDIO_GetDevice   ((uint32 *(*)(uint32 hdev))0x8809e344u)
#define sdk_GetTickMs         ((uint32 (*)(void))0x8809e414u)
/* 0x88aa9fdf, que figuraba con este nombre, no hace nada: llama a dos funciones vacias */
#define sdk_AllowTurnOffBackLight ((void (*)(uint32 allow))0x88aaaa5fu)
#define V2000_HCODEC_NULL_PTR ((const volatile uint32 *)0x81703cb4u)   /* "NULL_CODEC" */
#define V2000_HDEV_REC_PTR    ((const volatile uint32 *)0x81703cf8u)   /* "ARMVB_RECORD" */

/* --- SFS_FIND_DATA_T (0x22C = 556 B, verified at V05 0x88352850 / V09 0x8856e352) --- */
typedef struct {
    uint8  pad0[0x14];
    uint16 attr;           /* +0x14: 0x10 = directory */
    uint16 pad1;
    uint32 length;         /* +0x18: file size */
    wchar  name[256];      /* +0x1C: UTF-16LE long name */
    uint8  short_name[16]; /* +0x21C */
} SFS_FIND_DATA_T;

_Static_assert(sizeof(SFS_FIND_DATA_T) == 0x22Cu, "SFS_FIND_DATA_T must be 0x22C bytes");

/* --- Framebuffer, GUIWIN, Backlight, Lang, SFS Internal & Focus Dispatch (Stock V05 verified) --- */
#define sdk_MMK_DispatchMsgToHandle    ((uint32 (*)(uint32 win, uint32 msg_id, const void *param))0x8835a3a1u)
#define sdk_GUILCD_GetPixelFormat      ((uint32 (*)(const GUI_LCD_DEV_INFO *dev))0x883345e9u)
#define sdk_GUILCD_GetLayerInfo        ((uint32 (*)(const GUI_LCD_DEV_INFO *dev, uint32 *stride, uint32 *w, uint32 *h, void **fb))0x880ad229u)
#define sdk_GUISTR_STYLE_Init          ((void   (*)(GUISTR_STYLE_T *st, uint32 align, uint32 font, uint16 color565))0x8837814du)
#define sdk_GUISTR_LineBreak           ((uint32 (*)(const GUISTR_STYLE_T *st, const wchar *wstr, uint16 len, uint32 state, uint32 max_px, uint16 *out_chars, uint16 *out_px, uint32 word_wrap))0x885eb747u)
#define sdk_MMIDEFAULT_TurnOnBackLight ((void   (*)(void))0x88aa9f8du)
#define sdk_MMI_GetLabelTextByLang     ((uint32 (*)(uint32 label_id, MMI_STRING_T *out))0x885fab85u)
#define sdk_GUIWIN_SetTitleDisplay     ((void   (*)(uint32 win_id, uint32 state))0x885b3621u)
#define sdk_GUIWIN_SetSoftkeyDisplay   ((void   (*)(uint32 win_id, uint32 a, uint32 b))0x885b3653u)
#define sdk_GUIWIN_SetStbState         ((void   (*)(uint32 win_id))0x885b36afu)
#define sdk_SFS_CreateFileInternal     ((uint32 (*)(const wchar *wpath, uint32 mode, uint32 share, uint32 attr))0x88351c13u)
#define sdk_SFS_CreateDirectory        ((uint32 (*)(const wchar *wpath, void *ovl))0x88351dc5u)
#define sdk_SFS_DeleteFileInternal     ((uint32 (*)(const wchar *wpath, void *ovl))0x88351ea7u)
#define sdk_SFS_ReadFileInternal       ((uint32 (*)(uint32 h, void *buf, uint32 to_read, uint32 *read_out, void *ovl))0x8835265fu)
#define sdk_SFS_WriteFileInternal      ((uint32 (*)(uint32 h, const void *buf, uint32 to_write, uint32 *written_out, void *ovl))0x883526b7u)
#define sdk_SFS_SetFilePointerInternal ((uint32 (*)(uint32 h, int64 offset, uint32 origin))0x8835274bu)
#define sdk_SFS_GetFileSizeInternal    ((uint32 (*)(uint32 h, uint32 *size_out))0x88352817u)
#define sdk_SFS_FindFirstFile          ((uint32 (*)(const wchar *pattern, SFS_FIND_DATA_T *fd))0x88352851u)
#define sdk_SFS_FindNextFile           ((uint32 (*)(uint32 h, SFS_FIND_DATA_T *fd))0x88352b51u)
#define sdk_SFS_FindClose              ((uint32 (*)(uint32 h))0x88352b8fu)

/* Simulador host (x86 -m32): redirige cada sdk_X a host_X. Sin efecto en el build ARM. */
#ifdef V2000_HOST_SIM
#include "host_sdk_override.h"
#endif

#endif /* V2000_SDK_H */
