#ifndef NOKIA_UI_H
#define NOKIA_UI_H

#include "v2000_sdk_strict.h"
#include "sms_v2_theme_gen.h"

/* =========================================================================
 * Reusable Nokia Series 30+ (2020-2024) Dark Theme Widget Library (240x320)
 *
 * - Strictly typed against v2000_sdk_strict.h (Color565/Color888/MmiWinId/MmiCtrlHandle)
 * - Zero .data / zero .bss / low stack (<= 512 B) compliant
 * - Preserves the native 18px StatusBar (y = 0..17)
 * ========================================================================= */

/* Fixed Screen Geometry (240x320) */
#define NOKIA_STATUS_H V2000_STATUSBAR_H
#define NOKIA_HDR_Y0   18
#define NOKIA_HDR_H    26
#define NOKIA_BODY_Y0  44
#define NOKIA_BODY_H   248
#define NOKIA_BODY_Y1  291
#define NOKIA_SK_Y0    292
#define NOKIA_SK_H     28
#define NOKIA_ROW_H    42

typedef enum {
    NOKIA_FONT_SMALL  = 0,
    NOKIA_FONT_NORMAL = 1,
    NOKIA_FONT_LARGE  = 2
} NokiaFontScale;

typedef struct {
    uint16 title;
    uint16 body;
    uint16 sub;
    uint16 meta;
} NokiaFontSizes;

typedef struct {
    const wchar *title;
    uint16       title_len;
    const char  *title_ascii;
    const wchar *subtitle;
    uint16       subtitle_len;
    const char  *subtitle_ascii;
    const char  *right_pill;
    Color565     pill_bg;
    Color565     pill_border;
    Color888     pill_text;
    uint8        focused;
    uint8        accent_dot;
    uint8        show_chevron;
    uint8        right_margin;
} NokiaListItem;

/* --- Font & String Utilities --- */
void   nokia_ui_get_default_fonts(uint8 scale_mode, NokiaFontSizes *out);
uint16 nokia_wstr_len(const wchar *s);
uint16 nokia_utf8_to_wstr(const char *utf8, wchar *out, uint16 cap);
uint16 nokia_ascii_to_wstr(const char *s, wchar *out, uint16 cap);
int32  nokia_has_rtl(const wchar *s, uint16 len);
uint16 nokia_wstr_wrap(const wchar *text, uint16 len, uint16 font, int16 max_w,
                       uint16 *line_starts, uint16 *line_lens, uint16 max_lines);

/* --- Primitives & Text --- */
void nokia_draw_rect(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 color);
void nokia_draw_hline(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 x1, int16 y, Color565 color);
void nokia_draw_vline(const GUI_LCD_DEV_INFO *dev, int16 x, int16 y0, int16 y1, Color565 color);
void nokia_draw_frame(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1, Color565 color);
void nokia_draw_round_rect(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                           Color565 fill565, Color565 border565);
void nokia_draw_body_bg(const GUI_LCD_DEV_INFO *dev);

void nokia_draw_text(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                     const wchar *wstr, uint16 len, uint16 font, Color888 color888, uint32 align);
void nokia_draw_text_clipped(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                             int16 cy0, int16 cy1, const wchar *wstr, uint16 len,
                             uint16 font, Color888 color888, uint32 align);
void nokia_draw_ascii(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                      const char *s, uint16 font, Color888 color888, uint32 align);

void nokia_flush_rect(int16 x0, int16 y0, int16 x1, int16 y1);
void nokia_flush_lcd(void);

/* --- Nokia S30+ Widgets --- */
void nokia_draw_header(const GUI_LCD_DEV_INFO *dev, const wchar *title, uint16 len, int16 scroll_px,
                       const char *right_badge, uint8 right_badge_accent, const NokiaFontSizes *fonts);
void nokia_draw_header_ascii(const GUI_LCD_DEV_INFO *dev, const char *title_ascii,
                             const char *right_badge, uint8 right_badge_accent, const NokiaFontSizes *fonts);
void nokia_draw_softkeys(const GUI_LCD_DEV_INFO *dev, const wchar *lsk, const wchar *csk, const wchar *rsk,
                         const NokiaFontSizes *fonts);
void nokia_draw_softkeys_ascii(const GUI_LCD_DEV_INFO *dev, const char *lsk, const char *csk, const char *rsk,
                               const NokiaFontSizes *fonts);
void nokia_draw_scrollbar(const GUI_LCD_DEV_INFO *dev, int16 y0, int16 y1, int32 pos, int32 visible, int32 total);
void nokia_draw_pill(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                     Color565 bg565, Color565 border565, const char *txt, uint16 font, Color888 col888);
void nokia_draw_card(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                     uint8 focused, Color565 fill565, Color565 border565, uint8 show_left_bar);
void nokia_draw_list_item(const GUI_LCD_DEV_INFO *dev, int16 y, int16 row_h,
                          const NokiaListItem *item, const NokiaFontSizes *fonts);
void nokia_draw_dialog_frame(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                             const wchar *title, uint16 title_len, const NokiaFontSizes *fonts);
void nokia_draw_dialog(const GUI_LCD_DEV_INFO *dev, const wchar *title, uint16 title_len,
                       const wchar *body, uint16 body_len,
                       const wchar *lsk, const wchar *csk, const wchar *rsk,
                       const NokiaFontSizes *fonts);
void nokia_draw_progress(const GUI_LCD_DEV_INFO *dev, int16 x0, int16 y0, int16 x1, int16 y1,
                         uint32 value, uint32 max_value, Color565 fill565);

/* --- CTRLTEXTEDIT Safe Lifecycle Wrappers --- */
MmiCtrlHandle nokia_edit_create(MmiWinId win_id, uint32 ctrl_id, int16 x0, int16 y0, int16 x1, int16 y1,
                                uint16 max_len, uint16 font, const wchar *init_text, uint16 init_len);
void          nokia_edit_set_active(MmiCtrlHandle ctrl_handle, uint8 active);
void          nokia_edit_repaint(MmiCtrlHandle ctrl_handle);
void          nokia_edit_clear(MmiCtrlHandle ctrl_handle);
uint16        nokia_edit_get_text(MmiCtrlHandle ctrl_handle, wchar *out_buf, uint16 cap);

#endif /* NOKIA_UI_H */
