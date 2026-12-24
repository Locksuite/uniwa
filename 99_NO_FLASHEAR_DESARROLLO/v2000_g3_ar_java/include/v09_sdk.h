#ifndef V09_SDK_H
#define V09_SDK_H

typedef unsigned char      uint8;
typedef unsigned short     uint16;
typedef unsigned int       uint32;
typedef int                int32;
typedef short              int16;
typedef uint16             wchar;

#define PNULL ((void *)0)
#define TRUE  1u
#define FALSE 0u

/* =========================================================================
 * Screen geometry & StatusBar invariant (y = 0..17 reserved for native bar)
 * ========================================================================= */
#define V09_LCD_W       240
#define V09_LCD_H       320
#define V09_STATUS_H    18
#define V09_HDR_Y0      18
#define V09_HDR_H       26
#define V09_BODY_Y0     44
#define V09_BODY_H      248
#define V09_SK_Y0       292
#define V09_SK_H        28

/* Colors (RGB565 matching Nokia S30+ Dark Theme) */
#define C565_BG         0x10A3u  /* #12161C */
#define C565_HDR        0x0842u  /* #0B0E12 */
#define C565_CARD       0x1905u  /* #1C212A */
#define C565_CARD_FOCUS 0x1A6Bu  /* #1D2B3D tint */
#define C565_BORDER     0x31E7u  /* #313844 */
#define C565_ACCENT     0x03BEu  /* #0075F6 Nokia Blue */
#define C565_WHITE      0xFFFFu
#define C565_MUTED      0x9D16u
#define C565_ERR        0xE1C6u  /* #E03830 */
#define C565_OK         0x2DF6u  /* #2CBE5C */

/* Text alignment (V09 v09_draw_text) */
#define V09_ALIGN_LEFT   0x1Du
#define V09_ALIGN_CENTER 0x21u

/* =========================================================================
 * Messages & Keypad codes (binary verified on G3_AR / V09)
 * ========================================================================= */
#define MSG_OPEN_WINDOW      0xF021u
#define MSG_CLOSE_WINDOW     0xF022u
#define MSG_GET_FOCUS        0xF024u
#define MSG_FULL_PAINT       0xF025u

#define MSG_NOTIFY_OK        0xE001u
#define MSG_NOTIFY_CANCEL    0xE002u
#define MSG_NOTIFY_MIDSK     0xE004u

#define KEY_UP               0x01u
#define KEY_DOWN             0x02u
#define KEY_LEFT             0x03u
#define KEY_RIGHT            0x04u
#define KEY_1                0x08u
#define KEY_9                0x10u
#define KEY_STAR             0x11u
#define KEY_0                0x12u
#define KEY_HASH             0x13u
#define KEY_OK               0x16u
#define KEY_CANCEL           0x17u
#define KEY_RED              0x18u
#define KEY_WEB              0x1Bu

#define MSG_KEYDOWN_BASE     0xFA00u
#define MSG_KEYLONG_BASE     0xFC00u
#define MSG_KEYREPEAT_BASE   0xFE00u

#define MSG_KEYDOWN_UP       (MSG_KEYDOWN_BASE | KEY_UP)
#define MSG_KEYDOWN_DOWN     (MSG_KEYDOWN_BASE | KEY_DOWN)
#define MSG_KEYDOWN_LEFT     (MSG_KEYDOWN_BASE | KEY_LEFT)
#define MSG_KEYDOWN_RIGHT    (MSG_KEYDOWN_BASE | KEY_RIGHT)
#define MSG_KEYDOWN_1        (MSG_KEYDOWN_BASE | KEY_1)
#define MSG_KEYDOWN_9        (MSG_KEYDOWN_BASE | KEY_9)
#define MSG_KEYDOWN_STAR     (MSG_KEYDOWN_BASE | KEY_STAR)
#define MSG_KEYDOWN_0        (MSG_KEYDOWN_BASE | KEY_0)
#define MSG_KEYDOWN_HASH     (MSG_KEYDOWN_BASE | KEY_HASH)
#define MSG_KEYDOWN_OK       (MSG_KEYDOWN_BASE | KEY_OK)
#define MSG_KEYDOWN_CANCEL   (MSG_KEYDOWN_BASE | KEY_CANCEL)
#define MSG_KEYDOWN_RED      (MSG_KEYDOWN_BASE | KEY_RED)
#define MSG_KEYDOWN_WEB      (MSG_KEYDOWN_BASE | KEY_WEB)

#define MSG_KEYREPEAT_UP     (MSG_KEYREPEAT_BASE | KEY_UP)
#define MSG_KEYREPEAT_DOWN   (MSG_KEYREPEAT_BASE | KEY_DOWN)
#define MSG_KEYREPEAT_CANCEL (MSG_KEYREPEAT_BASE | KEY_CANCEL)
#define MSG_KEYLONG_CANCEL   (MSG_KEYLONG_BASE | KEY_CANCEL)

/* =========================================================================
 * Settings, Window IDs, BSS Slots & UserNV IDs (verified free on V09/G3/ALT)
 * ========================================================================= */
#define WIN_ID_SETTINGS_MAIN 0x00180001u
#define CTRL_ID_SETTINGS_LST 0x0018002Cu

/* Module 0x3E is < 0x40, unused by V09/G3/ALT, and NULL in g_win_id_name_table (0x817DABA4) */
#define WIN_JARLOCK_SETTINGS 0x003E0200u
#define WIN_JARLOCK_PIN      0x003E0201u

/* Verified zero-ref BSS slots: g_nv_table[0x3C..0x3D] (0x817DADE0..0x817DADE7).
 * Zero refs in V09, G3, ALT, and Kernel; modules 0x3C/0x3D never register NV items.
 * (Old 0x81912880 overlapped live 7x0x26C G3/V09 array at 0x81912714..0x81913808!) */
#define JARLOCK_RT_PTR_ADDR  0x817DADE0u
#define JARLOCK_RT_CHK_ADDR  0x817DADE4u
#define JARLOCK_RT_CHK_XOR   0xA55A1234u

/* Dedicated UserNV ID (UserNV accepts 0xC350..0xFFFF; G3 uses 0xC448..0xC5BC) */
#define JARLOCK_NV_ID        0xC5C0u

/* SMS 1500 storage layout (Kernel MN_NEW_SMS_IN_NV_MAX_NUM == 0x5DC == 1500)
 * - rec_id   0.. 199 -> UserNV 0xC380..0xC447 (preserves existing 200 SMS)
 * - rec_id 200..1499 -> UserNV 0xD000..0xD513 (zero collision with G3/Contacts) */
#define SMS1500_MAX_ME_SMS   1500u
#define SMS1500_STOCK_COUNT  200u
#define SMS1500_NV_BASE_LO   0xC380u
#define SMS1500_NV_BASE_HI   0xD000u
#define SMS1500_ITEM_SIZE    0xE8u   /* 232 B sizeof(MN_SMS_NV_ITEM_T) */
#define SMS1500_NV8_ID       0x00070008u
#define SMS1500_NV8_BYTES    200u    /* 1600 packed lock bits */
#define SMS1500_NV17_RAM     0x81ACD98Cu
#define SMS1500_NV17_BYTES   800u    /* 1500 packed 4-bit nibbles (750 B) + magic */
#define SMS1500_NV17_MAGIC   0x564E3531u /* '15NV' at offset 796..799 */

/* SFS modes (verified against V09 0x88EC4D48 & G3 0x88E51774) */
#define SFS_MODE_READ_EXIST  0x31u

/* =========================================================================
 * Verified Stock / G3_AR / ALT / Kernel Veneer Function Pointers
 * ========================================================================= */
typedef struct {
    uint32 stride;
    uint32 w;
    uint32 h;
    uint32 not9;
    void  *fb;
    uint32 use_dkm;
} v09_lcd_t;

typedef uint32 (*fn_MMI_WinProc)(uint32 win_id, uint32 msg_id, uint32 param);

/* ARM32 Kernel veneers (even addresses -> BLX switches Thumb->ARM cleanly) */
#define v09_EFS_NvitemRead        ((uint32 (*)(uint16 nv_id, uint16 len, void *buf))0x880A1ABCu)
#define v09_EFS_NvitemWrite       ((uint32 (*)(uint16 nv_id, uint16 len, const void *buf, uint32 sync))0x880A1AC4u)
#define v09_EFS_NvitemDeleteRange ((uint32 (*)(uint16 start_id, uint16 end_id))0x883566B8u)
#define v09_SCI_ALLOC_APP         ((void *(*)(uint32 sz, const char *file, uint32 line))0x880A1D3Cu)
#define v09_SCI_FREE              ((void (*)(void *ptr, const char *file, uint32 line))0x880A1D4Cu)

/* Thumb Stock / V09 / G3 APIs (bit 0 = 1) */
#define v09_MMINV_Read            ((uint32 (*)(uint32 item_id, void *buf))0x88B50D99u)
#define v09_MMINV_Write           ((void (*)(uint32 item_id, const void *buf))0x88B50E7Du)
#define v09_MMISMS_NV17_Write     ((void (*)(const void *buf))0x882DB63Du)

#define v09_SFS_CreateFile        ((uint32 (*)(const wchar *path, uint32 mode, uint32 a3, uint32 a4))0x885D4403u)
#define v09_SFS_CloseFile         ((uint32 (*)(uint32 handle))0x885D4E1Du)
#define v09_SFS_ReadFile          ((uint32 (*)(uint32 handle, void *buf, uint32 to_read, uint32 *bytes_read, uint32 ov))0x885D4E4Fu)
#define v09_SFS_GetFileSize       ((uint32 (*)(uint32 handle, uint32 *out_size))0x885D5007u)

#define v09_MMK_CreateWin         ((uint32 (*)(const uint32 *win_tab, uint32 add_data))0x88364011u)
#define v09_MMK_CloseWin          ((uint32 (*)(uint32 win_id))0x8836674Fu)
#define v09_MMK_IsOpenWin         ((uint32 (*)(uint32 win_id))0x88364C9Bu)

#define v09_GUILIST_GetCurItemIndex ((uint16 (*)(uint32 ctrl_id))0x8835F905u)
#define v09_GUILIST_GetTotalItemNum ((uint16 (*)(uint32 ctrl_id))0x8835FA35u)

/* is_replace=0 -> GUILIST_AppendItem (0x885F1249); is_replace=1 -> GUILIST_ReplaceItem (0x885F129D) */
#define v09_settings_append_utf16 ((void (*)(uint32 ctrl_id, uint32 idx, uint32 is_replace, const wchar *label, const wchar *val))0x88FD4AC1u)

#define v09_lcd_init              ((uint32 (*)(v09_lcd_t *ctx))0x88EF66C9u)
#define v09_fill_rect             ((void (*)(v09_lcd_t *ctx, int32 x, int32 y, int32 w, int32 h, uint32 c565))0x88EF6735u)
#define v09_draw_text             ((void (*)(v09_lcd_t *ctx, const wchar *wstr, uint32 wlen, int32 x, int32 y, int32 w, int32 h, uint32 font, uint32 align, uint32 c565))0x88EF6ACDu)
#define v09_invalidate_below_sb   ((void (*)(void))0x88EF6C05u)

/* Hooked original entrypoints */
#define orig_Settings_MainWinProc ((fn_MMI_WinProc)0x88EF6581u)
#define orig_JVM_GetAppWPath      ((void (*)(uint32 slot_idx, wchar *out_wpath))0x88EC5499u)
#define orig_JVM_LaunchSlot       ((void (*)(uint32 slot_idx, uint32 param))0x88ECBC29u)
#define ORIG_JVM_GET_APP_WPATH_ADDR 0x88EC5499u
#define ORIG_JVM_LAUNCH_SLOT_ADDR   0x88ECBC29u

static inline uint32 v09_get_sb(void) {
    uint32 val;
    __asm__ volatile ("mov %0, r9" : "=r"(val));
    return val;
}

/* Safely invoke a JVM2 RWPI function with its saved r9 (sb), preserving caller's r9. */
static inline void v09_call2_with_sb(uint32 target_sb, uint32 fn_addr, uint32 a0, uint32 a1) {
    register uint32 r0_reg __asm__("r0") = a0;
    register uint32 r1_reg __asm__("r1") = a1;
    register uint32 r2_reg __asm__("r2") = target_sb;
    register uint32 r3_reg __asm__("r3") = fn_addr;
    __asm__ volatile (
        "push {r4, lr}\n\t"
        "mov  r4, r9\n\t"
        "mov  r9, r2\n\t"
        "blx  r3\n\t"
        "mov  r9, r4\n\t"
        "pop  {r4, lr}\n\t"
        : "+r"(r0_reg), "+r"(r1_reg), "+r"(r2_reg), "+r"(r3_reg)
        :
        : "r12", "cc", "memory"
    );
}

#endif
