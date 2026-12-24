#include "v09_sdk.h"

/* =========================================================================
 * UNIWA V2000 (G3_AR / V09) Java / JAR Admin PIN Gate & Settings Control
 *
 * Hard Invariants:
 * - .data == 0, .bss == 0 (all mutable state lives in heap JarLockRuntime)
 * - Stack frame <= 512 B per function (-fstack-usage verified)
 * - Native 18px StatusBar preserved (all drawing strictly y >= 18)
 * - Compiled with -ffixed-r9; async replay from MMK restores saved JVM2 r9 (sb)
 * - Config persisted in Kernel UserNV 0xC5C0 (tamper-proof, no C:\ writes)
 * ========================================================================= */

#define JARLOCK_MAGIC         0x4B4A4C31u  /* '1LJK' */
#define JARLOCK_CFG_VERSION   1u
#define JARLOCK_MAX_PIN       8u
#define JARLOCK_MIN_PIN       4u
#define JARLOCK_MAX_WL        32u
#define JARLOCK_PATH_CAP      160u
#define JARLOCK_IO_BUF_SZ     2048u

typedef enum {
    JARLOCK_MODE_ASK_NEW    = 0u,  /* PIN once per unique (size, crc32) */
    JARLOCK_MODE_ALWAYS_ASK = 1u,  /* PIN on every third-party JAR launch */
    JARLOCK_MODE_BLOCK_ALL  = 2u   /* Block all third-party JAR launches */
} JarLockMode;

typedef enum {
    JARLOCK_ACT_NONE = 0u,
    JARLOCK_ACT_OPEN_SETTINGS,
    JARLOCK_ACT_JVM_LAUNCH_SLOT
} JarLockAction;

typedef enum {
    PIN_PURPOSE_AUTH_ACTION = 0u,
    PIN_PURPOSE_BLOCKED_NOTICE,
    PIN_PURPOSE_CHANGE_NEW1,
    PIN_PURPOSE_CHANGE_NEW2
} PinPurpose;

typedef enum {
    JL_FEEDBACK_NONE = 0u,
    JL_FEEDBACK_PIN_SAVED,
    JL_FEEDBACK_WL_CLEARED
} JlFeedback;

typedef struct {
    uint32 size;
    uint32 crc32;
} JarWhitelistEntry;

typedef struct {
    uint32            magic;
    uint32            version;
    uint8             mode;
    uint8             pin_len;
    uint8             wl_count;
    uint8             reserved;
    char              pin[12];
    JarWhitelistEntry wl[JARLOCK_MAX_WL];
    uint32            cfg_crc32;
} JarLockConfig;

typedef struct {
    uint32        magic;              /* +0x00 (4-byte aligned) */
    uint16        settings_item_idx;  /* +0x04 */
    uint8         settings_sel;       /* +0x06 */
    uint8         settings_feedback;  /* +0x07 */
    uint8         replay_depth;       /* +0x08 */
    uint8         pending_act;        /* +0x09 */
    uint8         _pad0[2];           /* +0x0A..0x0B */

    /* Modal PIN / Notice window state (4-byte aligned start at +0x0C) */
    uint8         pin_purpose;        /* +0x0C */
    uint8         pin_len;            /* +0x0D */
    uint8         pin_first_len;      /* +0x0E */
    uint8         pin_error;          /* +0x0F */
    char          pin_buf[12];        /* +0x10 */
    char          pin_first[12];      /* +0x1C */

    /* Pending action blocked until Admin PIN succeeds */
    uint32        pending_sb;         /* +0x28 */
    uint32        pending_slot;       /* +0x2C */
    uint32        pending_param;      /* +0x30 */
    uint32        pending_size;       /* +0x34 */
    uint32        pending_crc32;      /* +0x38 */
    char          pending_name[36];   /* +0x3C */

    /* Reusable scratch buffers on heap to keep call stacks <= 512 B */
    JarLockConfig cfg;                /* +0x60 */
    uint8         io_buf[JARLOCK_IO_BUF_SZ];
    wchar         tmp_wpath[JARLOCK_PATH_CAP];
    wchar         tmp_label[40];
    wchar         tmp_sub[48];
    wchar         draw_wbuf[64];
} JarLockRuntime;

/* --- Small Self-Contained Utilities (no libc veneer dependency) --- */

static void jl_memclr(void *dst, uint32 n) {
    volatile uint8 *p = (volatile uint8 *)dst;
    while (n-- > 0u) {
        *p++ = 0u;
    }
}

static void jl_memcpy(void *dst, const void *src, uint32 n) {
    uint8 *d = (uint8 *)dst;
    const uint8 *s = (const uint8 *)src;
    while (n-- > 0u) {
        *d++ = *s++;
    }
}

static uint16 jl_wstrlen(const wchar *s) {
    uint16 len = 0u;
    if (s == PNULL) return 0u;
    while (s[len] != 0u && len < 512u) {
        len++;
    }
    return len;
}

static uint16 jl_ascii_to_wstr(const char *src, wchar *dst, uint16 cap) {
    uint16 i = 0u;
    if (dst == PNULL || cap == 0u) return 0u;
    if (src != PNULL) {
        while (src[i] != '\0' && (uint16)(i + 1u) < cap) {
            dst[i] = (uint16)(uint8)src[i];
            i++;
        }
    }
    dst[i] = 0u;
    return i;
}

static void jl_extract_basename_ascii(const wchar *wpath, char *out, uint16 cap) {
    uint16 len, start = 0u, i, j = 0u;
    if (out == PNULL || cap == 0u) return;
    if (wpath == PNULL || wpath[0] == 0u) {
        out[0] = '\0';
        return;
    }
    len = jl_wstrlen(wpath);
    for (i = 0u; i < len; i++) {
        if (wpath[i] == (wchar)'\\' || wpath[i] == (wchar)'/') {
            start = (uint16)(i + 1u);
        }
    }
    for (i = start; i < len && (uint16)(j + 1u) < cap; i++) {
        wchar c = wpath[i];
        out[j++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '?';
    }
    out[j] = '\0';
}

static uint32 jl_crc32_update(uint32 crc, const uint8 *buf, uint32 len) {
    uint32 c = crc ^ 0xFFFFFFFFu;
    uint32 i;
    for (i = 0u; i < len; i++) {
        uint32 b = (uint32)buf[i];
        uint32 k;
        c ^= b;
        for (k = 0u; k < 8u; k++) {
            c = (c & 1u) ? ((c >> 1) ^ 0xEDB88320u) : (c >> 1);
        }
    }
    return c ^ 0xFFFFFFFFu;
}

static uint32 jl_cfg_compute_crc(const JarLockConfig *cfg) {
    return jl_crc32_update(0u, (const uint8 *)cfg,
                           (uint32)((const uint8 *)&cfg->cfg_crc32 - (const uint8 *)cfg));
}

static void jl_cfg_set_defaults(JarLockConfig *cfg) {
    jl_memclr(cfg, sizeof(*cfg));
    cfg->magic = JARLOCK_MAGIC;
    cfg->version = JARLOCK_CFG_VERSION;
    cfg->mode = JARLOCK_MODE_ASK_NEW;
    cfg->pin_len = 4u;
    cfg->pin[0] = '1';
    cfg->pin[1] = '2';
    cfg->pin[2] = '3';
    cfg->pin[3] = '4';
    cfg->wl_count = 0u;
    cfg->cfg_crc32 = jl_cfg_compute_crc(cfg);
}

static uint8 jl_cfg_is_valid(const JarLockConfig *cfg) {
    uint8 i;
    if (cfg->magic != JARLOCK_MAGIC || cfg->version != JARLOCK_CFG_VERSION) return FALSE;
    if (cfg->mode > JARLOCK_MODE_BLOCK_ALL) return FALSE;
    if (cfg->pin_len < JARLOCK_MIN_PIN || cfg->pin_len > JARLOCK_MAX_PIN) return FALSE;
    if (cfg->wl_count > JARLOCK_MAX_WL) return FALSE;
    for (i = 0u; i < cfg->pin_len; i++) {
        if (cfg->pin[i] < '0' || cfg->pin[i] > '9') return FALSE;
    }
    return (cfg->cfg_crc32 == jl_cfg_compute_crc(cfg)) ? TRUE : FALSE;
}

/* Persist config in Kernel UserNV 0xC5C0 (identical mechanism to all G3 settings) */
static void jl_load_cfg(JarLockRuntime *rt) {
    jl_memclr(&rt->cfg, sizeof(rt->cfg));
    if (v09_EFS_NvitemRead(JARLOCK_NV_ID, (uint16)sizeof(JarLockConfig), &rt->cfg) == 0u &&
        jl_cfg_is_valid(&rt->cfg)) {
        return;
    }
    jl_cfg_set_defaults(&rt->cfg);
}

static void jl_save_cfg(JarLockRuntime *rt) {
    rt->cfg.magic = JARLOCK_MAGIC;
    rt->cfg.version = JARLOCK_CFG_VERSION;
    rt->cfg.cfg_crc32 = jl_cfg_compute_crc(&rt->cfg);
    (void)v09_EFS_NvitemWrite(JARLOCK_NV_ID, (uint16)sizeof(JarLockConfig), &rt->cfg, 0u);
}

static JarLockRuntime *jarlock_get_rt(void) {
    volatile uint32 *slot_ptr = (volatile uint32 *)JARLOCK_RT_PTR_ADDR;
    volatile uint32 *slot_chk = (volatile uint32 *)JARLOCK_RT_CHK_ADDR;
    uint32 ptr_val = *slot_ptr;
    uint32 chk_val = *slot_chk;
    uint32 raw_addr;
    JarLockRuntime *rt;

    if (ptr_val >= 0x80000000u && ptr_val < 0x88000000u &&
        (ptr_val & 3u) == 0u &&
        chk_val == (ptr_val ^ JARLOCK_RT_CHK_XOR)) {
        rt = (JarLockRuntime *)ptr_val;
        if (rt->magic == JARLOCK_MAGIC) {
            return rt;
        }
    }

    /* Match G3 defensive 4-byte alignment (SCTLR.A = 1 on UMS9117 Kernel) */
    raw_addr = (uint32)v09_SCI_ALLOC_APP((uint32)sizeof(JarLockRuntime) + 4u, "jar_lock.c", __LINE__);
    if (raw_addr == 0u) return PNULL;
    rt = (JarLockRuntime *)((raw_addr + 3u) & ~3u);

    jl_memclr(rt, sizeof(*rt));
    rt->magic = JARLOCK_MAGIC;
    rt->settings_item_idx = 0xFFFFu;
    jl_load_cfg(rt);
    *slot_ptr = (uint32)rt;
    *slot_chk = (uint32)rt ^ JARLOCK_RT_CHK_XOR;
    return rt;
}

/* --- Anti-Rename / Anti-Tamper Fingerprint (Size + CRC-32) --- */

static uint8 jl_file_fingerprint(JarLockRuntime *rt, const wchar *wpath, uint32 *out_sz, uint32 *out_crc) {
    uint32 h, fsz = 0u, rem, crc = 0u;
    *out_sz = 0u;
    *out_crc = 0u;
    if (wpath == PNULL || wpath[0] == 0u) return FALSE;
    h = v09_SFS_CreateFile(wpath, SFS_MODE_READ_EXIST, 0u, 0u);
    if (h == 0u) return FALSE;

    if (v09_SFS_GetFileSize(h, &fsz) != 0u || fsz == 0u) {
        v09_SFS_CloseFile(h);
        return FALSE;
    }

    rem = fsz;
    while (rem > 0u) {
        uint32 chunk = (rem > sizeof(rt->io_buf)) ? (uint32)sizeof(rt->io_buf) : rem;
        uint32 rd = 0u;
        if (v09_SFS_ReadFile(h, rt->io_buf, chunk, &rd, 0u) != 0u || rd == 0u) {
            v09_SFS_CloseFile(h);
            return FALSE;
        }
        crc = jl_crc32_update(crc, rt->io_buf, rd);
        rem -= rd;
    }
    v09_SFS_CloseFile(h);
    *out_sz = fsz;
    *out_crc = crc;
    return TRUE;
}

static uint8 jl_wl_contains(const JarLockConfig *cfg, uint32 sz, uint32 crc) {
    uint8 i;
    if (sz == 0u) return FALSE;
    for (i = 0u; i < cfg->wl_count && i < JARLOCK_MAX_WL; i++) {
        if (cfg->wl[i].size == sz && cfg->wl[i].crc32 == crc) {
            return TRUE;
        }
    }
    return FALSE;
}

static void jl_wl_add(JarLockRuntime *rt, uint32 sz, uint32 crc) {
    uint8 i;
    if (sz == 0u) return;
    if (jl_wl_contains(&rt->cfg, sz, crc)) return;
    if (rt->cfg.wl_count >= JARLOCK_MAX_WL) {
        for (i = 1u; i < JARLOCK_MAX_WL; i++) {
            rt->cfg.wl[i - 1u] = rt->cfg.wl[i];
        }
        rt->cfg.wl_count = (uint8)(JARLOCK_MAX_WL - 1u);
    }
    rt->cfg.wl[rt->cfg.wl_count].size = sz;
    rt->cfg.wl[rt->cfg.wl_count].crc32 = crc;
    rt->cfg.wl_count++;
}

static uint8 jl_pin_equals(const JarLockConfig *cfg, const char *buf, uint8 len) {
    uint8 i;
    if (len != cfg->pin_len) return FALSE;
    for (i = 0u; i < len; i++) {
        if (buf[i] != cfg->pin[i]) return FALSE;
    }
    return TRUE;
}

/* --- String Formatting Helpers (ASCII/Spanish, zero libc dependency) --- */

static const char *jl_mode_label(uint8 mode) {
    if (mode == JARLOCK_MODE_ALWAYS_ASK) return "Siempre pedir";
    if (mode == JARLOCK_MODE_BLOCK_ALL)  return "Bloqueado";
    return "Solo nuevos";
}

static void jl_build_mode_sub_wstr(JarLockRuntime *rt) {
    jl_ascii_to_wstr(jl_mode_label(rt->cfg.mode), rt->tmp_sub, 48u);
}

static void jl_fmt_uint_buf(uint32 val, char *out, uint16 cap) {
    char rev[12];
    uint16 r = 0u, i = 0u;
    if (cap < 2u) return;
    if (val == 0u) {
        out[0] = '0';
        out[1] = '\0';
        return;
    }
    while (val > 0u && r < 11u) {
        rev[r++] = (char)('0' + (val % 10u));
        val /= 10u;
    }
    while (r > 0u && (uint16)(i + 1u) < cap) {
        out[i++] = rev[--r];
    }
    out[i] = '\0';
}

/* --- LCD Drawing Helpers (y >= 18 invariant strictly enforced) --- */

static void jl_draw_ascii(JarLockRuntime *rt, v09_lcd_t *lcd,
                          int32 x, int32 y, int32 w, int32 h,
                          uint32 font, uint32 align, uint32 c565, const char *txt) {
    uint16 len;
    if (y < V09_HDR_Y0) y = V09_HDR_Y0;
    len = jl_ascii_to_wstr(txt, rt->draw_wbuf, 64u);
    v09_draw_text(lcd, rt->draw_wbuf, (uint32)len, x, y, w, h, font, align, c565);
}

static void jl_draw_frame(v09_lcd_t *lcd, int32 x, int32 y, int32 w, int32 h,
                          uint32 bg565, uint32 border565) {
    if (y < V09_HDR_Y0) y = V09_HDR_Y0;
    v09_fill_rect(lcd, x, y, w, h, bg565);
    v09_fill_rect(lcd, x, y, w, 1, border565);
    v09_fill_rect(lcd, x, y + h - 1, w, 1, border565);
    v09_fill_rect(lcd, x, y, 1, h, border565);
    v09_fill_rect(lcd, x + w - 1, y, 1, h, border565);
}

static void jl_draw_chrome(JarLockRuntime *rt, v09_lcd_t *lcd,
                           const char *title, uint32 accent565,
                           const char *lsk, const char *csk, const char *rsk) {
    v09_fill_rect(lcd, 0, V09_HDR_Y0, V09_LCD_W, V09_HDR_H, C565_HDR);
    v09_fill_rect(lcd, 0, V09_HDR_Y0 + V09_HDR_H - 2, V09_LCD_W, 2, accent565);
    jl_draw_ascii(rt, lcd, 8, V09_HDR_Y0 + 3, V09_LCD_W - 16, 20,
                  8u, V09_ALIGN_LEFT, C565_WHITE, title);

    v09_fill_rect(lcd, 0, V09_BODY_Y0, V09_LCD_W, V09_BODY_H, C565_BG);

    v09_fill_rect(lcd, 0, V09_SK_Y0, V09_LCD_W, V09_SK_H, C565_HDR);
    v09_fill_rect(lcd, 0, V09_SK_Y0, V09_LCD_W, 1, C565_BORDER);
    if (lsk != PNULL && lsk[0] != '\0') {
        jl_draw_ascii(rt, lcd, 8, V09_SK_Y0 + 5, 76, 18,
                      7u, V09_ALIGN_LEFT, C565_WHITE, lsk);
    }
    if (csk != PNULL && csk[0] != '\0') {
        jl_draw_ascii(rt, lcd, 84, V09_SK_Y0 + 5, 72, 18,
                      7u, V09_ALIGN_CENTER, C565_ACCENT, csk);
    }
    if (rsk != PNULL && rsk[0] != '\0') {
        jl_draw_ascii(rt, lcd, 156, V09_SK_Y0 + 5, 76, 18,
                      7u, V09_ALIGN_CENTER, C565_MUTED, rsk);
    }
}

/* --- Forward Declarations --- */
static uint32 jarlock_pin_win_proc(uint32 win_id, uint32 msg_id, uint32 param);
static uint32 jarlock_settings_win_proc(uint32 win_id, uint32 msg_id, uint32 param);

static void jarlock_open_settings_win(JarLockRuntime *rt) {
    static const uint32 win_tab[6] = {
        0xF001u, (uint32)jarlock_settings_win_proc,
        0xF002u, WIN_JARLOCK_SETTINGS,
        0xF030u, 0u
    };
    if (rt != PNULL) {
        rt->settings_feedback = JL_FEEDBACK_NONE;
    }
    v09_MMK_CreateWin(win_tab, 0u);
}

static void jarlock_prompt_pin(JarLockRuntime *rt, uint8 action,
                               uint32 saved_sb, uint32 slot, uint32 param,
                               const wchar *wpath, uint32 fsz, uint32 fcrc) {
    static const uint32 win_tab[6] = {
        0xF001u, (uint32)jarlock_pin_win_proc,
        0xF002u, WIN_JARLOCK_PIN,
        0xF030u, 0u
    };
    if (rt == PNULL) return;

    rt->pin_purpose = PIN_PURPOSE_AUTH_ACTION;
    rt->pin_len = 0u;
    rt->pin_first_len = 0u;
    rt->pin_error = 0u;
    jl_memclr(rt->pin_buf, sizeof(rt->pin_buf));
    jl_memclr(rt->pin_first, sizeof(rt->pin_first));

    rt->pending_act = action;
    rt->pending_sb = saved_sb;
    rt->pending_slot = slot;
    rt->pending_param = param;
    rt->pending_size = fsz;
    rt->pending_crc32 = fcrc;
    if (wpath != PNULL && wpath[0] != 0u) {
        jl_extract_basename_ascii(wpath, rt->pending_name, sizeof(rt->pending_name));
    } else {
        rt->pending_name[0] = '\0';
    }

    if (v09_MMK_IsOpenWin(WIN_JARLOCK_PIN) != 0u) {
        v09_MMK_CloseWin(WIN_JARLOCK_PIN);
    }
    v09_MMK_CreateWin(win_tab, 0u);
}

static void jarlock_open_blocked_notice(JarLockRuntime *rt, const wchar *wpath) {
    static const uint32 win_tab[6] = {
        0xF001u, (uint32)jarlock_pin_win_proc,
        0xF002u, WIN_JARLOCK_PIN,
        0xF030u, 0u
    };
    if (rt == PNULL) return;
    rt->pin_purpose = PIN_PURPOSE_BLOCKED_NOTICE;
    rt->pin_len = 0u;
    rt->pin_error = 0u;
    rt->pending_act = JARLOCK_ACT_NONE;
    rt->pending_sb = 0u;
    if (wpath != PNULL && wpath[0] != 0u) {
        jl_extract_basename_ascii(wpath, rt->pending_name, sizeof(rt->pending_name));
    } else {
        rt->pending_name[0] = '\0';
    }
    if (v09_MMK_IsOpenWin(WIN_JARLOCK_PIN) != 0u) {
        v09_MMK_CloseWin(WIN_JARLOCK_PIN);
    }
    v09_MMK_CreateWin(win_tab, 0u);
}

static void jarlock_open_change_pin(JarLockRuntime *rt) {
    static const uint32 win_tab[6] = {
        0xF001u, (uint32)jarlock_pin_win_proc,
        0xF002u, WIN_JARLOCK_PIN,
        0xF030u, 0u
    };
    if (rt == PNULL) return;
    rt->pin_purpose = PIN_PURPOSE_CHANGE_NEW1;
    rt->pin_len = 0u;
    rt->pin_first_len = 0u;
    rt->pin_error = 0u;
    jl_memclr(rt->pin_buf, sizeof(rt->pin_buf));
    jl_memclr(rt->pin_first, sizeof(rt->pin_first));
    rt->pending_act = JARLOCK_ACT_NONE;
    rt->pending_sb = 0u;
    if (v09_MMK_IsOpenWin(WIN_JARLOCK_PIN) != 0u) {
        v09_MMK_CloseWin(WIN_JARLOCK_PIN);
    }
    v09_MMK_CreateWin(win_tab, 0u);
}

/* --- Paint & Event Handlers for Modal Admin PIN Window --- */

static void jl_pin_paint(JarLockRuntime *rt) {
    v09_lcd_t lcd;
    char mask[20];
    uint8 i;
    if (v09_lcd_init(&lcd) == 0u) return;

    if (rt->pin_purpose == PIN_PURPOSE_BLOCKED_NOTICE) {
        jl_draw_chrome(rt, &lcd, "Control JAR", C565_ERR, "", "OK", "Volver");
        jl_draw_frame(&lcd, 10, 62, 220, 122, C565_CARD, C565_ERR);
        v09_fill_rect(&lcd, 10, 62, 4, 122, C565_ERR);
        jl_draw_ascii(rt, &lcd, 22, 74, 198, 22, 8u, V09_ALIGN_LEFT, C565_ERR,
                      "JAR bloqueado");
        jl_draw_ascii(rt, &lcd, 22, 102, 198, 20, 7u, V09_ALIGN_LEFT, C565_WHITE,
                      rt->pending_name[0] ? rt->pending_name : "Aplicacion Java");
        jl_draw_ascii(rt, &lcd, 22, 128, 198, 20, 6u, V09_ALIGN_LEFT, C565_MUTED,
                      "Modo Bloqueado activo en");
        jl_draw_ascii(rt, &lcd, 22, 148, 198, 20, 6u, V09_ALIGN_LEFT, C565_MUTED,
                      "Configuracion -> Control JAR.");
        v09_invalidate_below_sb();
        return;
    }

    jl_draw_chrome(rt, &lcd,
                   (rt->pin_purpose == PIN_PURPOSE_AUTH_ACTION) ? "Admin PIN" : "Cambiar clave",
                   C565_ACCENT,
                   "Aceptar",
                   "",
                   (rt->pin_len > 0u) ? "Borrar" : "Cancelar");

    jl_draw_frame(&lcd, 10, 56, 220, 148, C565_CARD, C565_BORDER);
    v09_fill_rect(&lcd, 10, 56, 4, 148, C565_ACCENT);

    if (rt->pin_purpose == PIN_PURPOSE_CHANGE_NEW1) {
        jl_draw_ascii(rt, &lcd, 22, 68, 198, 22, 8u, V09_ALIGN_LEFT, C565_WHITE,
                      "Nueva clave (4-8 dig):");
    } else if (rt->pin_purpose == PIN_PURPOSE_CHANGE_NEW2) {
        jl_draw_ascii(rt, &lcd, 22, 68, 198, 22, 8u, V09_ALIGN_LEFT, C565_WHITE,
                      "Repetir nueva clave:");
    } else if (rt->pending_act == JARLOCK_ACT_OPEN_SETTINGS) {
        jl_draw_ascii(rt, &lcd, 22, 68, 198, 22, 8u, V09_ALIGN_LEFT, C565_WHITE,
                      "Clave de administrador:");
    } else {
        jl_draw_ascii(rt, &lcd, 22, 68, 198, 22, 8u, V09_ALIGN_LEFT, C565_WHITE,
                      "Autorizar app Java:");
        jl_draw_ascii(rt, &lcd, 22, 92, 198, 18, 6u, V09_ALIGN_LEFT, C565_MUTED,
                      rt->pending_name[0] ? rt->pending_name : "Aplicacion Java");
    }

    jl_draw_frame(&lcd, 22, 118, 196, 36, C565_BG,
                  (rt->pin_error != 0u) ? C565_ERR : C565_ACCENT);
    for (i = 0u; i < rt->pin_len && (uint8)(i * 2u + 1u) < sizeof(mask); i++) {
        mask[i * 2u] = '*';
        mask[i * 2u + 1u] = ' ';
    }
    mask[i * 2u] = '\0';
    jl_draw_ascii(rt, &lcd, 28, 126, 184, 22, 8u, V09_ALIGN_CENTER, C565_WHITE,
                  (rt->pin_len > 0u) ? mask : "_");

    if (rt->pin_error == 1u) {
        jl_draw_ascii(rt, &lcd, 22, 166, 198, 20, 7u, V09_ALIGN_LEFT, C565_ERR,
                      "Clave incorrecta");
    } else if (rt->pin_error == 2u) {
        jl_draw_ascii(rt, &lcd, 22, 166, 198, 20, 7u, V09_ALIGN_LEFT, C565_ERR,
                      "Minimo 4 digitos");
    } else if (rt->pin_error == 3u) {
        jl_draw_ascii(rt, &lcd, 22, 166, 198, 20, 7u, V09_ALIGN_LEFT, C565_ERR,
                      "No coinciden");
    } else {
        jl_draw_ascii(rt, &lcd, 22, 166, 198, 20, 6u, V09_ALIGN_LEFT, C565_MUTED,
                      "Ingrese PIN y pulse OK");
    }

    v09_invalidate_below_sb();
}

static void jl_dispatch_pending_action(JarLockRuntime *rt) {
    uint8 act = rt->pending_act;
    uint32 saved_sb = rt->pending_sb;
    uint32 slot = rt->pending_slot;
    uint32 param = rt->pending_param;

    rt->pending_act = JARLOCK_ACT_NONE;
    rt->pending_sb = 0u;

    if (act == JARLOCK_ACT_OPEN_SETTINGS) {
        jarlock_open_settings_win(rt);
        return;
    }

    if (act == JARLOCK_ACT_JVM_LAUNCH_SLOT &&
        saved_sb >= 0x80000000u && saved_sb < 0x88000000u &&
        v09_MMK_IsOpenWin(0x00300002u) != 0u) {
        rt->replay_depth++;
        v09_call2_with_sb(saved_sb, ORIG_JVM_LAUNCH_SLOT_ADDR, slot, param);
        rt->replay_depth--;
    }
}

static void jl_pin_submit(JarLockRuntime *rt) {
    if (rt->pin_purpose == PIN_PURPOSE_BLOCKED_NOTICE) {
        v09_MMK_CloseWin(WIN_JARLOCK_PIN);
        return;
    }

    if (rt->pin_purpose == PIN_PURPOSE_CHANGE_NEW1) {
        if (rt->pin_len < JARLOCK_MIN_PIN) {
            rt->pin_error = 2u;
            jl_pin_paint(rt);
            return;
        }
        jl_memcpy(rt->pin_first, rt->pin_buf, rt->pin_len);
        rt->pin_first_len = rt->pin_len;
        rt->pin_len = 0u;
        rt->pin_error = 0u;
        jl_memclr(rt->pin_buf, sizeof(rt->pin_buf));
        rt->pin_purpose = PIN_PURPOSE_CHANGE_NEW2;
        jl_pin_paint(rt);
        return;
    }

    if (rt->pin_purpose == PIN_PURPOSE_CHANGE_NEW2) {
        uint8 i;
        uint8 match = (rt->pin_len == rt->pin_first_len) ? TRUE : FALSE;
        for (i = 0u; i < rt->pin_len && match; i++) {
            if (rt->pin_buf[i] != rt->pin_first[i]) match = FALSE;
        }
        if (!match) {
            rt->pin_len = 0u;
            rt->pin_error = 3u;
            rt->pin_purpose = PIN_PURPOSE_CHANGE_NEW1;
            jl_pin_paint(rt);
            return;
        }
        jl_memclr(rt->cfg.pin, sizeof(rt->cfg.pin));
        jl_memcpy(rt->cfg.pin, rt->pin_first, rt->pin_first_len);
        rt->cfg.pin_len = rt->pin_first_len;
        jl_save_cfg(rt);
        rt->settings_feedback = JL_FEEDBACK_PIN_SAVED;
        v09_MMK_CloseWin(WIN_JARLOCK_PIN);
        return;
    }

    /* PIN_PURPOSE_AUTH_ACTION */
    if (!jl_pin_equals(&rt->cfg, rt->pin_buf, rt->pin_len)) {
        rt->pin_len = 0u;
        rt->pin_error = 1u;
        jl_memclr(rt->pin_buf, sizeof(rt->pin_buf));
        jl_pin_paint(rt);
        return;
    }

    if (rt->pending_act == JARLOCK_ACT_JVM_LAUNCH_SLOT && rt->pending_size != 0u) {
        jl_wl_add(rt, rt->pending_size, rt->pending_crc32);
        jl_save_cfg(rt);
    }

    v09_MMK_CloseWin(WIN_JARLOCK_PIN);
    jl_dispatch_pending_action(rt);
}

static uint32 jarlock_pin_win_proc(uint32 win_id, uint32 msg_id, uint32 param) {
    JarLockRuntime *rt = jarlock_get_rt();
    (void)win_id;
    (void)param;
    if (rt == PNULL) return 0u;

    if (msg_id == MSG_OPEN_WINDOW || msg_id == MSG_GET_FOCUS || msg_id == MSG_FULL_PAINT) {
        jl_pin_paint(rt);
        return 1u;
    }

    if (msg_id == MSG_CLOSE_WINDOW) {
        rt->pin_len = 0u;
        jl_memclr(rt->pin_buf, sizeof(rt->pin_buf));
        return 1u;
    }

    if (rt->pin_purpose != PIN_PURPOSE_BLOCKED_NOTICE &&
        msg_id >= MSG_KEYDOWN_1 && msg_id <= MSG_KEYDOWN_9) {
        if (rt->pin_len < JARLOCK_MAX_PIN) {
            rt->pin_buf[rt->pin_len++] = (char)('1' + (msg_id - MSG_KEYDOWN_1));
            rt->pin_error = 0u;
            jl_pin_paint(rt);
        }
        return 1u;
    }

    if (rt->pin_purpose != PIN_PURPOSE_BLOCKED_NOTICE && msg_id == MSG_KEYDOWN_0) {
        if (rt->pin_len < JARLOCK_MAX_PIN) {
            rt->pin_buf[rt->pin_len++] = '0';
            rt->pin_error = 0u;
            jl_pin_paint(rt);
        }
        return 1u;
    }

    if (msg_id == MSG_KEYDOWN_STAR || msg_id == MSG_KEYDOWN_LEFT) {
        if (rt->pin_len > 0u) {
            rt->pin_buf[--rt->pin_len] = '\0';
            rt->pin_error = 0u;
            jl_pin_paint(rt);
        }
        return 1u;
    }

    if (msg_id == MSG_KEYLONG_CANCEL || msg_id == MSG_KEYREPEAT_CANCEL) {
        if (rt->pin_purpose != PIN_PURPOSE_BLOCKED_NOTICE && rt->pin_len > 0u) {
            rt->pin_len = 0u;
            jl_memclr(rt->pin_buf, sizeof(rt->pin_buf));
            rt->pin_error = 0u;
            jl_pin_paint(rt);
        }
        return 1u;
    }

    if (msg_id == MSG_KEYDOWN_CANCEL || msg_id == MSG_NOTIFY_CANCEL) {
        if (rt->pin_purpose != PIN_PURPOSE_BLOCKED_NOTICE && rt->pin_len > 0u) {
            rt->pin_buf[--rt->pin_len] = '\0';
            rt->pin_error = 0u;
            jl_pin_paint(rt);
        } else {
            rt->pending_act = JARLOCK_ACT_NONE;
            rt->pending_sb = 0u;
            v09_MMK_CloseWin(WIN_JARLOCK_PIN);
        }
        return 1u;
    }

    if (msg_id == MSG_KEYDOWN_RED) {
        rt->pending_act = JARLOCK_ACT_NONE;
        rt->pending_sb = 0u;
        v09_MMK_CloseWin(WIN_JARLOCK_PIN);
        return 1u;
    }

    if (msg_id == MSG_KEYDOWN_OK || msg_id == MSG_KEYDOWN_WEB ||
        msg_id == MSG_NOTIFY_OK || msg_id == MSG_NOTIFY_MIDSK) {
        jl_pin_submit(rt);
        return 1u;
    }

    return 0u;
}

/* --- Paint & Event Handlers for Settings -> Control JAR Submenu --- */

static void jl_settings_paint(JarLockRuntime *rt) {
    v09_lcd_t lcd;
    char cnt_str[12];
    char rev_sub[40];
    uint8 i;
    if (v09_lcd_init(&lcd) == 0u) return;

    jl_draw_chrome(rt, &lcd, "Control JAR", C565_ACCENT, "Cambiar", "OK", "Volver");

    /* Item 0: Modo */
    {
        uint32 foc = (rt->settings_sel == 0u) ? 1u : 0u;
        int32 y = 52;
        jl_draw_frame(&lcd, 8, y, 224, 52, foc ? C565_CARD_FOCUS : C565_CARD,
                      foc ? C565_ACCENT : C565_BORDER);
        if (foc) v09_fill_rect(&lcd, 8, y, 4, 52, C565_ACCENT);
        jl_draw_ascii(rt, &lcd, 18, y + 6, 206, 20, 8u, V09_ALIGN_LEFT,
                      C565_WHITE, "Modo de control JAR");
        jl_draw_ascii(rt, &lcd, 18, y + 28, 206, 18, 7u, V09_ALIGN_LEFT,
                      foc ? C565_ACCENT : C565_MUTED, jl_mode_label(rt->cfg.mode));
    }

    /* Item 1: Cambiar clave */
    {
        uint32 foc = (rt->settings_sel == 1u) ? 1u : 0u;
        int32 y = 112;
        jl_draw_frame(&lcd, 8, y, 224, 52, foc ? C565_CARD_FOCUS : C565_CARD,
                      foc ? C565_ACCENT : C565_BORDER);
        if (foc) v09_fill_rect(&lcd, 8, y, 4, 52, C565_ACCENT);
        jl_draw_ascii(rt, &lcd, 18, y + 6, 206, 20, 8u, V09_ALIGN_LEFT,
                      C565_WHITE, "Cambiar clave admin");
        jl_draw_ascii(rt, &lcd, 18, y + 28, 206, 18, 7u, V09_ALIGN_LEFT,
                      C565_MUTED, "PIN numerico (4-8 digitos)");
    }

    /* Item 2: Revocar autorizaciones */
    {
        uint32 foc = (rt->settings_sel == 2u) ? 1u : 0u;
        int32 y = 172;
        const char *pfx = "Limpiar lista (";
        uint16 k = 0u;
        jl_fmt_uint_buf((uint32)rt->cfg.wl_count, cnt_str, sizeof(cnt_str));
        while (pfx[k] != '\0') {
            rev_sub[k] = pfx[k];
            k++;
        }
        for (i = 0u; cnt_str[i] != '\0' && (uint16)(k + 12u) < sizeof(rev_sub); i++) {
            rev_sub[k++] = cnt_str[i];
        }
        {
            const char *sfx = " apps)";
            for (i = 0u; sfx[i] != '\0' && (uint16)(k + 1u) < sizeof(rev_sub); i++) {
                rev_sub[k++] = sfx[i];
            }
            rev_sub[k] = '\0';
        }
        jl_draw_frame(&lcd, 8, y, 224, 52, foc ? C565_CARD_FOCUS : C565_CARD,
                      foc ? C565_ACCENT : C565_BORDER);
        if (foc) v09_fill_rect(&lcd, 8, y, 4, 52, C565_ACCENT);
        jl_draw_ascii(rt, &lcd, 18, y + 6, 206, 20, 8u, V09_ALIGN_LEFT,
                      C565_WHITE, "Revocar autorizaciones");
        jl_draw_ascii(rt, &lcd, 18, y + 28, 206, 18, 7u, V09_ALIGN_LEFT,
                      (rt->cfg.wl_count > 0u) ? C565_MUTED : C565_OK, rev_sub);
    }

    if (rt->settings_feedback == JL_FEEDBACK_PIN_SAVED) {
        jl_draw_ascii(rt, &lcd, 12, 238, 216, 18, 7u, V09_ALIGN_LEFT,
                      C565_OK, "Clave actualizada en NV");
    } else if (rt->settings_feedback == JL_FEEDBACK_WL_CLEARED) {
        jl_draw_ascii(rt, &lcd, 12, 238, 216, 18, 7u, V09_ALIGN_LEFT,
                      C565_OK, "Autorizaciones revocadas");
    } else {
        jl_draw_ascii(rt, &lcd, 12, 238, 216, 18, 6u, V09_ALIGN_LEFT,
                      C565_MUTED, "Solo nuevos: PIN 1 vez por JAR");
    }
    jl_draw_ascii(rt, &lcd, 12, 260, 216, 18, 6u, V09_ALIGN_LEFT,
                  C565_MUTED, "Siempre pedir: PIN en cada inicio");
    v09_invalidate_below_sb();
}

static uint32 jarlock_settings_win_proc(uint32 win_id, uint32 msg_id, uint32 param) {
    JarLockRuntime *rt = jarlock_get_rt();
    (void)win_id;
    (void)param;
    if (rt == PNULL) return 0u;

    if (msg_id == MSG_OPEN_WINDOW || msg_id == MSG_GET_FOCUS || msg_id == MSG_FULL_PAINT) {
        jl_settings_paint(rt);
        return 1u;
    }

    if (msg_id == MSG_KEYDOWN_UP || msg_id == MSG_KEYREPEAT_UP) {
        rt->settings_sel = (rt->settings_sel == 0u) ? 2u : (uint8)(rt->settings_sel - 1u);
        rt->settings_feedback = JL_FEEDBACK_NONE;
        jl_settings_paint(rt);
        return 1u;
    }

    if (msg_id == MSG_KEYDOWN_DOWN || msg_id == MSG_KEYREPEAT_DOWN) {
        rt->settings_sel = (uint8)((rt->settings_sel + 1u) % 3u);
        rt->settings_feedback = JL_FEEDBACK_NONE;
        jl_settings_paint(rt);
        return 1u;
    }

    if ((msg_id == MSG_KEYDOWN_LEFT || msg_id == MSG_KEYDOWN_RIGHT) && rt->settings_sel == 0u) {
        if (msg_id == MSG_KEYDOWN_LEFT) {
            rt->cfg.mode = (rt->cfg.mode == 0u) ? 2u : (uint8)(rt->cfg.mode - 1u);
        } else {
            rt->cfg.mode = (uint8)((rt->cfg.mode + 1u) % 3u);
        }
        rt->settings_feedback = JL_FEEDBACK_NONE;
        jl_save_cfg(rt);
        jl_settings_paint(rt);
        return 1u;
    }

    if (msg_id == MSG_KEYDOWN_OK || msg_id == MSG_KEYDOWN_WEB ||
        msg_id == MSG_NOTIFY_OK || msg_id == MSG_NOTIFY_MIDSK) {
        if (rt->settings_sel == 0u) {
            rt->cfg.mode = (uint8)((rt->cfg.mode + 1u) % 3u);
            rt->settings_feedback = JL_FEEDBACK_NONE;
            jl_save_cfg(rt);
            jl_settings_paint(rt);
        } else if (rt->settings_sel == 1u) {
            jarlock_open_change_pin(rt);
        } else {
            rt->cfg.wl_count = 0u;
            jl_memclr(rt->cfg.wl, sizeof(rt->cfg.wl));
            rt->settings_feedback = JL_FEEDBACK_WL_CLEARED;
            jl_save_cfg(rt);
            jl_settings_paint(rt);
        }
        return 1u;
    }

    if (msg_id == MSG_KEYDOWN_CANCEL || msg_id == MSG_KEYDOWN_RED ||
        msg_id == MSG_NOTIFY_CANCEL) {
        v09_MMK_CloseWin(WIN_JARLOCK_SETTINGS);
        return 1u;
    }

    return 0u;
}

/* --- JVM2 ROM boot.jar Check (entry[0x1E] == 2 in JAR1 embedded slot) --- */

static uint8 jl_is_rom_boot_jar(uint32 sb, uint32 slot_idx) {
    uint32 mod, tbl;
    const uint8 *entry;
    if (slot_idx >= 256u) return FALSE;
    if (sb < 0x80000000u || sb >= 0x88000000u || (sb & 3u) != 0u) return FALSE;
    mod = *(const uint32 *)(sb + 0x1D8u);
    if (mod < 0x80000000u || mod >= 0x88000000u || (mod & 3u) != 0u) return FALSE;
    tbl = *(const uint32 *)(mod + 0x7F0u);
    if (tbl < 0x80000000u || tbl >= 0x88000000u) return FALSE;
    entry = (const uint8 *)(tbl + slot_idx * 0xE8u);
    return (entry[0x1Eu] == 2u) ? TRUE : FALSE;
}

/* =========================================================================
 * Exported Hooks (called by patched branch/pointer sites)
 * ========================================================================= */

uint32 jarlock_hook_settings_win(uint32 win_id, uint32 msg_id, uint32 param) {
    JarLockRuntime *rt = jarlock_get_rt();

    if (msg_id == MSG_OPEN_WINDOW) {
        uint32 res = orig_Settings_MainWinProc(win_id, msg_id, param);
        if (rt != PNULL) {
            uint16 total = v09_GUILIST_GetTotalItemNum(CTRL_ID_SETTINGS_LST);
            if (total < 16u) {
                rt->settings_item_idx = total;
                jl_ascii_to_wstr("Control JAR", rt->tmp_label, 40u);
                jl_build_mode_sub_wstr(rt);
                v09_settings_append_utf16(CTRL_ID_SETTINGS_LST, (uint32)total, 0u,
                                          rt->tmp_label, rt->tmp_sub);
            }
        }
        return res;
    }

    if (msg_id == MSG_GET_FOCUS) {
        uint32 res = orig_Settings_MainWinProc(win_id, msg_id, param);
        if (rt != PNULL && rt->settings_item_idx != 0xFFFFu) {
            uint16 total = v09_GUILIST_GetTotalItemNum(CTRL_ID_SETTINGS_LST);
            if (rt->settings_item_idx < total) {
                jl_ascii_to_wstr("Control JAR", rt->tmp_label, 40u);
                jl_build_mode_sub_wstr(rt);
                v09_settings_append_utf16(CTRL_ID_SETTINGS_LST, (uint32)rt->settings_item_idx, 1u,
                                          rt->tmp_label, rt->tmp_sub);
            }
        }
        return res;
    }

    if (msg_id == MSG_NOTIFY_OK || msg_id == MSG_NOTIFY_MIDSK ||
        msg_id == MSG_KEYDOWN_OK || msg_id == MSG_KEYDOWN_WEB) {
        if (rt != PNULL && rt->settings_item_idx != 0xFFFFu &&
            v09_GUILIST_GetCurItemIndex(CTRL_ID_SETTINGS_LST) == rt->settings_item_idx) {
            if (v09_MMK_IsOpenWin(WIN_JARLOCK_SETTINGS) == 0u) {
                jarlock_prompt_pin(rt, JARLOCK_ACT_OPEN_SETTINGS, 0u, 0u, 0u, PNULL, 0u, 0u);
            }
            return 1u;
        }
    }

    return orig_Settings_MainWinProc(win_id, msg_id, param);
}

/* Single authoritative launch hook at 0x88ECCB50 -> JVM_LaunchSlot (0x88ECBC28).
 * - Preserves Tools->Java list browsing & icon/manifest loading (OpenSlot untouched).
 * - Zero double-prompt in Mode 1 (JVM_RunWpath 0x88ECBD80 is only called inside LaunchSlot).
 * - Saves JVM2's RWPI r9 (sb) so async replay after PIN validation never corrupts r9. */
void jarlock_hook_jvm_launch_slot(uint32 slot_idx, uint32 param) {
    uint32 saved_sb = v09_get_sb();
    JarLockRuntime *rt = jarlock_get_rt();
    uint32 sz = 0u, crc = 0u;
    uint8 have_fp;

    if (rt == PNULL) return;
    if (rt->replay_depth > 0u || jl_is_rom_boot_jar(saved_sb, slot_idx)) {
        rt->replay_depth++;
        v09_call2_with_sb(saved_sb, ORIG_JVM_LAUNCH_SLOT_ADDR, slot_idx, param);
        rt->replay_depth--;
        return;
    }

    jl_memclr(rt->tmp_wpath, sizeof(rt->tmp_wpath));
    v09_call2_with_sb(saved_sb, ORIG_JVM_GET_APP_WPATH_ADDR, slot_idx, (uint32)rt->tmp_wpath);

    if (rt->cfg.mode == JARLOCK_MODE_BLOCK_ALL) {
        jarlock_open_blocked_notice(rt, rt->tmp_wpath);
        return;
    }

    have_fp = jl_file_fingerprint(rt, rt->tmp_wpath, &sz, &crc);
    if (rt->cfg.mode == JARLOCK_MODE_ASK_NEW && have_fp &&
        jl_wl_contains(&rt->cfg, sz, crc)) {
        rt->replay_depth++;
        v09_call2_with_sb(saved_sb, ORIG_JVM_LAUNCH_SLOT_ADDR, slot_idx, param);
        rt->replay_depth--;
        return;
    }

    jarlock_prompt_pin(rt, JARLOCK_ACT_JVM_LAUNCH_SLOT, saved_sb,
                       slot_idx, param, rt->tmp_wpath, sz, crc);
}
