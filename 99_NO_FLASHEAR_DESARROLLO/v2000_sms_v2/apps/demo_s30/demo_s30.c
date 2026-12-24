#include "demo_s30.h"

/* =========================================================================
 * Nokia UI Demo — Reusable Nokia S30+ App Skeleton
 * - Zero .data / zero .bss: state allocated dynamically on open & freed on close
 * - Stack frame <= 512 B (text buffer lives on heap struct)
 * - Uses nokia_ui.h widgets & strict v2000_sdk_strict.h handles
 * ========================================================================= */

#define DEMO_S30_STATE_MAGIC 0x4FBDC4B6u

typedef struct {
    uint32        magic;
    uint8         sel;
    uint8         option_on;
    uint8         progress;
    uint8         dialog_open;
    MmiCtrlHandle edit_h;
    uint16        edit_len;
    wchar         edit_buf[164];
    wchar         dlg_title[32];
    wchar         dlg_body[128];
} DemoS30State;

static void demo_s30_sync_edit(DemoS30State *st) {
    if (!st || !mmi_ctrl_is_valid(st->edit_h)) return;
    st->edit_len = nokia_edit_get_text(st->edit_h, st->edit_buf, 164u);
}

static void demo_s30_open_info_dialog(DemoS30State *st, const char *title_ascii, const char *body_ascii) {
    if (!st) return;
    nokia_ascii_to_wstr(title_ascii, st->dlg_title, 32u);
    nokia_ascii_to_wstr(body_ascii, st->dlg_body, 128u);
    st->dialog_open = 1u;
    if (mmi_ctrl_is_valid(st->edit_h)) {
        nokia_edit_set_active(st->edit_h, 0u);
    }
}

static void demo_s30_close_dialog(DemoS30State *st) {
    if (!st) return;
    st->dialog_open = 0u;
    if (mmi_ctrl_is_valid(st->edit_h)) {
        nokia_edit_set_active(st->edit_h, (st->sel == 3u) ? 1u : 0u);
    }
}

static void demo_s30_draw(uint32 win_id, DemoS30State *st) {
    (void)win_id;
    if (!st) return;

    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    NokiaFontSizes f;
    nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &f);

    char badge[16];
    sdk_sprintf(badge, "%u%%", (unsigned)st->progress);
    nokia_draw_header_ascii(&dev, "Nokia UI Demo", badge, st->option_on ? 1u : 0u, &f);
    nokia_draw_body_bg(&dev);

    /* 1. Progress Card (sel == 0) */
    nokia_draw_card(&dev, 6, 48, 233, 102, (st->sel == 0u) ? 1u : 0u,
                    COLOR565_RAW(0u), COLOR565_RAW(0u), 1u);
    nokia_draw_ascii(&dev, 14, 54, 160, 72, "Progreso", f.body,
                     (st->sel == 0u) ? S30_WHITE_888 : S30_OFFWHITE_888, ALIGN_LEFT);
    nokia_draw_pill(&dev, 174, 53, 226, 70,
                    (st->sel == 0u) ? S30_NOKIA_BLUE_565 : S30_PILL_BG_565,
                    (st->sel == 0u) ? S30_ACCENT_565 : S30_SEP_565,
                    badge, f.meta, S30_WHITE_888);
    nokia_draw_progress(&dev, 14, 78, 226, 92, st->progress, 100u, S30_NOKIA_BLUE_565);

    /* 2. List Item with Pill (sel == 1) */
    NokiaListItem item;
    sdk_SCI_MEMCLR(&item, sizeof(item));
    item.title_ascii  = "Modo";
    item.focused      = (st->sel == 1u) ? 1u : 0u;
    item.accent_dot   = st->option_on ? 1u : 0u;
    item.right_pill   = st->option_on ? "Activo" : "Normal";
    item.pill_bg      = st->option_on ? S30_NOKIA_BLUE_565 : S30_PILL_BG_565;
    item.pill_border  = st->option_on ? S30_ACCENT_565 : S30_SEP_565;
    item.pill_text    = S30_WHITE_888;
    nokia_draw_list_item(&dev, 106, 34, &item, &f);

    /* 3. List Item with Chevron (sel == 2) */
    sdk_SCI_MEMCLR(&item, sizeof(item));
    item.title_ascii  = "Resumen";
    item.focused      = (st->sel == 2u) ? 1u : 0u;
    item.show_chevron = 1u;
    nokia_draw_list_item(&dev, 140, 34, &item, &f);

    /* 4. Native CTRLTEXTEDIT Box (sel == 3) */
    char cnt_buf[16];
    sdk_sprintf(cnt_buf, "%u/160", (unsigned)st->edit_len);
    nokia_draw_ascii(&dev, 10, 178, 130, 194, "Nota rapida:", f.meta,
                     (st->sel == 3u) ? S30_ACCENT_888 : S30_SEC_888, ALIGN_LEFT);
    nokia_draw_ascii(&dev, 140, 178, 231, 194, cnt_buf, f.meta, S30_SEC_888, ALIGN_RIGHT);

    nokia_draw_card(&dev, 8, 196, 231, 286, (st->sel == 3u) ? 1u : 0u,
                    S30_CARD_565, (st->sel == 3u) ? S30_ACCENT_565 : S30_SEP_565, 1u);
    if (!st->dialog_open) {
        if (st->edit_len == 0u) {
            nokia_draw_ascii(&dev, 14, 206, 224, 226, "Escribir nota...", f.sub, S30_SEC_888, ALIGN_LEFT);
        } else if (st->sel != 3u) {
            nokia_draw_text_clipped(&dev, 12, 202, 227, 280, 198, 284,
                                    st->edit_buf, st->edit_len, f.body, S30_WHITE_888, ALIGN_LEFT);
        } else if (mmi_ctrl_is_valid(st->edit_h)) {
            nokia_edit_repaint(st->edit_h);
        }
    }

    if (st->dialog_open) {
        static const wchar w_ok[] = { 'A','c','e','p','t','a','r',0 };
        nokia_draw_dialog(&dev, st->dlg_title, nokia_wstr_len(st->dlg_title),
                          st->dlg_body, nokia_wstr_len(st->dlg_body),
                          PNULL, w_ok, PNULL, &f);
    } else {
        const char *csk = "Abrir";
        if (st->sel == 0u)      csk = "+10%";
        else if (st->sel == 1u) csk = "Cambiar";
        else if (st->sel == 3u) csk = "Guardar";
        nokia_draw_softkeys_ascii(&dev, "Info", csk, "Salir", &f);
    }
    nokia_flush_lcd();
}

static uint32 demo_s30_win_proc(uint32 win_id, uint32 msg_id, const void *param) {
    (void)param;
    DemoS30State *st = (DemoS30State *)msdk_mmk_get_win_add_data_ptr(MMI_WIN_ID(win_id));
    if (!st || st->magic != DEMO_S30_STATE_MAGIC) return 0u;

    switch (msg_id) {
        case MSG_OPEN_WINDOW: {
            NokiaFontSizes f;
            nokia_ui_get_default_fonts(NOKIA_FONT_NORMAL, &f);
            st->edit_h = nokia_edit_create(MMI_WIN_ID(win_id), CTRL_DEMO_S30_EDIT,
                                           12, 202, 227, 280, 160u, f.body, PNULL, 0u);
            if (mmi_ctrl_is_valid(st->edit_h)) {
                nokia_edit_set_active(st->edit_h, (st->sel == 3u) ? 1u : 0u);
            }
            demo_s30_draw(win_id, st);
            return 1u;
        }

        case MSG_FULL_PAINT:
        case MSG_GET_FOCUS:
            demo_s30_sync_edit(st);
            demo_s30_draw(win_id, st);
            return 1u;

        case MSG_EDIT_UPDATE:
        case MSG_EDIT_IMSYNC:
            demo_s30_sync_edit(st);
            demo_s30_draw(win_id, st);
            return 1u;

        case MSG_CLOSE_WINDOW:
            st->edit_h = MMI_CTRL_HANDLE_NULL;
            st->magic = 0u;
            msdk_mmk_set_win_add_data(MMI_WIN_ID(win_id), 0u);
            sdk_SCI_FREE(st, __FILE__, __LINE__);
            return 1u;

        case MSG_KEYDOWN_UP:
        case MSG_KEYREPEAT_UP:
            if (st->dialog_open) return 1u;
            st->sel = (st->sel == 0u) ? 3u : (uint8)(st->sel - 1u);
            nokia_edit_set_active(st->edit_h, (st->sel == 3u) ? 1u : 0u);
            demo_s30_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_DOWN:
        case MSG_KEYREPEAT_DOWN:
            if (st->dialog_open) return 1u;
            st->sel = (uint8)((st->sel + 1u) % 4u);
            nokia_edit_set_active(st->edit_h, (st->sel == 3u) ? 1u : 0u);
            demo_s30_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_LEFT:
            if (st->dialog_open) return 1u;
            if (st->sel == 0u) {
                st->progress = (st->progress >= 10u) ? (uint8)(st->progress - 10u) : 0u;
                demo_s30_draw(win_id, st);
            } else if (st->sel == 1u) {
                st->option_on ^= 1u;
                demo_s30_draw(win_id, st);
            }
            return 1u;

        case MSG_KEYDOWN_RIGHT:
            if (st->dialog_open) return 1u;
            if (st->sel == 0u) {
                st->progress = (st->progress <= 90u) ? (uint8)(st->progress + 10u) : 100u;
                demo_s30_draw(win_id, st);
            } else if (st->sel == 1u) {
                st->option_on ^= 1u;
                demo_s30_draw(win_id, st);
            }
            return 1u;

        case MSG_KEYDOWN_OK:
        case MSG_NOTIFY_OK:
        case MSG_NOTIFY_OK_ALT:
            if (st->dialog_open) {
                demo_s30_close_dialog(st);
            } else {
                char msg[96];
                demo_s30_sync_edit(st);
                sdk_sprintf(msg, "Progreso: %u%% | Modo: %s | Nota: %u chars",
                            (unsigned)st->progress, st->option_on ? "Activo" : "Normal",
                            (unsigned)st->edit_len);
                demo_s30_open_info_dialog(st, "Nokia UI Demo", msg);
            }
            demo_s30_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_WEB:
        case MSG_NOTIFY_MIDSK:
            if (st->dialog_open) {
                demo_s30_close_dialog(st);
            } else if (st->sel == 0u) {
                st->progress = (st->progress >= 100u) ? 0u : (uint8)(st->progress + 10u);
            } else if (st->sel == 1u) {
                st->option_on ^= 1u;
            } else if (st->sel == 2u) {
                char msg[96];
                demo_s30_sync_edit(st);
                sdk_sprintf(msg, "WIN 0x%08X | Progreso %u%% | %s",
                            (unsigned)WIN_DEMO_S30_MAIN, (unsigned)st->progress,
                            st->option_on ? "Activo" : "Normal");
                demo_s30_open_info_dialog(st, "Resumen", msg);
            } else {
                char msg[64];
                demo_s30_sync_edit(st);
                sdk_sprintf(msg, "Nota lista (%u caracteres).", (unsigned)st->edit_len);
                demo_s30_open_info_dialog(st, "Guardado", msg);
            }
            demo_s30_draw(win_id, st);
            return 1u;

        case MSG_KEYDOWN_CANCEL:
        case MSG_NOTIFY_CANCEL:
            if (st->dialog_open) {
                demo_s30_close_dialog(st);
                demo_s30_draw(win_id, st);
                return 1u;
            }
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;

        case MSG_KEYDOWN_RED:
            msdk_mmk_close_win(MMI_WIN_ID(win_id));
            return 1u;

        default:
            break;
    }
    return 0u;
}

void demo_s30_open(void) {
    if (msdk_mmk_is_open_win(WIN_ID_DEMO_S30_MAIN)) {
        msdk_mmk_close_win(WIN_ID_DEMO_S30_MAIN);
    }

    DemoS30State *st = (DemoS30State *)sdk_SCI_ALLOCA(sizeof(DemoS30State), __FILE__, __LINE__);
    if (!st) return;
    sdk_SCI_MEMCLR(st, sizeof(DemoS30State));
    st->magic    = DEMO_S30_STATE_MAGIC;
    st->progress = 40u;

    static const uint32 win_tab[] = {
        WIN_TAG_FUNC, (uint32)demo_s30_win_proc,
        WIN_TAG_ID,   WIN_DEMO_S30_MAIN,
        WIN_TAG_END
    };
    MmiWinId wid = msdk_mmk_create_win(win_tab, (uint32)st);
    if (wid.raw == 0u) {
        st->magic = 0u;
        sdk_SCI_FREE(st, __FILE__, __LINE__);
    }
}

uint8 demo_s30_is_open(void) {
    return msdk_mmk_is_open_win(WIN_ID_DEMO_S30_MAIN);
}
