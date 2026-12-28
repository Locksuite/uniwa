#include "v2000_screenshot.h"

/* =========================================================================
 * Global Screenshot Capture to microSD (E:\Screenshots\shot_NNNN.bmp)
 * Fallback to phone storage (D:\Screenshots\shot_NNNN.bmp).
 * Triggered anywhere via long-press Green key (MSG_KEYLONG_GREEN = 0xFC05).
 * Zero .data / zero .bss / zero unaligned accesses / heap row buffer.
 * ========================================================================= */

#define SS_MODE_WRITE_CREATE 0x22u
#define SS_ATTR_DIR          0x10u
#define SS_BMP_HDR_SZ        54u
#define SS_ROW_BYTES         (LCD_W * 3u)
#define SS_IMG_BYTES         (SS_ROW_BYTES * LCD_H)
#define SS_FILE_BYTES        (SS_BMP_HDR_SZ + SS_IMG_BYTES)

static void ss_put_u16_le(uint8 *p, uint16 v) {
    p[0] = (uint8)(v & 0xFFu);
    p[1] = (uint8)((v >> 8) & 0xFFu);
}

static void ss_put_u32_le(uint8 *p, uint32 v) {
    p[0] = (uint8)(v & 0xFFu);
    p[1] = (uint8)((v >> 8) & 0xFFu);
    p[2] = (uint8)((v >> 16) & 0xFFu);
    p[3] = (uint8)((v >> 24) & 0xFFu);
}

static void ss_build_wstr(wchar *out, const char *ascii) {
    uint32 i = 0u;
    while (ascii[i]) {
        out[i] = (wchar)(uint8)ascii[i];
        i++;
    }
    out[i] = 0u;
}

static void ss_make_dir_path(wchar *out, char drive) {
    ss_build_wstr(out, "?:\\Screenshots");
    out[0] = (wchar)(uint8)drive;
}

static void ss_make_pattern(wchar *out, char drive) {
    ss_build_wstr(out, "?:\\Screenshots\\shot_*.bmp");
    out[0] = (wchar)(uint8)drive;
}

static void ss_make_file_path(wchar *out, char drive, uint32 idx) {
    ss_build_wstr(out, "?:\\Screenshots\\shot_0000.bmp");
    out[0] = (wchar)(uint8)drive;
    out[20] = (wchar)('0' + ((idx / 1000u) % 10u));
    out[21] = (wchar)('0' + ((idx / 100u) % 10u));
    out[22] = (wchar)('0' + ((idx / 10u) % 10u));
    out[23] = (wchar)('0' + (idx % 10u));
}

static uint32 ss_parse_shot_idx(const wchar *name) {
    if (!name) return 0u;
    const char *pfx = "shot_";
    for (uint32 i = 0u; i < 5u; i++) {
        uint16 c = name[i];
        if (c >= 'A' && c <= 'Z') c = (uint16)(c + 32u);
        if (c != (uint16)(uint8)pfx[i]) return 0u;
    }
    uint32 val = 0u;
    for (uint32 i = 5u; i < 9u; i++) {
        uint16 c = name[i];
        if (c < '0' || c > '9') return 0u;
        val = val * 10u + (uint32)(c - '0');
    }
    const char *sfx = ".bmp";
    for (uint32 i = 0u; i < 4u; i++) {
        uint16 c = name[9u + i];
        if (c >= 'A' && c <= 'Z') c = (uint16)(c + 32u);
        if (c != (uint16)(uint8)sfx[i]) return 0u;
    }
    if (name[13] != 0u) return 0u;
    return val;
}

static uint32 ss_next_index(char drive, wchar *wpath, SFS_FIND_DATA_T *fd) {
    ss_make_pattern(wpath, drive);
    uint32 fh = sdk_SFS_FindFirstFile(wpath, fd);
    if (!fh) return 1u;
    uint32 max_idx = 0u;
    uint32 guard = 0u;
    do {
        if ((fd->attr & SS_ATTR_DIR) == 0u) {
            uint32 v = ss_parse_shot_idx(fd->name);
            if (v > max_idx) max_idx = v;
        }
        guard++;
    } while (guard < 9999u && sdk_SFS_FindNextFile(fh, fd) == 0u);
    sdk_SFS_FindClose(fh);
    uint32 next = max_idx + 1u;
    if (next < 1u) next = 1u;
    if (next > 9999u) next = 9999u;
    return next;
}

static void ss_show_toast(const GUI_LCD_DEV_INFO *dev, const char *msg) {
    GUI_RECT_T bar = { 0, 300, (int16)(LCD_W - 1), (int16)(LCD_H - 1) };
    GUI_RECT_T edge = { 0, 300, (int16)(LCD_W - 1), 300 };
    sdk_GUI_FillRect(dev, bar, RGB565(0x0C, 0x34, 0x64));
    sdk_GUI_FillRect(dev, edge, RGB565(0x28, 0xBC, 0xFF));

    wchar wmsg[40];
    uint32 len = 0u;
    while (msg[len] && len < 39u) {
        wmsg[len] = (wchar)(uint8)msg[len];
        len++;
    }
    wmsg[len] = 0u;

    MMI_STRING_T ms = { wmsg, (uint16)len, 0u };
    GUISTR_STYLE_T st;
    sdk_SCI_MEMCLR(&st, sizeof(st));
    st.font = 14u;
    st.font_color = RGB565(0xFF, 0xFF, 0xFF);
    st.align = ALIGN_HMIDDLE;
    GUI_RECT_T tr = { 2, 302, (int16)(LCD_W - 3), (int16)(LCD_H - 1) };
    sdk_GUISTR_DrawTextInRect(dev, &tr, &tr, &ms, &st, GUISTR_STATE_V05, -1);
    sdk_StoreUpdateRect(dev, bar);
}

static uint8 ss_write_bmp(uint32 h, const void *fb, uint32 stride, uint8 bpp32, uint8 *row_buf) {
    sdk_SCI_MEMCLR(row_buf, SS_BMP_HDR_SZ);
    row_buf[0] = (uint8)'B';
    row_buf[1] = (uint8)'M';
    ss_put_u32_le(row_buf + 2u, SS_FILE_BYTES);
    ss_put_u32_le(row_buf + 10u, SS_BMP_HDR_SZ);
    ss_put_u32_le(row_buf + 14u, 40u);
    ss_put_u32_le(row_buf + 18u, LCD_W);
    ss_put_u32_le(row_buf + 22u, LCD_H);
    ss_put_u16_le(row_buf + 26u, 1u);
    ss_put_u16_le(row_buf + 28u, 24u);
    ss_put_u32_le(row_buf + 30u, 0u);
    ss_put_u32_le(row_buf + 34u, SS_IMG_BYTES);

    uint32 wr = 0u;
    if (sdk_SFS_WriteFileInternal(h, row_buf, SS_BMP_HDR_SZ, &wr, PNULL) != 0u || wr != SS_BMP_HDR_SZ) {
        return 0u;
    }

    for (int32 y = (int32)(LCD_H - 1); y >= 0; y--) {
        if (bpp32) {
            const uint32 *src32 = (const uint32 *)fb + ((uint32)y * stride);
            for (uint32 x = 0u; x < LCD_W; x++) {
                uint32 p = src32[x];
                row_buf[x * 3u + 0u] = (uint8)(p & 0xFFu);         /* B */
                row_buf[x * 3u + 1u] = (uint8)((p >> 8) & 0xFFu);  /* G */
                row_buf[x * 3u + 2u] = (uint8)((p >> 16) & 0xFFu); /* R */
            }
        } else {
            const uint16 *src16 = (const uint16 *)fb + ((uint32)y * stride);
            for (uint32 x = 0u; x < LCD_W; x++) {
                uint16 p = src16[x];
                uint32 r = (p >> 11) & 0x1Fu;
                uint32 g = (p >> 5) & 0x3Fu;
                uint32 b = p & 0x1Fu;
                row_buf[x * 3u + 0u] = (uint8)((b << 3) | (b >> 2)); /* B */
                row_buf[x * 3u + 1u] = (uint8)((g << 2) | (g >> 4)); /* G */
                row_buf[x * 3u + 2u] = (uint8)((r << 3) | (r >> 2)); /* R */
            }
        }
        wr = 0u;
        if (sdk_SFS_WriteFileInternal(h, row_buf, SS_ROW_BYTES, &wr, PNULL) != 0u || wr != SS_ROW_BYTES) {
            return 0u;
        }
    }
    return 1u;
}

void v2000_screenshot_capture(void) {
    const GUI_LCD_DEV_INFO dev = { 0u, 0u };
    uint32 stride = 0u, w = 0u, h = 0u;
    void *fb = PNULL;
    if (!sdk_GUILCD_GetLayerInfo(&dev, &stride, &w, &h, &fb) || !fb || w != LCD_W || h != LCD_H || stride < LCD_W) {
        return;
    }
    uint32 fmt = sdk_GUILCD_GetPixelFormat(&dev);
    uint8 bpp32 = (fmt == 0u || fmt == 9u) ? 1u : 0u;

    wchar *wpath = (wchar *)sdk_SCI_ALLOCA(64u * sizeof(wchar), "ss.c", __LINE__);
    uint8 *row_buf = (uint8 *)sdk_SCI_ALLOCA(SS_ROW_BYTES, "ss.c", __LINE__);
    SFS_FIND_DATA_T *fd = (SFS_FIND_DATA_T *)sdk_SCI_ALLOCA(sizeof(SFS_FIND_DATA_T), "ss.c", __LINE__);
    if (!wpath || !row_buf || !fd) {
        if (wpath) sdk_SCI_FREE(wpath, "ss.c", __LINE__);
        if (row_buf) sdk_SCI_FREE(row_buf, "ss.c", __LINE__);
        if (fd) sdk_SCI_FREE(fd, "ss.c", __LINE__);
        ss_show_toast(&dev, "Error captura SD");
        return;
    }

    char saved_drive = 0;
    uint32 saved_idx = 0u;
    uint8 ok = 0u;

    for (uint32 di = 0u; di < 2u; di++) {
        char drive = (di == 0u) ? 'E' : 'D';
        ss_make_dir_path(wpath, drive);
        (void)sdk_SFS_CreateDirectory(wpath, PNULL);
        uint32 idx = ss_next_index(drive, wpath, fd);
        ss_make_file_path(wpath, drive, idx);
        uint32 fh = sdk_SFS_CreateFileInternal(wpath, SS_MODE_WRITE_CREATE, 0u, 0u);
        if (!fh) continue;
        ok = ss_write_bmp(fh, fb, stride, bpp32, row_buf);
        sdk_SFS_CloseFile(fh);
        if (ok) {
            saved_drive = drive;
            saved_idx = idx;
            break;
        }
    }

    sdk_SCI_FREE(fd, "ss.c", __LINE__);
    sdk_SCI_FREE(row_buf, "ss.c", __LINE__);
    sdk_SCI_FREE(wpath, "ss.c", __LINE__);

    if (ok) {
        char msg[28];
        const char *tpl = "Captura: ?:shot_0000.bmp";
        uint32 i = 0u;
        while (tpl[i]) { msg[i] = tpl[i]; i++; }
        msg[i] = '\0';
        msg[9] = saved_drive;
        msg[16] = (char)('0' + ((saved_idx / 1000u) % 10u));
        msg[17] = (char)('0' + ((saved_idx / 100u) % 10u));
        msg[18] = (char)('0' + ((saved_idx / 10u) % 10u));
        msg[19] = (char)('0' + (saved_idx % 10u));
        ss_show_toast(&dev, msg);
    } else {
        ss_show_toast(&dev, "Error captura SD");
    }
}

uint32 v2000_hook_focus_dispatch(uint32 win, uint32 msg_id, const void *param) {
    if (msg_id == MSG_KEYLONG_GREEN) {
        v2000_screenshot_capture();
        return 1u;
    }
    return sdk_MMK_DispatchMsgToHandle(win, msg_id, param);
}
