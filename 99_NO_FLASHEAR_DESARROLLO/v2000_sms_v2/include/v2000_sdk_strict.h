#ifndef V2000_SDK_STRICT_H
#define V2000_SDK_STRICT_H

#include "v2000_sdk.h"

/* =========================================================================
 * Strict Compile-Time Typed Mini-SDK for UNIWA V2000 (MOCOR 20A)
 *
 * Wraps raw handles, IGUICTRL_T* pointers, window IDs, and RGB565/RGB888
 * colors in distinct single-field structs so mixing them fails under
 * arm-none-eabi-gcc -Wall -Wextra -Werror with zero .data/.bss/stack cost.
 * ========================================================================= */

typedef struct { uint32 raw; } MmiWinId;
typedef struct { uint32 raw; } MmiCtrlHandle;
typedef struct { void  *raw; } IguiCtrlPtr;
typedef struct { uint16 raw; } Color565;
typedef struct { uint32 raw; } Color888;

_Static_assert(sizeof(MmiWinId) == 4u, "MmiWinId must be 4 bytes");
_Static_assert(sizeof(MmiCtrlHandle) == 4u, "MmiCtrlHandle must be 4 bytes");
_Static_assert(sizeof(IguiCtrlPtr) == 4u, "IguiCtrlPtr must be 4 bytes");
_Static_assert(sizeof(Color565) == 2u, "Color565 must be 2 bytes");
_Static_assert(sizeof(Color888) == 4u, "Color888 must be 4 bytes");

#define MMI_WIN_ID(v)         ((MmiWinId){ (uint32)(v) })
#define MMI_CTRL_HANDLE(v)    ((MmiCtrlHandle){ (uint32)(v) })
#define MMI_CTRL_HANDLE_NULL  ((MmiCtrlHandle){ 0u })
#define IGUI_CTRL_PTR(p)      ((IguiCtrlPtr){ (void *)(p) })
#define COLOR565_RAW(v)       ((Color565){ (uint16)(v) })
#define COLOR565_RGB(r, g, b) ((Color565){ RGB565((r), (g), (b)) })
#define COLOR888_RAW(v)       ((Color888){ (uint32)(v) })
#define COLOR888_RGB(r, g, b) ((Color888){ RGB888((r), (g), (b)) })

#define V2000_STATUSBAR_H     18

static inline Color565 color888_to_565(Color888 c) {
    return COLOR565_RAW(RGB888_TO_565(c.raw));
}

static inline uint8 mmi_ctrl_is_valid(MmiCtrlHandle h) {
    return (h.raw != 0u) ? 1u : 0u;
}

static inline uint8 igui_ctrl_is_valid(IguiCtrlPtr p) {
    return (p.raw != PNULL) ? 1u : 0u;
}

static inline uint8 mmi_win_is_safe_id(MmiWinId w) {
    return (((w.raw >> 16) & 0xFFFFu) == 0x003Eu) ? 1u : 0u;
}

/* --- Control & Handle Lifecycle (prevents IGUICTRL_T* vs MMI_HANDLE_T bugs) --- */
static inline IguiCtrlPtr msdk_mmk_create_control(const MMI_CONTROL_CREATE_T *cr) {
    return IGUI_CTRL_PTR(sdk_MMK_CreateControl(cr));
}

static inline MmiCtrlHandle msdk_iguictrl_get_handle(IguiCtrlPtr ctrl_ptr) {
    if (!ctrl_ptr.raw) return MMI_CTRL_HANDLE_NULL;
    return MMI_CTRL_HANDLE(sdk_IGUICTRL_GetCtrlHandle(ctrl_ptr.raw));
}

static inline MmiCtrlHandle msdk_mmk_get_ctrl_handle(MmiWinId win_id, uint32 ctrl_id) {
    return MMI_CTRL_HANDLE(sdk_MMK_GetCtrlHandle(win_id.raw, ctrl_id));
}

static inline IguiCtrlPtr msdk_mmk_get_ctrl_ptr(MmiCtrlHandle ctrl_handle) {
    return IGUI_CTRL_PTR(sdk_MMK_GetCtrlPtr(ctrl_handle.raw));
}

static inline uint8 msdk_mmk_set_active_ctrl(MmiCtrlHandle ctrl_handle, uint8 is_paint) {
    return sdk_MMK_SetActiveCtrl(ctrl_handle.raw, is_paint);
}

static inline void msdk_mmk_set_ctrl_disable_active(MmiCtrlHandle ctrl_handle, uint32 is_disable) {
    sdk_MMK_SetCtrlDisableActive(ctrl_handle.raw, is_disable);
}

static inline void msdk_guiapictrl_set_rect(MmiCtrlHandle ctrl_handle, const GUI_RECT_T *rect) {
    sdk_GUIAPICTRL_SetRect(ctrl_handle.raw, rect);
}

static inline uint8 msdk_guiapictrl_set_both_rect(MmiCtrlHandle ctrl_handle, const GUI_BOTH_RECT_T *br) {
    return sdk_GUIAPICTRL_SetBothRect(ctrl_handle.raw, br);
}

/* --- Editbox (CTRLTEXTEDIT) --- */
static inline void msdk_edit_get_string(MmiCtrlHandle ctrl_handle, MMI_STRING_T *out) {
    sdk_EDIT_GetString(ctrl_handle.raw, out);
}

static inline void msdk_edit_set_string(MmiCtrlHandle ctrl_handle, const wchar *wstr, uint16 len) {
    sdk_EDIT_SetString(ctrl_handle.raw, wstr, len);
}

static inline uint32 msdk_edit_clear_all_str(MmiCtrlHandle ctrl_handle) {
    return sdk_EDIT_ClearAllStr(ctrl_handle.raw);
}

static inline void msdk_edit_set_font(MmiCtrlHandle ctrl_handle, uint32 font_px, Color565 color565) {
    uint32 f = font_px;
    uint16 c = color565.raw;
    sdk_EDIT_SetFont(ctrl_handle.raw, &f, &c);
}

static inline void msdk_edit_set_dividing_line(MmiCtrlHandle ctrl_handle, uint16 width, Color565 color565) {
    sdk_EDIT_SetDividingLine(ctrl_handle.raw, width, color565.raw);
}

static inline void msdk_edit_set_handle_red_key(uint32 flag, MmiCtrlHandle ctrl_handle) {
    sdk_EDIT_SetHandleRedKey(flag, ctrl_handle.raw);
}

static inline void msdk_edit_set_style(MmiCtrlHandle ctrl_handle, uint32 style) {
    sdk_EDIT_SetStyle(ctrl_handle.raw, style);
}

static inline uint32 msdk_edit_set_disp_im_icon(MmiCtrlHandle ctrl_handle, uint32 is_disp) {
    return sdk_EDIT_SetDispImIcon(ctrl_handle.raw, is_disp);
}

/* --- Windows & Messaging --- */
static inline MmiWinId msdk_mmk_create_win(const uint32 *win_tab, uint32 add_data) {
    return MMI_WIN_ID(sdk_MMK_CreateWin(win_tab, add_data));
}

static inline uint8 msdk_mmk_close_win(MmiWinId win_id) {
    return sdk_MMK_CloseWin(win_id.raw);
}

static inline uint8 msdk_mmk_is_open_win(MmiWinId win_id) {
    return sdk_MMK_IsOpenWin(win_id.raw);
}

static inline MmiWinId msdk_mmk_get_focus_win(void) {
    return MMI_WIN_ID(sdk_MMK_GetFocusWin());
}

static inline uint8 msdk_mmk_is_focus_win(MmiWinId win_id) {
    return sdk_MMK_IsFocusWin(win_id.raw);
}

static inline uint8 msdk_mmk_send_win_msg(MmiWinId win_id, uint32 msg_id, const void *param) {
    return sdk_MMK_SendMsg(win_id.raw, msg_id, param);
}

static inline uint8 msdk_mmk_post_win_msg(MmiWinId win_id, uint32 msg_id, const void *param, uint32 sz) {
    return sdk_MMK_PostMsg(win_id.raw, msg_id, param, sz);
}

static inline uint8 msdk_mmk_send_ctrl_msg(MmiCtrlHandle ctrl_handle, uint32 msg_id, const void *param) {
    return sdk_MMK_SendMsg(ctrl_handle.raw, msg_id, param);
}

static inline uint8 msdk_mmk_start_win_timer(MmiWinId win_id, uint32 ms, uint32 is_period, const char *file, uint32 line) {
    return sdk_MMK_StartWinTimer(win_id.raw, ms, is_period, file, line);
}

static inline void msdk_mmk_stop_timer(uint8 timer_id) {
    sdk_MMK_StopTimer(timer_id);
}

static inline uint32 msdk_mmk_get_win_add_data(MmiWinId win_id) {
    return sdk_MMK_GetWinAddData(win_id.raw);
}

static inline void *msdk_mmk_get_win_add_data_ptr(MmiWinId win_id) {
    return sdk_MMK_GetWinAddDataPtr(win_id.raw);
}

static inline void msdk_mmk_set_win_add_data(MmiWinId win_id, uint32 data) {
    sdk_MMK_SetWinAddData(win_id.raw, data);
}

/* --- Graphics & LCD (protects native 18px StatusBar y=0..17) --- */
static inline void msdk_gui_fill_rect(const GUI_LCD_DEV_INFO *dev, GUI_RECT_T r, Color565 color565) {
    if (r.top < V2000_STATUSBAR_H) r.top = V2000_STATUSBAR_H;
    if (r.right < r.left || r.bottom < r.top) return;
    sdk_GUI_FillRect(dev, r, color565.raw);
}

static inline void msdk_guistr_set_style_color(GUISTR_STYLE_T *st, Color565 color565) {
    if (st) st->font_color = color565.raw;
}

static inline void msdk_guistr_draw_text_in_rect(const GUI_LCD_DEV_INFO *dev, const GUI_RECT_T *disp_r,
                                                 const GUI_RECT_T *clip_r, const MMI_STRING_T *str,
                                                 const GUISTR_STYLE_T *st, uint32 state, int32 dir) {
    sdk_GUISTR_DrawTextInRect(dev, disp_r, clip_r, str, st, state, dir);
}

static inline void msdk_store_update_rect(const GUI_LCD_DEV_INFO *dev, GUI_RECT_T rect) {
    if (rect.top < V2000_STATUSBAR_H) rect.top = V2000_STATUSBAR_H;
    if (rect.right < rect.left || rect.bottom < rect.top) return;
    sdk_StoreUpdateRect(dev, rect);
}

#endif /* V2000_SDK_STRICT_H */
