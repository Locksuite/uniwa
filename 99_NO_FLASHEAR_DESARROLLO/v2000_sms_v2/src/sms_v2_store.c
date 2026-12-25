#include "sms_v2.h"

/* =========================================================================
 * Conversation Store, AR/Intl Number Normalization, GSM-7/UCS-2 Segmentation,
 * Synchronous ME TPDU + Multipart Reader, Mark Read/Unread, Dual SIM Send
 * ========================================================================= */

static char to_upper_ascii(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - ('a' - 'A')) : c;
}

static uint8 is_digit_char(char c) {
    return (c >= '0' && c <= '9') ? 1u : 0u;
}

static uint8 cstr_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) return 0u;
    }
    return (*a == *b) ? 1u : 0u;
}

static void cstr_copy(char *dst, const char *src, uint32 cap) {
    if (!cap) return;
    uint32 i = 0u;
    while (i + 1u < cap && src && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static wchar gsm7_to_ucs2(uint8 code);

/* Direccion de MMISMS_STATE_T: num_field = &addr_raw[1] ([0] = TON/NPI, [1..num_len] = datos).
 * Verificado en Stock V05: TON = byte >> 4 (0x88b42a66). TON 5 = alfanumerico y los datos son
 * caracteres GSM-7 YA desempaquetados, uno por byte (0x88b2efac -> 0x8838f94e). El resto es BCD. */
void sms_v2_bcd_to_ascii(const uint8 *num_field, uint8 num_len, char *out, uint32 cap) {
    if (!out || !cap) return;
    out[0] = '\0';
    if (!num_field || num_len == 0u) return;

    uint8 ton = (uint8)((num_field[0] >> 4) & 0x07u); /* 0x91 -> 1, 0x50/0xD0 -> 5 */
    uint32 pos = 0u;
    uint32 n = (num_len > 20u) ? 20u : num_len;

    if (ton == 5u) {
        for (uint32 i = 1u; i <= n && pos + 1u < cap; i++) {
            uint8 c = num_field[i];
            if (c >= 0x80u || c == 0x1Bu) continue;
            wchar w = gsm7_to_ucs2(c);
            if (w == 0x00D1u) w = 'N';
            else if (w == 0x00F1u) w = 'n';
            else if (w == 0x00C9u || w == 0x00E9u) w = 'e';
            else if (w > 0x7Eu) w = '?';
            if (w >= 0x20u) out[pos++] = (char)w;
        }
        while (pos > 0u && out[pos - 1u] == ' ') pos--;
        out[pos] = '\0';
        return;
    }

    if (ton == 1u && pos + 1u < cap) out[pos++] = '+';

    static const char bcd_tbl[16] = "0123456789*#abc\0";
    for (uint32 i = 1u; i <= n && pos + 1u < cap; i++) {
        uint8 b = num_field[i];
        uint8 lo = b & 0x0Fu;
        uint8 hi = (b >> 4) & 0x0Fu;
        if (lo == 0x0Fu) break;
        if (bcd_tbl[lo]) out[pos++] = bcd_tbl[lo];
        if (hi == 0x0Fu || pos + 1u >= cap) break;
        if (bcd_tbl[hi]) out[pos++] = bcd_tbl[hi];
    }
    out[pos] = '\0';
}

/* Normalize numbers for unified threading:
 * - Alphanumeric senders ("SUBE", "Movistar") -> uppercased trimmed string
 * - Short codes (<= 6 digits, e.g. "911", "4422") -> exact digits
 * - National / Argentina (+54 9 11 XXXX-XXXX == 011 XXXX-XXXX == 11XXXXXXXX) & intl ->
 *   canonical trailing 10 significant digits when len >= 10, else all stripped digits! */
void sms_v2_normalize_number(const char *raw, char *key_out, uint32 cap) {
    if (!key_out || !cap) return;
    key_out[0] = '\0';
    if (!raw || !raw[0]) {
        cstr_copy(key_out, "_UNKNOWN_", cap);
        return;
    }

    uint8 has_alpha = 0u;
    char digits[32];
    uint32 dlen = 0u;
    uint8 lead_plus = 0u;
    for (uint32 i = 0u; raw[i]; i++) {
        char c = raw[i];
        if (i == 0u && c == '+') {
            lead_plus = 1u;
        } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
            has_alpha = 1u;
            break;
        } else if (is_digit_char(c)) {
            if (dlen + 1u < sizeof(digits)) digits[dlen++] = c;
        }
    }

    if (has_alpha || dlen == 0u) {
        uint32 p = 0u;
        for (uint32 i = 0u; raw[i] && p + 1u < cap; i++) {
            if (raw[i] != ' ') key_out[p++] = to_upper_ascii(raw[i]);
        }
        key_out[p] = '\0';
        if (!key_out[0]) cstr_copy(key_out, "_UNKNOWN_", cap);
        return;
    }
    digits[dlen] = '\0';

    /* Strip leading international '00' or national trunk '0' */
    uint32 s = 0u;
    if (dlen > 8u && digits[0] == '0' && digits[1] == '0') {
        s = 2u;
        lead_plus = 1u;
    } else if (!lead_plus && dlen >= 8u && digits[0] == '0') {
        s = 1u;
    }

    char clean[32];
    uint32 plen = dlen - s;
    for (uint32 i = 0u; i < plen; i++) clean[i] = digits[s + i];
    clean[plen] = '\0';

    const char *p = clean;

    /* Argentina +54 9 <area+num> -> strip '54' and mobile '9' when >= 11 digits remain */
    if (plen >= 12u && p[0] == '5' && p[1] == '4') {
        p += 2;
        plen -= 2u;
        if (plen >= 11u && p[0] == '9') {
            p += 1;
            plen -= 1u;
        }
    } else if (plen == 12u) {
        /* Argentina local trunk '15' format (0 + area + 15 + subscriber = 12 digits after stripping '0') */
        uint32 drop_off = 0u;
        if (clean[0] == '1' && clean[1] == '1' && clean[2] == '1' && clean[3] == '5') drop_off = 2u;
        else if (clean[3] == '1' && clean[4] == '5') drop_off = 3u;
        else if (clean[4] == '1' && clean[5] == '5') drop_off = 4u;
        if (drop_off > 0u) {
            for (uint32 i = drop_off; i + 2u <= plen; i++) clean[i] = clean[i + 2u];
            plen -= 2u;
        }
    } else if (plen == 10u && p[0] == '1' && p[1] == '5') {
        /* Buenos Aires local mobile 15XXXXXXXX -> 11XXXXXXXX */
        clean[1] = '1';
    }

    /* Short service codes (<= 6 digits): preserve exact */
    if (plen <= 6u) {
        cstr_copy(key_out, p, cap);
        return;
    }

    /* Long phone numbers (>= 10 digits): trailing 10 digits unify formats cleanly */
    if (plen > 10u) {
        p += (plen - 10u);
        plen = 10u;
    }
    cstr_copy(key_out, p, cap);
}

uint8 sms_v2_is_alnum_sender(const char *raw) {
    if (!raw || !raw[0]) return 1u;
    uint8 has_digit = 0u;
    for (uint32 i = 0u; raw[i]; i++) {
        char c = raw[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) return 1u;
        if (c >= '0' && c <= '9') has_digit = 1u;
    }
    return has_digit ? 0u : 1u;
}

/* Resolve contact name cleanly via native Stock MMISMS_GetNameByNumber(ascii_num, ...) */
void sms_v2_lookup_contact_name(const char *raw_num, wchar *name_out, uint8 *len_out, uint8 max_wchars) {
    if (!name_out || !len_out) return;
    *len_out = 0u;
    name_out[0] = 0u;
    if (!raw_num || !raw_num[0]) return;

    wchar tmp[48];
    sdk_SCI_MEMCLR(tmp, sizeof(tmp));
    MMI_STRING_T res_str;
    res_str.wstr_ptr = tmp;
    res_str.wstr_len = 0u;
    if (sdk_GetPBName((const uint8 *)raw_num, &res_str, 44u) && res_str.wstr_len > 0u) {
        uint8 copy_n = (res_str.wstr_len < max_wchars) ? (uint8)res_str.wstr_len : (uint8)(max_wchars - 1u);
        sdk_SCI_MEMCPY(name_out, tmp, (uint32)copy_n * sizeof(wchar));
        name_out[copy_n] = 0u;
        *len_out = copy_n;
    }
}

void sms_v2_format_contact_snippet(const char *raw_num, wchar *out, uint16 cap) {
    if (!out || cap == 0u) return;
    out[0] = 0u;
    if (!raw_num || !raw_num[0]) return;

    wchar name[32];
    uint8 nlen = 0u;
    sms_v2_lookup_contact_name(raw_num, name, &nlen, 30u);

    uint16 pos = 0u;
    if (nlen > 0u) {
        for (uint16 i = 0u; i < nlen && pos + 1u < cap; i++) out[pos++] = name[i];
        if (pos + 2u < cap) { out[pos++] = ':'; out[pos++] = ' '; }
    }
    for (uint32 i = 0u; raw_num[i] && pos + 1u < cap; i++) {
        out[pos++] = (wchar)(uint8)raw_num[i];
    }
    out[pos] = 0u;
}

/* =========================================================================
 * GSM-7 / Extension Table & Live Segmentation Counter
 * ========================================================================= */
/* Alfabeto GSM 03.38 completo (tabla basica). 0x1B = escape a la tabla de extension. */
static const uint16 k_gsm7[128] = {
    0x0040,0x00A3,0x0024,0x00A5,0x00E8,0x00E9,0x00F9,0x00EC,0x00F2,0x00C7,0x000A,0x00D8,0x00F8,0x000D,0x00C5,0x00E5,
    0x0394,0x005F,0x03A6,0x0393,0x039B,0x03A9,0x03A0,0x03A8,0x03A3,0x0398,0x039E,0x0000,0x00C6,0x00E6,0x00DF,0x00C9,
    0x0020,0x0021,0x0022,0x0023,0x00A4,0x0025,0x0026,0x0027,0x0028,0x0029,0x002A,0x002B,0x002C,0x002D,0x002E,0x002F,
    0x0030,0x0031,0x0032,0x0033,0x0034,0x0035,0x0036,0x0037,0x0038,0x0039,0x003A,0x003B,0x003C,0x003D,0x003E,0x003F,
    0x00A1,0x0041,0x0042,0x0043,0x0044,0x0045,0x0046,0x0047,0x0048,0x0049,0x004A,0x004B,0x004C,0x004D,0x004E,0x004F,
    0x0050,0x0051,0x0052,0x0053,0x0054,0x0055,0x0056,0x0057,0x0058,0x0059,0x005A,0x00C4,0x00D6,0x00D1,0x00DC,0x00A7,
    0x00BF,0x0061,0x0062,0x0063,0x0064,0x0065,0x0066,0x0067,0x0068,0x0069,0x006A,0x006B,0x006C,0x006D,0x006E,0x006F,
    0x0070,0x0071,0x0072,0x0073,0x0074,0x0075,0x0076,0x0077,0x0078,0x0079,0x007A,0x00E4,0x00F6,0x00F1,0x00FC,0x00E0
};

static uint8 is_gsm7_basic(wchar ch) {
    if (ch >= 'a' && ch <= 'z') return 1u;
    if (ch == 0u) return 0u;
    for (uint32 i = 0u; i < 128u; i++) if (k_gsm7[i] == ch) return 1u;
    return 0u;
}

static uint8 is_gsm7_ext(wchar ch) {
    switch (ch) {
        case '^': case '{': case '}': case '\\': case '[':
        case '~': case ']': case '|': case 0x20AC: /* € */
            return 1u;
        default:
            return 0u;
    }
}

/* Modo "Reducido": lleva a GSM-7 lo que no entra (160 car. por SMS en vez de 70).
 * Unica fuente de verdad: la usan el contador y el envio, asi siempre coinciden. */
static wchar gsm_reduce(wchar c) {
    switch (c) {
        case 0x00E1: case 0x00E2: case 0x00E3: return 'a';
        case 0x00EA: case 0x00EB: return 'e';
        case 0x00ED: case 0x00EE: case 0x00EF: return 'i';
        case 0x00F3: case 0x00F4: case 0x00F5: return 'o';
        case 0x00FA: case 0x00FB: return 'u';
        case 0x00C0: case 0x00C1: case 0x00C2: case 0x00C3: return 'A';
        case 0x00C8: case 0x00CA: case 0x00CB: return 'E';
        case 0x00CC: case 0x00CD: case 0x00CE: case 0x00CF: return 'I';
        case 0x00D2: case 0x00D3: case 0x00D4: case 0x00D5: return 'O';
        case 0x00D9: case 0x00DA: case 0x00DB: return 'U';
        case 0x00E7: return 'c';
        case 0x2018: case 0x2019: case 0x00B4: case 0x0060: return '\'';
        case 0x201C: case 0x201D: case 0x00AB: case 0x00BB: return '"';
        case 0x2013: case 0x2014: case 0x2022: case 0x2212: return '-';
        case 0x2026: return '.';
        case 0x00A0: case 0x202F: case 0x0009: return ' ';
        default: return c;
    }
}

void sms_v2_normalize_gsm_reduced(wchar *text, uint16 len) {
    if (!text) return;
    for (uint16 i = 0u; i < len; i++) text[i] = gsm_reduce(text[i]);
}

/* Al juntar dos textos, hace falta un espacio en el medio */
uint8 sms_v2_needs_space(const wchar *dst, uint16 dst_len, const wchar *src, uint16 src_len) {
    if (dst_len == 0u || src_len == 0u) return 0u;
    wchar a = dst[dst_len - 1u];
    return (a != ' ' && a != '\n' && src[0] != ' ' && src[0] != '\n') ? 1u : 0u;
}

/* Agrega src al final de dst (con un espacio si hace falta) sin pasarse de cap.
 * Devuelve cuantos caracteres de src entraron, cortando en un espacio si no entra todo. */
uint16 sms_v2_append_text(wchar *dst, uint16 dst_len, uint16 cap, const wchar *src, uint16 src_len, uint8 add_space) {
    if (!dst || !src || src_len == 0u || cap == 0u || dst_len + 1u >= cap) return 0u;
    uint16 o = dst_len;
    if (add_space && sms_v2_needs_space(dst, o, src, src_len)) {
        if (o + 2u >= cap) return 0u;
        dst[o++] = ' ';
    }
    uint16 room = (uint16)(cap - 1u - o);
    uint16 take = src_len;
    if (take > room) {
        take = room;
        uint16 cut = take;
        while (cut > 0u && src[cut - 1u] != ' ' && src[cut] != ' ') cut--;
        if (cut > take / 2u) take = cut; /* no partir una palabra si se puede evitar */
    }
    for (uint16 i = 0u; i < take; i++) dst[o++] = src[i];
    dst[o] = 0u;
    return take;
}

void sms_v2_count_segments(const wchar *text, uint16 len, uint8 *is_ucs2_out,
                           uint16 *used_out, uint16 *limit_out, uint16 *parts_out, uint16 *rem_out) {
    SmsV2PersistNv *p = sms_v2_persist();
    uint8 force_full = (p->char_encoding == 1u) ? 1u : 0u;
    uint8 ucs2 = 0u;
    uint16 septets = 0u;

    for (uint16 i = 0u; i < len; i++) {
        wchar ch = text[i];
        if (!force_full) ch = gsm_reduce(ch); /* igual que al enviar */
        if (is_gsm7_basic(ch)) {
            septets++;
        } else if (is_gsm7_ext(ch)) {
            septets += 2u;
        } else {
            ucs2 = 1u;
            break;
        }
    }

    uint16 single_lim = ucs2 ? 70u : 160u;
    uint16 multi_lim  = ucs2 ? 67u : 153u;
    uint16 count      = ucs2 ? len : septets;
    uint16 parts, cur_lim, rem;

    if (count == 0u) {
        parts = 1u;
        cur_lim = single_lim;
        rem = single_lim;
    } else if (count <= single_lim) {
        parts = 1u;
        cur_lim = single_lim;
        rem = (uint16)(single_lim - count);
    } else {
        parts = (uint16)((count + multi_lim - 1u) / multi_lim);
        cur_lim = (uint16)(parts * multi_lim);
        rem = (uint16)(cur_lim - count);
    }

    if (is_ucs2_out) *is_ucs2_out = ucs2;
    if (used_out)    *used_out    = count;
    if (limit_out)   *limit_out   = cur_lim;
    if (parts_out)   *parts_out   = parts;
    if (rem_out)     *rem_out     = rem;
}

/* =========================================================================
 * Synchronous TPDU Text Decoder (GSM-7 & UCS-2 from ME NV record)
 * ========================================================================= */
static wchar gsm7_to_ucs2(uint8 code) {
    return k_gsm7[code & 0x7Fu];
}

static uint8 node_is_valid_sms(const MMISMS_STATE_T *st) {
    if (!st || ((uint32)st >> 28) != 8u) return 0u;
    return (STATE_BOX(st->flag) == 0u) ? 1u : 0u;
}

/* Siguiente de la misma sublista (+0x60), o PNULL */
static MMISMS_STATE_T *node_next(const MMISMS_STATE_T *cur) {
    MMISMS_STATE_T *n = cur ? cur->next_ptr : PNULL;
    return (n && ((uint32)n >> 28) == 8u) ? n : PNULL;
}

/* Mensaje idx de la bandeja, sabiendo el anterior. GetOrderByBox cuenta desde el principio cada vez:
 * recorrer 1500 asi costaba 1,1 millones de saltos por pasada. Solo se lo llama al empezar y al
 * pasar de una sublista a la otra (la entrada son dos: no leidos y leidos). */
static MMISMS_STATE_T *node_step(uint32 box, uint16 idx, const MMISMS_STATE_T *prev) {
    MMISMS_STATE_T *n = node_next(prev);
    return n ? n : sdk_GetOrderByBox(box, idx);
}


/* GetAddrByOrder (0x88388ffc) devuelve 0 y no escribe nada para remitentes alfanumericos
 * (SUBE, bancos, la operadora): en ese caso se lee la direccion del propio nodo. */
void sms_v2_node_addr(const MMISMS_STATE_T *cur, char *raw, uint32 cap) {
    if (!raw || cap == 0u) return;
    raw[0] = '\0';
    if (!cur) return;
    uint32 sim = 0u;
    if (sdk_GetAddrByOrder(cur, &sim, raw, cap - 1u) > 0u && raw[0]) {
        return;
    }
    if (cur->addr_raw[0] > 0u && cur->addr_raw[0] <= 20u) {
        sms_v2_bcd_to_ascii(&cur->addr_raw[1], cur->addr_raw[0], raw, cap);
    }
}

static void sms_v2_lookup_contact_node(const MMISMS_STATE_T *st, const char *raw_num, wchar *name_out, uint8 *len_out, uint8 max_wchars) {
    if (!name_out || !len_out || max_wchars == 0u) return;
    *len_out = 0u;
    name_out[0] = 0u;

    wchar tmp[48];
    sdk_SCI_MEMCLR(tmp, sizeof(tmp));
    MMI_STRING_T res_str;
    res_str.wstr_ptr = tmp;
    res_str.wstr_len = 0u;
    res_str._pad     = 0u;

    if (st && ((uint32)st >> 28) == 8u) {
        uint8 bcd_len = st->addr_raw[0];
        if (bcd_len > 0u && bcd_len <= 20u &&
            sdk_PB_GetNameByNumber(st->addr_raw, &res_str, 44u, 0u) &&
            res_str.wstr_len > 0u && res_str.wstr_len <= 44u) {
            uint8 copy_n = (res_str.wstr_len < max_wchars) ? (uint8)res_str.wstr_len : (uint8)(max_wchars - 1u);
            sdk_SCI_MEMCPY(name_out, tmp, (uint32)copy_n * sizeof(wchar));
            name_out[copy_n] = 0u;
            *len_out = copy_n;
            return;
        }
        res_str.wstr_len = 0u;
        sdk_GetPBName_Stock(st, &res_str, 44u);
        if (res_str.wstr_len > 0u && res_str.wstr_len <= 44u) {
            uint8 copy_n = (res_str.wstr_len < max_wchars) ? (uint8)res_str.wstr_len : (uint8)(max_wchars - 1u);
            sdk_SCI_MEMCPY(name_out, tmp, (uint32)copy_n * sizeof(wchar));
            name_out[copy_n] = 0u;
            *len_out = copy_n;
            return;
        }
    }
    sms_v2_lookup_contact_name(raw_num, name_out, len_out, max_wchars);
}

/* 3GPP 23.038: 0 = alfabeto GSM de 7 bits, 1 = 8 bits, 2 = UCS-2. Los avisos de casilla (0xC0..0xEF) y la
 * clase de mensaje (0xF0..) no siguen los bits 2-3 del caso general. */
static uint8 dcs_tipo(uint8 d) {
    if (d >= 0xF0u) return (d & 4u) ? 1u : 0u;
    if (d >= 0xC0u) return (d >= 0xE0u) ? 2u : 0u;
    uint8 a = (uint8)((d >> 2) & 3u);
    return (a == 3u) ? 0u : a;
}

static uint16 decode_me_nv_tpdu_text(const MMISMS_STATE_T *st, wchar *out, uint16 cap, uint8 *full_out) {
    if (full_out) *full_out = 0u;
    if (!st || !out || cap == 0u) return 0u;
    if (STATE_STORAGE(st->flag) == MN_SMS_STORAGE_ME && st->record_id < MMISMS_MAX_ME_NUM_V2) {
        MMISMS_NV_RECORD_T rec;
        if (sdk_NV_ReadSmsItem(st->record_id, &rec)) {
            /* Decode straight from stored TPDU at +0x12..+0xc0 */
            const uint8 *tpdu = &rec.raw[0x12];
            uint8 dcs = 0u; /* check MO vs MT layout */
            uint8 mti = tpdu[0] & 0x03u;
            uint8 udhi = (tpdu[0] >> 6) & 1u;
            uint32 pos = 1u;
            if (mti == 1u) pos++; /* TP-MR on MO SUBMIT */
            if (pos < 160u) {
                uint8 oa_digits = tpdu[pos++];
                uint8 oa_bytes = (uint8)((oa_digits + 1u) >> 1);
                pos += 1u + oa_bytes; /* TON/NPI + addr */
            }
            if (pos + 2u < 165u) {
                pos++; /* TP-PID */
                dcs = tpdu[pos++];
                if (mti == 0u) {
                    pos += 7u; /* TP-SCTS */
                } else if (mti == 1u) {
                    uint8 vpf = (tpdu[0] >> 3) & 3u;
                    if (vpf == 2u) pos += 1u;
                    else if (vpf == 1u || vpf == 3u) pos += 7u;
                }
            }
            if (pos < 170u) {
                uint8 udl = tpdu[pos++];
                const uint8 *ud = &tpdu[pos];
                uint16 max_avail = (uint16)(174u - pos);
                uint8 is_ucs2 = (dcs_tipo(dcs) == 2u) ? 1u : 0u;
                uint8 is_8bit = (dcs_tipo(dcs) == 1u) ? 1u : 0u;
                uint16 udh_bytes = 0u;
                if (udhi && max_avail > 0u) {
                    udh_bytes = (uint16)(ud[0] + 1u);
                    if (udh_bytes > max_avail) udh_bytes = 0u;
                }
                if (is_ucs2) {
                    uint16 start = udh_bytes;
                    uint16 n = 0u;
                    for (uint16 i = start; i + 1u < udl && i + 1u < max_avail && n + 1u < cap; i += 2u) {
                        out[n++] = (wchar)(((uint16)ud[i] << 8) | (uint16)ud[i + 1u]);
                    }
                    out[n] = 0u;
                    if (n > 0u) {
                        if (full_out) *full_out = 1u;
                        return n;
                    }
                } else if (is_8bit) {
                    uint16 n = 0u;
                    for (uint16 i = udh_bytes; i < udl && i < max_avail && n + 1u < cap; i++) {
                        out[n++] = (wchar)ud[i];
                    }
                    out[n] = 0u;
                    if (n > 0u) {
                        if (full_out) *full_out = 1u;
                        return n;
                    }
                } else {
                    /* Unpack 7-bit GSM packed bytes */
                    uint16 skip_septets = udh_bytes ? (uint16)(((udh_bytes * 8u) + 6u) / 7u) : 0u;
                    uint16 total_septets = udl;
                    if (total_septets > 160u) total_septets = 160u;
                    uint16 n = 0u;
                    uint8 esc = 0u;
                    for (uint16 s = skip_septets; s < total_septets && n + 1u < cap; s++) {
                        uint32 bit_off = (uint32)s * 7u;
                        uint32 b_idx   = bit_off >> 3;
                        uint32 b_sh    = bit_off & 7u;
                        if (b_idx >= max_avail) break;
                        uint16 raw_w = ud[b_idx];
                        if (b_idx + 1u < max_avail) raw_w |= (uint16)ud[b_idx + 1u] << 8;
                        uint8 c7 = (uint8)((raw_w >> b_sh) & 0x7Fu);
                        if (esc) {
                            esc = 0u;
                            wchar ew = (wchar)c7;
                            if (c7 == 0x65) ew = 0x20AC;
                            else if (c7 == 0x14) ew = '^';
                            else if (c7 == 0x28) ew = '{';
                            else if (c7 == 0x29) ew = '}';
                            else if (c7 == 0x2F) ew = '\\';
                            else if (c7 == 0x3C) ew = '[';
                            else if (c7 == 0x3D) ew = '~';
                            else if (c7 == 0x3E) ew = ']';
                            else if (c7 == 0x40) ew = '|';
                            out[n++] = ew;
                        } else if (c7 == 0x1Bu) {
                            esc = 1u;
                        } else {
                            out[n++] = gsm7_to_ucs2(c7);
                        }
                    }
                    out[n] = 0u;
                    if (n > 0u) {
                        if (full_out) *full_out = 1u;
                        return n;
                    }
                }
            }
        }
    }

    /* Fallback: 14-char preview embedded in MMISMS_STATE_T (+0x3a / +0x3c..+0x57) */
    uint16 plen = st->preview_len;
    if (plen > 14u) plen = 14u;
    if (plen >= cap) plen = (uint16)(cap - 1u);
    sdk_SCI_MEMCPY(out, st->preview, (uint32)plen * sizeof(wchar));
    out[plen] = 0u;
    return plen;
}

/* Accent/case-insensitive fold for search */
static wchar fold_search_char(wchar c) {
    if (c >= 'A' && c <= 'Z') return (wchar)(c + ('a' - 'A'));
    switch (c) {
        case 0x00C1: case 0x00E1: return 'a';
        case 0x00C9: case 0x00E9: return 'e';
        case 0x00CD: case 0x00ED: return 'i';
        case 0x00D3: case 0x00F3: return 'o';
        case 0x00DA: case 0x00FA: case 0x00DC: case 0x00FC: return 'u';
        case 0x00D1: return 0x00F1;
        default: return c;
    }
}

/* Case/accent-insensitive substring search in wstring */
static uint8 wstr_contains_ci(const wchar *hay, uint16 hlen, const wchar *needle, uint16 nlen) {
    if (nlen == 0u) return 1u;
    if (!hay || hlen < nlen) return 0u;
    for (uint16 i = 0u; i + nlen <= hlen; i++) {
        uint8 match = 1u;
        for (uint16 j = 0u; j < nlen; j++) {
            if (fold_search_char(hay[i + j]) != fold_search_char(needle[j])) {
                match = 0u;
                break;
            }
        }
        if (match) return 1u;
    }
    return 0u;
}

/* =========================================================================
 * Indice "1500 en hilo" (v3)
 * - Un solo recorrido de las 4 bandejas indexa TODOS los SMS (hasta 1760) en
 *   SmsV2Store (heap, ~75 KB, reservado una vez). Sin tope de 800 por bandeja.
 * - Conversaciones por hash FNV-1a de la clave normalizada (O(1) por SMS).
 * - Nombre de agenda y vista previa se resuelven en diferido (solo filas
 *   visibles o busqueda), asi reconstruir la lista no lee 1500 registros NV.
 * - El hilo abierto guarda la lista cronologica COMPLETA (enviados + recibidos
 *   intercalados) y decodifica solo una ventana de SMSV2_WIN_MSGS mensajes.
 * ========================================================================= */
static uint32 key_hash(const char *k) {
    uint32 h = 2166136261u;
    while (k && *k) {
        h ^= (uint8)*k++;
        h *= 16777619u;
    }
    return h;
}

SmsV2Store *sms_v2_store(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return PNULL;
    if (!rt->store) {
        SmsV2Store *st = (SmsV2Store *)sdk_SCI_ALLOCA((uint32)sizeof(SmsV2Store), __FILE__, __LINE__);
        if (!st) return PNULL;
        if (((uint32)st & 3u) != 0u) { /* SCTLR.A = 1: exigir alineacion de 4 */
            sdk_SCI_FREE(st, __FILE__, __LINE__);
            return PNULL;
        }
        sdk_SCI_MEMCLR(st, (uint32)sizeof(SmsV2Store));
        st->threads = (SmsV2ThreadSummary *)sdk_SCI_ALLOCA(SMSV2_THREADS_BYTES, __FILE__, __LINE__);
        if (!st->threads || ((uint32)st->threads & 3u) != 0u) {
            if (st->threads) sdk_SCI_FREE(st->threads, __FILE__, __LINE__);
            sdk_SCI_FREE(st, __FILE__, __LINE__);
            return PNULL;
        }
        sdk_SCI_MEMCLR(st->threads, SMSV2_THREADS_BYTES);
        rt->store      = st;
        rt->threads    = st->threads;
        rt->list_order = st->list_order;
    }
    return rt->store;
}

static int32 store_find_thread(const SmsV2Store *st, uint16 count, const char *key) {
    uint32 slot = key_hash(key) & (SMSV2_HASH_SLOTS - 1u);
    for (uint32 probe = 0u; probe < SMSV2_HASH_SLOTS; probe++) {
        uint16 v = st->hash[slot];
        if (v == 0u) return -1;
        if ((uint16)(v - 1u) < count && cstr_eq(st->threads[v - 1u].key, key)) return (int32)(v - 1u);
        slot = (slot + 1u) & (SMSV2_HASH_SLOTS - 1u);
    }
    return -1;
}

static int32 store_add_thread(SmsV2Runtime *rt, SmsV2Store *st, const char *key, const char *raw) {
    if (rt->thread_count >= SMSV2_MAX_THREADS) return -1;
    uint32 slot = key_hash(key) & (SMSV2_HASH_SLOTS - 1u);
    for (uint32 probe = 0u; probe < SMSV2_HASH_SLOTS; probe++) {
        if (st->hash[slot] == 0u) break;
        slot = (slot + 1u) & (SMSV2_HASH_SLOTS - 1u);
    }
    if (st->hash[slot] != 0u) return -1;

    uint16 tid = rt->thread_count++;
    SmsV2ThreadSummary *t = &st->threads[tid];
    /* Cache de nombre: si el mismo hilo ocupaba este lugar, conservar el nombre ya resuelto */
    uint8 same = cstr_eq(t->key, key);
    uint8 keep_name = (same && (t->lazy_flags & SMSV2_LAZY_NAME)) ? 1u : 0u;
    uint8 keep_prev = (same && (t->lazy_flags & SMSV2_LAZY_PREVIEW) && t->prev_node) ? 1u : 0u;
    wchar saved_name[32], saved_prev[30];
    uint8 saved_len = t->name_len;
    uint16 saved_plen = t->preview_len;
    MMISMS_STATE_T *saved_node = t->prev_node;
    uint32 saved_time = t->prev_time;
    sdk_SCI_MEMCPY(saved_name, t->name, sizeof(saved_name));
    sdk_SCI_MEMCPY(saved_prev, t->preview, sizeof(saved_prev));
    sdk_SCI_MEMCLR(t, sizeof(*t));
    cstr_copy(t->key, key, SMSV2_KEY_MAX);
    cstr_copy(t->raw_num, raw ? raw : "", SMSV2_NUM_MAX);
    if (keep_name) {
        sdk_SCI_MEMCPY(t->name, saved_name, sizeof(saved_name));
        t->name_len = saved_len;
        t->lazy_flags = SMSV2_LAZY_NAME;
    }
    if (keep_prev) {
        /* Se da por valida recien al final, si el ultimo mensaje sigue siendo el mismo */
        sdk_SCI_MEMCPY(t->preview, saved_prev, sizeof(saved_prev));
        t->preview_len = saved_plen;
        t->prev_node = saved_node;
        t->prev_time = saved_time;
    }
    st->hash[slot] = (uint16)(tid + 1u);
    return (int32)tid;
}

/* Resolver en diferido nombre de agenda y vista previa de una conversacion */
void sms_v2_thread_resolve(SmsV2ThreadSummary *t) {
    if (!t) return;
    if (!(t->lazy_flags & SMSV2_LAZY_NAME)) {
        if (!t->is_orphan_draft) {
            if (t->latest_node) {
                sms_v2_lookup_contact_node(t->latest_node, t->raw_num, t->name, &t->name_len, 30u);
            } else {
                sms_v2_lookup_contact_name(t->raw_num, t->name, &t->name_len, 30u);
            }
        }
        t->lazy_flags |= SMSV2_LAZY_NAME;
    }
    if (!(t->lazy_flags & SMSV2_LAZY_PREVIEW)) {
        if (t->latest_node && node_is_valid_sms(t->latest_node)) {
            uint8 full_ok = 0u;
            uint16 cp = decode_me_nv_tpdu_text(t->latest_node, t->preview, 30u, &full_ok); /* hasta 29 car. */
            (void)full_ok;
            if (cp > 28u) {
                /* Texto mas largo que la vista previa: cortar y marcar con "..." */
                cp = 25u;
                t->preview[cp++] = '.';
                t->preview[cp++] = '.';
                t->preview[cp++] = '.';
            }
            for (uint16 pi = 0u; pi < cp; pi++) {
                if (t->preview[pi] == '\r' || t->preview[pi] == '\n' || t->preview[pi] == '\t') t->preview[pi] = ' ';
            }
            t->preview[cp] = 0u;
            t->preview_len = cp;
            t->prev_node = t->latest_node;
            t->prev_time = t->last_time;
        }
        t->lazy_flags |= SMSV2_LAZY_PREVIEW;
    }
}

static uint8 thread_newer(const SmsV2ThreadSummary *a, const SmsV2ThreadSummary *b) {
    if (a->last_time != b->last_time) return (a->last_time > b->last_time) ? 1u : 0u;
    return (a->last_seq > b->last_seq) ? 1u : 0u;
}

static void store_set_draft_preview(SmsV2ThreadSummary *t, const SmsV2Draft *dr) {
    uint16 cp = (dr->text_len < 28u) ? dr->text_len : 28u;
    for (uint16 i = 0u; i < cp; i++) {
        wchar c = dr->text[i];
        t->preview[i] = (c == '\r' || c == '\n' || c == '\t') ? (wchar)' ' : c; /* un renglon, no un salto */
    }
    t->preview[cp] = 0u;
    t->preview_len = cp;
    t->prev_node = PNULL; /* no es el texto de un SMS: no reutilizar */
    t->lazy_flags |= SMSV2_LAZY_PREVIEW;
}

/* ---- Eleccion de las conversaciones mas recientes cuando no entran todas ---- */
#define SMSV2_PICK_SLOTS 2048u
typedef struct {
    uint32 *hash;     /* hash FNV del numero normalizado, por conversacion distinta */
    uint32 *last_t;   /* hora efectiva del ultimo mensaje */
    uint16 *last_s;   /* secuencia (desempate) */
    uint16 *slots;    /* tabla abierta: indice+1 */
    uint16 *order;    /* indices ordenados del mas nuevo al mas viejo */
    uint8  *allowed;
    uint16  n;
    uint16  dropped;
    void   *mem;
} SmsV2Pick;

/* Lee un nodo valido: numero crudo, clave normalizada, estado y hora efectiva */
static uint8 scan_node(MMISMS_STATE_T *cur, char *raw, char *key, uint8 *mo_mt, uint32 *eff_t, uint16 *seq) {
    if (!node_is_valid_sms(cur)) return 0u;
    uint32 flg = cur->flag;
    uint8 mm = (uint8)STATE_MO_MT(flg);
    if (mm < MMISMS_MT_NOT_READ || mm > MMISMS_MO_DRAFT) return 0u;
    sms_v2_node_addr(cur, raw, SMSV2_NUM_MAX);
    sms_v2_normalize_number(raw, key, SMSV2_KEY_MAX);
    *mo_mt = mm;
    *seq = 0u;
    *eff_t = (STATE_STORAGE(flg) == MN_SMS_STORAGE_ME)
             ? sms_v2_get_effective_time(cur->record_id, cur->time, seq)
             : cur->time;
    return 1u;
}

static int32 pick_find(const SmsV2Pick *p, uint32 h) {
    uint32 slot = h & (SMSV2_PICK_SLOTS - 1u);
    for (uint32 probe = 0u; probe < SMSV2_PICK_SLOTS; probe++) {
        uint16 v = p->slots[slot];
        if (v == 0u) return -(int32)slot - 1;
        if (p->hash[v - 1u] == h) return (int32)(v - 1u);
        slot = (slot + 1u) & (SMSV2_PICK_SLOTS - 1u);
    }
    return -(int32)SMSV2_PICK_SLOTS - 1;
}

static uint8 pick_allowed(const SmsV2Pick *p, const char *key) {
    int32 i = pick_find(p, key_hash(key));
    return (i >= 0 && p->allowed[i]) ? 1u : 0u;
}

static uint8 pick_newer(const SmsV2Pick *p, uint16 a, uint16 b) {
    if (p->last_t[a] != p->last_t[b]) return (p->last_t[a] > p->last_t[b]) ? 1u : 0u;
    return (p->last_s[a] > p->last_s[b]) ? 1u : 0u;
}

/* Devuelve 1 si hace falta filtrar (y deja p listo para consultar); 0 si entran todas
 * o si no hubo memoria (en ese caso se usa el orden de llegada, como antes). */
static uint8 pick_recent_threads(SmsV2Pick *p, uint16 limit) {
    sdk_SCI_MEMCLR(p, sizeof(*p));
    uint32 bytes = SMSV2_INDEX_MAX * (4u + 4u + 2u + 2u + 1u) + SMSV2_PICK_SLOTS * 2u + 8u;
    uint8 *mem = (uint8 *)sdk_SCI_ALLOCA(bytes, __FILE__, __LINE__);
    if (!mem) return 0u;
    if (((uint32)mem & 3u) != 0u) { sdk_SCI_FREE(mem, __FILE__, __LINE__); return 0u; }
    sdk_SCI_MEMCLR(mem, bytes);
    p->mem     = mem;
    p->hash    = (uint32 *)mem;
    p->last_t  = (uint32 *)(mem + SMSV2_INDEX_MAX * 4u);
    p->last_s  = (uint16 *)(mem + SMSV2_INDEX_MAX * 8u);
    p->order   = (uint16 *)(mem + SMSV2_INDEX_MAX * 10u);
    p->slots   = (uint16 *)(mem + SMSV2_INDEX_MAX * 12u);
    p->allowed = mem + SMSV2_INDEX_MAX * 12u + SMSV2_PICK_SLOTS * 2u;

    uint16 scanned = 0u;
    for (uint32 box = 1u; box <= 4u; box++) {
        MMISMS_STATE_T *cur = PNULL;
        uint16 cnt = sdk_GetBoxCount(box);
        for (uint16 idx = 0u; idx < cnt && scanned < SMSV2_INDEX_MAX; idx++) {
            cur = node_step(box, idx, cur);
            if (!cur) break;
            char raw[SMSV2_NUM_MAX];
            char key[SMSV2_KEY_MAX];
            uint8 mo_mt = 0u;
            uint16 seq = 0u;
            uint32 t = 0u;
            if (!scan_node(cur, raw, key, &mo_mt, &t, &seq)) continue;
            scanned++;
            uint32 h = key_hash(key);
            int32 i = pick_find(p, h);
            if (i >= 0) {
                if (t > p->last_t[i] || (t == p->last_t[i] && seq > p->last_s[i])) {
                    p->last_t[i] = t;
                    p->last_s[i] = seq;
                }
            } else if (i >= -(int32)SMSV2_PICK_SLOTS && p->n < SMSV2_INDEX_MAX) {
                uint16 n = p->n++;
                p->hash[n] = h;
                p->last_t[n] = t;
                p->last_s[n] = seq;
                p->slots[(uint32)(-i - 1)] = (uint16)(n + 1u);
            }
        }
    }
    if (p->n <= limit) {
        sdk_SCI_FREE(mem, __FILE__, __LINE__);
        p->mem = PNULL;
        return 0u;
    }
    for (uint16 i = 0u; i < p->n; i++) p->order[i] = i;
    for (uint16 gap = (uint16)(p->n / 2u); gap > 0u; gap = (uint16)(gap / 2u)) {
        for (uint16 i = gap; i < p->n; i++) {
            uint16 v = p->order[i];
            uint16 j = i;
            while (j >= gap && pick_newer(p, v, p->order[j - gap])) {
                p->order[j] = p->order[j - gap];
                j = (uint16)(j - gap);
            }
            p->order[j] = v;
        }
    }
    for (uint16 i = 0u; i < limit; i++) p->allowed[p->order[i]] = 1u;
    p->dropped = (uint16)(p->n - limit);
    return 1u;
}

static void pick_free(SmsV2Pick *p) {
    if (p->mem) sdk_SCI_FREE(p->mem, __FILE__, __LINE__);
    p->mem = PNULL;
}

void sms_v2_rebuild_threads(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    sms_v2_drafts_load();
    SmsV2Store *st = sms_v2_store();

    char old_key[SMSV2_KEY_MAX];
    old_key[0] = '\0';
    if (st && rt->list_sel >= 0 && rt->list_sel < (int16)rt->list_count) {
        cstr_copy(old_key, SMSV2_LT(rt, rt->list_sel).key, sizeof(old_key));
    }

    rt->thread_count = 0u;
    rt->list_count = 0u;
    rt->idx_count = 0u;
    rt->threads_dropped = 0u;
    if (!st) {
        rt->list_sel = -1;
        rt->list_scroll = 0;
        return;
    }
    sdk_SCI_MEMCLR(st->hash, sizeof(st->hash));

    /* 1. Borradores sin destinatario ("Sin destinatario") */
    for (uint32 d = 0u; d < SMSV2_MAX_DRAFTS; d++) {
        SmsV2Draft *orphan = &rt->drafts[d];
        if (!orphan->used || orphan->text_len == 0u || !sms_v2_is_orphan_key(orphan->key)) continue;
        int32 tid = store_add_thread(rt, st, orphan->key, "");
        if (tid >= 0) {
            SmsV2ThreadSummary *t = &st->threads[tid];
            t->is_orphan_draft = 1u;
            t->has_draft       = 1u;
            t->last_time       = orphan->updated_time;
            t->last_seq        = 0xFFFFu;
            t->lazy_flags     |= SMSV2_LAZY_NAME;
            store_set_draft_preview(t, orphan);
        }
    }

    /* 2. Un solo recorrido de las bandejas (1=entrada, 2=enviados, 3=fallidos, 4=borradores).
     *    Si hay mas conversaciones que lugares, una pasada previa elige las
     *    SMSV2_MAX_THREADS con el mensaje mas reciente (no las primeras que aparecen). */
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        SmsV2Pick pick;
        uint16 limit = (rt->thread_count < SMSV2_MAX_THREADS) ? (uint16)(SMSV2_MAX_THREADS - rt->thread_count) : 0u;
        uint8 filtering = pick_recent_threads(&pick, limit);
        if (filtering) rt->threads_dropped = pick.dropped;
        uint16 scanned = 0u;
        for (uint32 box = 1u; box <= 4u; box++) {
            MMISMS_STATE_T *cur = PNULL;
            uint16 cnt = sdk_GetBoxCount(box);
            for (uint16 idx = 0u; idx < cnt && scanned < SMSV2_INDEX_MAX; idx++) {
                cur = node_step(box, idx, cur);
                if (!cur) break;
                char raw[SMSV2_NUM_MAX];
                char key[SMSV2_KEY_MAX];
                uint8 mo_mt = 0u;
                uint16 seq = 0u;
                uint32 eff_t = 0u;
                if (!scan_node(cur, raw, key, &mo_mt, &eff_t, &seq)) continue;
                scanned++;
                if (filtering && !pick_allowed(&pick, key)) continue;
                uint32 flg = cur->flag;

                int32 tid = store_find_thread(st, rt->thread_count, key);
                if (tid < 0) tid = store_add_thread(rt, st, key, raw);
                if (tid < 0) {
                    if (!filtering) rt->threads_dropped++;
                    continue;
                }

                SmsV2IdxEnt *e = &st->idx[rt->idx_count++];
                e->node   = cur;
                e->time   = eff_t;
                e->seq    = seq;
                e->thread = (uint16)tid;
                e->rec_id = cur->record_id;
                e->mo_mt  = mo_mt;
                e->flags  = (uint8)((STATE_STORAGE(flg) & 3u) | ((STATE_DUAL_SYS(flg) & 1u) << 2));

                SmsV2ThreadSummary *t = &st->threads[tid];
                t->total_msgs++;
                if (mo_mt == MMISMS_MT_NOT_READ || mo_mt == MMISMS_MT_SR_NOT_READ) t->unread_cnt++;
                if (mo_mt == MMISMS_MO_SEND_FAIL) t->has_failed = 1u;
                if (mo_mt == MMISMS_MO_DRAFT) t->has_draft = 1u;

                if (!t->latest_node || eff_t > t->last_time || (eff_t == t->last_time && seq >= t->last_seq)) {
                    t->last_time   = eff_t;
                    t->last_seq    = seq;
                    t->last_sim    = (uint8)(STATE_DUAL_SYS(flg) & 1u);
                    t->last_mo_mt  = mo_mt;
                    t->latest_node = cur;
                    t->lazy_flags &= (uint8)~SMSV2_LAZY_PREVIEW;
                    if (raw[0]) cstr_copy(t->raw_num, raw, SMSV2_NUM_MAX);
                }
            }
        }
        pick_free(&pick);
        for (uint16 i = 0u; i < rt->thread_count; i++) {
            SmsV2ThreadSummary *t = &st->threads[i];
            if (t->prev_node && t->prev_node == t->latest_node && t->prev_time == t->last_time) {
                t->lazy_flags |= SMSV2_LAZY_PREVIEW;
            }
        }
    }

    /* 3. Borradores por conversacion */
    for (uint32 d = 0u; d < SMSV2_MAX_DRAFTS; d++) {
        SmsV2Draft *dr = &rt->drafts[d];
        if (!dr->used || dr->text_len == 0u || sms_v2_is_orphan_key(dr->key)) continue;
        int32 tid = store_find_thread(st, rt->thread_count, dr->key);
        if (tid < 0) tid = store_add_thread(rt, st, dr->key, dr->raw_num);
        if (tid < 0) { rt->threads_dropped++; continue; }
        SmsV2ThreadSummary *t = &st->threads[tid];
        t->has_draft = 1u;
        if (dr->updated_time >= t->last_time) {
            t->last_time = dr->updated_time;
            store_set_draft_preview(t, dr);
        }
    }

    /* 4. Lista visible: filtro de busqueda (resuelve en diferido solo si hay busqueda) */
    for (uint16 i = 0u; i < rt->thread_count; i++) {
        SmsV2ThreadSummary *t = &st->threads[i];
        if (rt->search_mode && rt->search_len > 0u) {
            sms_v2_thread_resolve(t);
            wchar wnum[SMSV2_NUM_MAX];
            uint16 wnlen = sms_v2_ascii_to_wstr(t->raw_num, wnum, SMSV2_NUM_MAX);
            if (!wstr_contains_ci(t->name, t->name_len, rt->search_query, rt->search_len) &&
                !wstr_contains_ci(t->preview, t->preview_len, rt->search_query, rt->search_len) &&
                !wstr_contains_ci(wnum, wnlen, rt->search_query, rt->search_len)) {
                continue;
            }
        }
        /* 5. Insercion ordenada (mas reciente primero) sobre indices de 2 B, sin copiar structs */
        uint16 pos = rt->list_count;
        while (pos > 0u && thread_newer(t, &st->threads[st->list_order[pos - 1u]])) {
            st->list_order[pos] = st->list_order[pos - 1u];
            pos--;
        }
        st->list_order[pos] = i;
        rt->list_count++;
    }

    /* Restaurar cursor por clave */
    if (old_key[0]) {
        for (uint16 i = 0u; i < rt->list_count; i++) {
            if (cstr_eq(SMSV2_LT(rt, i).key, old_key)) { rt->list_sel = (int16)i; break; }
        }
    }
    if (rt->list_sel >= (int16)rt->list_count) rt->list_sel = (int16)rt->list_count - 1;
    int16 min_sel = rt->multi_del_mode ? 0 : -1;
    if (rt->list_sel < min_sel) rt->list_sel = min_sel;
    if (rt->list_count == 0u) {
        rt->list_sel = -1;
        rt->list_scroll = 0;
    } else if (rt->list_scroll >= (int16)rt->list_count) {
        rt->list_scroll = (int16)rt->list_count - 1;
    }
}

/* =========================================================================
 * Hilo abierto: lista cronologica completa + ventana decodificada
 * ========================================================================= */
static uint8 idx_before(const SmsV2IdxEnt *a, const SmsV2IdxEnt *b) {
    if (a->time != b->time) return (a->time < b->time) ? 1u : 0u;
    if (a->seq != b->seq) return (a->seq < b->seq) ? 1u : 0u;
    return (a->rec_id < b->rec_id) ? 1u : 0u;
}

/* Shell sort sin memoria extra: O(n^1.3) para 1500 SMS, 0 B de heap */
static void sort_thread_msgs(SmsV2Store *st, uint16 n) {
    static const uint16 gaps[] = { 701u, 301u, 132u, 57u, 23u, 10u, 4u, 1u };
    for (uint32 g = 0u; g < sizeof(gaps) / sizeof(gaps[0]); g++) {
        uint16 gap = gaps[g];
        for (uint16 i = gap; i < n; i++) {
            uint16 v = st->thread_msgs[i];
            uint16 j = i;
            while (j >= gap && idx_before(&st->idx[v], &st->idx[st->thread_msgs[j - gap]])) {
                st->thread_msgs[j] = st->thread_msgs[j - gap];
                j = (uint16)(j - gap);
            }
            st->thread_msgs[j] = v;
        }
    }
}

static uint8 same_day(uint32 a, uint32 b) {
    return (a / 86400u) == (b / 86400u) ? 1u : 0u;
}

#define LARGO_GRUPO 6u /* Stock encadena de a 6 partes */

/* A un mensaje largo recibido le falta una parte (no llego, o todavia no): decirlo donde falta, en vez de pegar
 * lo de antes con lo de despues como si nada. */
static uint16 poner_falta(wchar *out, uint16 n, uint16 cap) {
    static const char aviso[] = "[falta una parte]";
    if ((uint32)n + sizeof(aviso) + 2u >= cap) return n;
    if (n > 0u) out[n++] = ' ';
    for (uint8 i = 0u; aviso[i]; i++) out[n++] = (wchar)(uint8)aviso[i];
    out[n++] = ' ';
    out[n] = 0u;
    return n;
}

static void decode_msg_from_idx(SmsV2Runtime *rt, SmsV2Msg *m, const SmsV2IdxEnt *e) {
    MMISMS_STATE_T *cur = e->node;
    sdk_SCI_MEMCLR(m, sizeof(*m));
    m->record_id   = e->rec_id;
    m->storage     = (uint8)(e->flags & 3u);
    m->dual_sys    = (uint8)((e->flags >> 2) & 1u);
    m->mo_mt       = e->mo_mt;
    m->is_outgoing = MMISMS_ES_MIO(e->mo_mt) ? 1u : 0u;
    m->native_flag = cur ? cur->flag : 0u;
    m->node_ptr    = cur;
    m->time        = e->time;
    m->seq         = e->seq;
    if (e->mo_mt == MMISMS_MO_SEND_FAIL) m->status = 3u;
    else if (e->mo_mt == MMISMS_MO_DRAFT) m->status = 4u;
    else m->status = 0u;
    if (!cur) return;

    sms_v2_node_addr(cur, m->raw_num, SMSV2_NUM_MAX);
    if (!rt->cur_raw_num[0] && m->raw_num[0]) cstr_copy(rt->cur_raw_num, m->raw_num, SMSV2_NUM_MAX);

    uint16 total_len = 0u;
    uint8 max = cur->longsms_max, uno = cur->longsms_cur;
    uint8 largo = (STATE_LARGO(cur->flag) && max > 1u && uno >= 1u && uno <= max) ? 1u : 0u;
    uint8 espera = largo ? (uint8)(((uno - 1u) / LARGO_GRUPO) * LARGO_GRUPO + 1u) : 1u;
    uint8 fin = (largo && (uint32)espera + LARGO_GRUPO - 1u < max) ? (uint8)(espera + LARGO_GRUPO - 1u) : max;
    if (m->is_outgoing) largo = 0u; /* lo que sale esta entero en el telefono; mientras se manda va de a una */
    m->part_count = (max > 1u && STATE_LARGO(cur->flag)) ? max : 1u;
    m->body_full = 1u;
    MMISMS_STATE_T *part = cur;
    uint8 pguard = 0u;
    while (part && ((uint32)part >> 28) == 8u && pguard++ < 12u && total_len + 4u < SMSV2_BODY_CHARS) {
        if (largo && part->longsms_cur > espera) total_len = poner_falta(m->body, total_len, SMSV2_BODY_CHARS);
        espera = (uint8)(part->longsms_cur + 1u);
        uint8 pfull = 0u;
        uint16 add = decode_me_nv_tpdu_text(part, &m->body[total_len],
                                            (uint16)(SMSV2_BODY_CHARS - total_len), &pfull);
        total_len = (uint16)(total_len + add);
        if (!pfull) m->body_full = 0u;
        part = part->longsms_next;
    }
    if (largo && !part && espera <= fin) total_len = poner_falta(m->body, total_len, SMSV2_BODY_CHARS);
    while (total_len > 0u && m->body[total_len - 1u] == ' ') total_len--;
    if (total_len + 4u >= SMSV2_BODY_CHARS && (part || total_len + 1u >= SMSV2_BODY_CHARS)) {
        /* Mas largo que lo que entra en pantalla: avisar en vez de cortar en silencio */
        total_len = SMSV2_BODY_CHARS - 4u;
        m->body[total_len++] = '.';
        m->body[total_len++] = '.';
        m->body[total_len++] = '.';
    }
    m->body_len = total_len;
    m->body[total_len] = 0u;
}

static MMISMS_STATE_T *newest_me_in_box(uint32 box);
static void append_sending_bubble(SmsV2Runtime *rt);

static void load_window(SmsV2Runtime *rt, uint16 start) {
    SmsV2Store *st = rt->store;
    rt->msg_count = 0u;
    rt->async_loading = 0u;
    rt->async_body_idx = 0xFFFFu;
    rt->async_node = PNULL;
    if (!st || rt->tmsg_count == 0u) {
        rt->win_start = 0u;
        return;
    }
    if (start + SMSV2_WIN_MSGS > rt->tmsg_count) {
        start = (rt->tmsg_count > SMSV2_WIN_MSGS) ? (uint16)(rt->tmsg_count - SMSV2_WIN_MSGS) : 0u;
    }
    rt->win_start = start;
    for (uint16 k = 0u; k < SMSV2_WIN_MSGS && (uint16)(start + k) < rt->tmsg_count; k++) {
        uint16 pos = (uint16)(start + k);
        const SmsV2IdxEnt *e = &st->idx[st->thread_msgs[pos]];
        SmsV2Msg *m = &rt->msgs[rt->msg_count++];
        decode_msg_from_idx(rt, m, e);
        m->day_break = (pos == 0u) ? 1u : (same_day(st->idx[st->thread_msgs[pos - 1u]].time, e->time) ? 0u : 1u);
    }
}

/* Identidad de un mensaje. El puntero al nodo no sirve: Stock lo mueve al marcarlo leido. 0 = ninguno */
uint32 sms_v2_msg_id(const SmsV2Msg *m) {
    return (m && m->node_ptr) ? (0x80000000u | ((uint32)(m->dual_sys & 1u) << 20) | ((uint32)m->storage << 16) | m->record_id) : 0u;
}

void sms_v2_load_thread_anchor(const char *key, const char *raw_num, uint32 anchor) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !key) return;

    if (key != rt->cur_key) cstr_copy(rt->cur_key, key, SMSV2_KEY_MAX);
    if (raw_num != rt->cur_raw_num) cstr_copy(rt->cur_raw_num, raw_num ? raw_num : "", SMSV2_NUM_MAX);
    rt->msg_count = 0u;
    rt->tmsg_count = 0u;
    rt->win_start = 0u;
    rt->cur_thread_id = 0xFFFFu;
    rt->async_loading = 0u;
    rt->async_body_idx = 0xFFFFu;
    rt->async_node = PNULL;
    sms_v2_lookup_contact_name(rt->cur_raw_num, rt->cur_name, &rt->cur_name_len, 30u);

    rt->multi_del_mode = 0u;   /* rearmar el indice borra las marcas: salir de ese modo */
    sms_v2_rebuild_threads();  /* indice fresco (incluye SMS recien llegados/enviados) */
    SmsV2Store *st = rt->store;
    if (!st) return;
    int32 tid = store_find_thread(st, rt->thread_count, rt->cur_key);
    if (tid < 0) return;
    rt->cur_thread_id = (uint16)tid;

    uint16 n = 0u;
    for (uint16 i = 0u; i < rt->idx_count; i++) {
        if (st->idx[i].thread == (uint16)tid) st->thread_msgs[n++] = i;
    }
    sort_thread_msgs(st, n);
    rt->tmsg_count = n;
    if (rt->cur_name_len == 0u && n > 0u) {
        const SmsV2IdxEnt *last = &st->idx[st->thread_msgs[n - 1u]];
        if (last->node) sms_v2_lookup_contact_node(last->node, rt->cur_raw_num, rt->cur_name, &rt->cur_name_len, 30u);
    }

    /* Ventana: la mas nueva, o la que contiene el mensaje ancla (al refrescar mientras se lee historial) */
    uint16 start = (n > SMSV2_WIN_MSGS) ? (uint16)(n - SMSV2_WIN_MSGS) : 0u;
    if (anchor) {
        for (uint16 p = 0u; p < n; p++) {
            const SmsV2IdxEnt *e = &st->idx[st->thread_msgs[p]];
            if ((0x80000000u | ((uint32)((e->flags >> 2) & 1u) << 20) | ((uint32)(e->flags & 3u) << 16) | e->rec_id) == anchor) {
                start = (p >= SMSV2_WIN_MSGS / 2u) ? (uint16)(p - SMSV2_WIN_MSGS / 2u) : 0u;
                break;
            }
        }
    }
    load_window(rt, start);
    if (rt->send_in_progress) {
        MMISMS_STATE_T *h = newest_me_in_box(2u);
        if (h == rt->sent_head[0] && (!h || (h->time == rt->sent_head_time[0] && h->record_id == rt->sent_head_rec[0]))) {
            append_sending_bubble(rt); /* entro un SMS mientras se enviaba: no perder la burbuja */
        }
    }
}

void sms_v2_load_thread(const char *key, const char *raw_num) {
    sms_v2_load_thread_anchor(key, raw_num, 0u);
}

/* Paginacion: dir < 0 = mensajes anteriores, dir > 0 = posteriores.
 * Devuelve cuanto se corrio el indice de cada mensaje de la ventana (0 = no se movio). */
int16 sms_v2_thread_page(int8 dir) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !rt->store || rt->tmsg_count <= SMSV2_WIN_MSGS) return 0;
    uint16 old = rt->win_start;
    uint16 ns = old;
    if (dir < 0) {
        if (old == 0u) return 0;
        ns = (old > SMSV2_PAGE_MSGS) ? (uint16)(old - SMSV2_PAGE_MSGS) : 0u;
    } else {
        uint16 max_start = (uint16)(rt->tmsg_count - SMSV2_WIN_MSGS);
        if (old >= max_start) return 0;
        ns = (uint16)(old + SMSV2_PAGE_MSGS);
        if (ns > max_start) ns = max_start;
    }
    load_window(rt, ns);
    return (int16)((int32)old - (int32)rt->win_start);
}

/* =========================================================================
 * Mark Conversation Read / Unread + System Unread Counter Sync
 * ========================================================================= */
static void sync_system_unread_counters(void) {
    uint16 s0 = 0u, s1 = 0u;
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        MMISMS_STATE_T *cur = PNULL;
        uint16 cnt = sdk_GetBoxCount(1u);
        if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
        for (uint16 idx = 0u; idx < cnt; idx++) {
            cur = node_step(1u, idx, cur);
            if (!cur) break;
            if (!node_is_valid_sms(cur)) continue;
            uint8 mo_mt = (uint8)STATE_MO_MT(cur->flag);
            if (mo_mt == MMISMS_MT_NOT_READ || mo_mt == MMISMS_MT_SR_NOT_READ) {
                uint8 sim = (uint8)(STATE_DUAL_SYS(cur->flag) & 1u);
                if (sim == 0u) s0++;
                else s1++;
            }
        }
    }
    MMISMS_UNREAD_MT_SIM(0) = s0;
    MMISMS_UNREAD_MT_SIM(1) = s1;
    MMISMS_UNREAD_MT_ALL    = (uint16)(s0 + s1);
    sdk_UpdateSmsIcon(0u);
}

/* --- Cambios de a muchos --------------------------------------------------------------------------
 * Cada cambio de estado deja una confirmacion en la cola de la tarea de pantalla (500 lugares). Esa
 * cola no se vacia mientras nosotros trabajamos: con cientos de mensajes seguidos se llena y el
 * telefono se reinicia. Por eso: hasta JOB_SYNC de una vez, y si hay mas, tandas con un timer. */
#define JOB_SYNC     40u   /* partes que se hacen en el momento */
#define JOB_VENTANA  40u   /* confirmaciones pendientes como maximo mientras corre un trabajo */
#define MSG_PARTES   16u

static uint8 node_parts(MMISMS_STATE_T *cur, MMISMS_STATE_T **out) {
    uint8 n = 0u;
    while (cur && ((uint32)cur >> 28) == 8u && n < MSG_PARTES) { out[n++] = cur; cur = cur->longsms_next; }
    return n;
}

static void ask_status(const MMISMS_STATE_T *seg, uint32 st) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (rt) rt->cnf_pend++;
    (void)sdk_MNSMS_UpdateSmsStatus((uint8)(STATE_DUAL_SYS(seg->flag) & 1u), (uint8)STATE_STORAGE(seg->flag), seg->record_id, st);
}

void sms_v2_on_status_cnf(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (rt && rt->cnf_pend > 0u) rt->cnf_pend--;
}

/* Marca un mensaje (todas sus partes) como leido / no leido, igual que Stock (0x88b3db48): copia del
 * nodo con el estado nuevo y ChangeOrder. Cambiar solo el estado dejaba el nodo en la sublista de no
 * leidos con estado "leido", y la siguiente vez que Stock lo sacaba pisaba la cabeza de la otra.
 * El nodo cambia de lugar: despues de esto no se puede usar cur. Devuelve las partes cambiadas. */
static uint16 set_node_read_state(MMISMS_STATE_T *cur, uint8 mark_read) {
    MMISMS_STATE_T *seg[MSG_PARTES];
    uint8 n = node_parts(cur, seg);
    uint8  nuevo[MSG_PARTES];
    uint16 rec[MSG_PARTES], done = 0u;
    /* Primero el pedido de todas las partes: si al mensaje le falta alguna, Stock mueve las demas junto con la
     * primera (0x88b3cac0) y despues seg[i] ya es otra cosa. */
    for (uint8 i = 0u; i < n; i++) {
        uint8 smt = (uint8)STATE_MO_MT(seg[i]->flag), nw = 0u;
        if (mark_read) {
            if (smt == MMISMS_MT_NOT_READ) nw = MMISMS_MT_HAVE_READ;
            else if (smt == MMISMS_MT_SR_NOT_READ) nw = MMISMS_MT_SR_HAVE_READ;
        } else {
            if (smt == MMISMS_MT_HAVE_READ) nw = MMISMS_MT_NOT_READ;
            else if (smt == MMISMS_MT_SR_HAVE_READ) nw = MMISMS_MT_SR_NOT_READ;
        }
        nuevo[i] = nw;
        rec[i] = seg[i]->record_id;
        if (!nw) continue;
        ask_status(seg[i], (smt == MMISMS_MT_NOT_READ) ? MN_SMS_MT_READED : (smt == MMISMS_MT_HAVE_READ) ? MN_SMS_MT_TO_BE_READ
                           : mark_read ? MN_SMS_SR_READED : MN_SMS_SR_TO_BE_READ);
        done++;
    }
    for (uint8 i = 0u; i < n; i++) {
        /* El lugar puede estar libre (en cero) o tener ya la parte movida, con el estado nuevo */
        if (!nuevo[i] || seg[i]->record_id != rec[i] || !STATE_STORAGE(seg[i]->flag) || (uint8)STATE_MO_MT(seg[i]->flag) == nuevo[i]) continue;
        MMISMS_STATE_T copy;
        sdk_SCI_MEMCPY(&copy, seg[i], sizeof(copy));
        copy.flag = STATE_SET_MO_MT(copy.flag, nuevo[i]) & ~0x20100u; /* Stock limpia los mismos dos bits */
        (void)sdk_ChangeOrder(seg[i], &copy);
    }
    return done;
}

static uint8 node_is_unread(const MMISMS_STATE_T *cur) {
    uint8 m = (uint8)STATE_MO_MT(cur->flag);
    return (m == MMISMS_MT_NOT_READ || m == MMISMS_MT_SR_NOT_READ) ? 1u : 0u;
}

static uint8 node_in_keys(const MMISMS_STATE_T *cur, char (*keys)[SMSV2_KEY_MAX], uint16 nkeys) {
    char raw[SMSV2_NUM_MAX], k[SMSV2_KEY_MAX];
    sms_v2_node_addr(cur, raw, sizeof(raw));
    sms_v2_normalize_number(raw, k, sizeof(k));
    for (uint16 i = 0u; i < nkeys; i++) if (cstr_eq(k, keys[i])) return 1u;
    return 0u;
}

static uint8 node_is_kept(MMISMS_STATE_T *cur) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !rt->keep_n || STATE_STORAGE(cur->flag) != MN_SMS_STORAGE_ME) return 0u;
    MMISMS_STATE_T *seg[MSG_PARTES];
    uint8 n = node_parts(cur, seg);
    for (uint8 i = 0u; i < n; i++)
        for (uint8 j = 0u; j < rt->keep_n; j++) if (rt->keep_rec[j] == seg[i]->record_id) return 1u;
    return 0u;
}

/* Marca como leidos los no leidos de esas conversaciones, hasta 'max' partes. *left = 1 si quedan. */
static uint16 read_some(char (*keys)[SMSV2_KEY_MAX], uint16 nkeys, uint16 max, uint8 *left) {
    uint16 done = 0u;
    *left = 0u;
    if (!sdk_SMS_IsInit() && !sdk_SMS_IsOrderReady()) return 0u;
    MMISMS_STATE_T *cur = PNULL, *next = PNULL;
    SmsV2Runtime *rt = sms_v2_rt();
    uint8 llegan = (rt && rt->job_kind == JOB_READ) ? 1u : 0u; /* los que entran mientras se marca nadie los vio */
    uint16 cnt = sdk_GetBoxCount(1u);
    if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
    for (uint16 idx = 0u, seen = 0u; seen < cnt; seen++) {
        cur = next ? next : sdk_GetOrderByBox(1u, idx);
        next = PNULL;
        if (!cur || !node_is_unread(cur)) break; /* los no leidos van primero */
        MMISMS_STATE_T *nx = node_next(cur);
        if (!node_is_valid_sms(cur) || !node_in_keys(cur, keys, nkeys) || (llegan && node_is_kept(cur))) { idx++; next = nx; continue; }
        if (done >= max) { *left = 1u; break; }
        done = (uint16)(done + set_node_read_state(cur, 1u)); /* sale de esta sublista: idx no avanza */
        next = nx;
    }
    return done;
}

/* "No leido" marca solo el ultimo recibido (antes marcaba los 300 del hilo y el contador del
 * telefono quedaba en 300). */
void sms_v2_mark_thread_unread(const char *key) {
    if (!key || !key[0]) return;
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        MMISMS_STATE_T *newest = PNULL, *cur = PNULL;
        uint32 newest_t = 0u;
        uint16 newest_seq = 0u;
        uint16 cnt = sdk_GetBoxCount(1u);
        if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
        for (uint16 idx = 0u; idx < cnt; idx++) {
            cur = node_step(1u, idx, cur);
            if (!cur) break;
            if (!node_is_valid_sms(cur)) continue;
            uint8 mo_mt = (uint8)STATE_MO_MT(cur->flag);
            if (mo_mt < MMISMS_MT_NOT_READ || mo_mt > MMISMS_MT_SR_HAVE_READ) continue;
            char raw[SMSV2_NUM_MAX], k[SMSV2_KEY_MAX];
            sms_v2_node_addr(cur, raw, sizeof(raw));
            sms_v2_normalize_number(raw, k, sizeof(k));
            if (!cstr_eq(k, key)) continue;
            uint16 seq = 0u;
            uint32 t = (STATE_STORAGE(cur->flag) == MN_SMS_STORAGE_ME)
                       ? sms_v2_get_effective_time(cur->record_id, cur->time, &seq) : cur->time;
            if (!newest || t > newest_t || (t == newest_t && seq >= newest_seq)) {
                newest = cur;
                newest_t = t;
                newest_seq = seq;
            }
        }
        if (newest) (void)set_node_read_state(newest, 0u);
    }
    sync_system_unread_counters();
}

uint8 sms_v2_mark_thread_read(const char *key) {
    char k[1][SMSV2_KEY_MAX];
    uint8 left = 0u;
    if (!key || !key[0]) return 0u;
    cstr_copy(k[0], key, SMSV2_KEY_MAX);
    if (read_some(k, 1u, JOB_SYNC, &left) > 0u) sync_system_unread_counters();
    return left;
}

/* Suelta en el almacenamiento y saca de la lista un mensaje con todas sus partes. Antes solo se
 * cambiaba el estado: el nodo quedaba en la lista de Stock, y al juntar 1760 entre vivos y borrados
 * los SMS nuevos se guardaban pero no aparecian hasta reiniciar. Devuelve las partes borradas. */
static uint16 free_node_chain(MMISMS_STATE_T *cur) {
    MMISMS_STATE_T *seg[MSG_PARTES];
    uint8 n = node_parts(cur, seg);
    SmsV2Runtime *rt = sms_v2_rt();
    for (uint8 i = 0u; i < n; i++) {
        uint16 rid = seg[i]->record_id;
        uint8 st = (uint8)STATE_STORAGE(seg[i]->flag);
        ask_status(seg[i], MN_SMS_FREE_SPACE);
        (void)sdk_UnlinkOrder(seg[i]);
        if (st == MN_SMS_STORAGE_ME && rid < MMISMS_MAX_ME_NUM_V2) {
            if (sms_v2_get_lock_nv8(rid)) sms_v2_set_lock_nv8(rid, 0u); /* no gastar flash si ya estaba en 0 */
            if (rt) rt->rtc_me[rid].valid = 0u; /* el rec_id puede reutilizarse */
        }
    }
    return n;
}

/* Borra mensajes de esas conversaciones, hasta 'max' partes (max = 0: solo contar). */
static uint16 delete_some(char (*keys)[SMSV2_KEY_MAX], uint16 nkeys, uint16 max, uint8 *left) {
    uint16 done = 0u;
    *left = 0u;
    if (!sdk_SMS_IsInit() && !sdk_SMS_IsOrderReady()) return 0u;
    for (uint32 box = 1u; box <= 4u; box++) {
        MMISMS_STATE_T *cur = PNULL, *next = PNULL;
        uint16 cnt = sdk_GetBoxCount(box);
        if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
        for (uint16 idx = 0u, seen = 0u; seen < cnt; seen++) {
            cur = next ? next : sdk_GetOrderByBox(box, idx);
            next = PNULL;
            if (!cur) break;
            MMISMS_STATE_T *nx = node_next(cur);
            if (!node_is_valid_sms(cur) || !node_in_keys(cur, keys, nkeys) || node_is_kept(cur)) { idx++; next = nx; continue; }
            if (max == 0u) {
                MMISMS_STATE_T *seg[MSG_PARTES];
                done = (uint16)(done + node_parts(cur, seg));
                idx++; next = nx;
                continue;
            }
            if (done >= max) { *left = 1u; return done; }
            done = (uint16)(done + free_node_chain(cur)); /* el siguiente ocupa este lugar: idx no avanza */
            next = nx;
        }
    }
    return done;
}

void sms_v2_delete_message(uint16 rec_id, uint8 storage, uint8 dual_sys) {
    uint8 found = 0u;
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        for (uint32 box = 1u; box <= 4u && !found; box++) {
            MMISMS_STATE_T *cur = PNULL;
            uint16 cnt = sdk_GetBoxCount(box);
            if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
            for (uint16 idx = 0u; idx < cnt; idx++) {
                cur = node_step(box, idx, cur);
                if (!cur) break;
                if (!node_is_valid_sms(cur)) continue;
                if (cur->record_id != rec_id || STATE_STORAGE(cur->flag) != storage) continue;
                /* En la SIM el indice se repite: el registro 5 existe en la SIM 1 y en la SIM 2 */
                if (storage != MN_SMS_STORAGE_ME && (STATE_DUAL_SYS(cur->flag) & 1u) != (uint32)(dual_sys & 1u)) continue;
                (void)free_node_chain(cur);
                found = 1u;
                break;
            }
        }
    }
    /* Si no esta en la lista ya lo borro otro, y ese numero de registro puede ser de un SMS nuevo:
     * no se toca el almacenamiento (antes se borraba igual). */
    if (found) sync_system_unread_counters();
}

/* Empieza un trabajo sobre 'n' conversaciones. Si es chico lo termina aca y devuelve 0; si no, deja
 * el resto para sms_v2_job_step y devuelve 1 (la pantalla abre DLG_BUSY). keys pasa a ser del trabajo. */
static uint8 job_start(SmsV2Runtime *rt, uint8 kind, char (*keys)[SMSV2_KEY_MAX], uint16 n) {
    uint8 left = 0u;
    sms_v2_job_end();
    if (kind == JOB_READ) rt->keep_n = 0u;
    uint16 total = (kind == JOB_DELETE) ? delete_some(keys, n, 0u, &left) : 0u;
    uint16 done = (kind == JOB_DELETE) ? delete_some(keys, n, JOB_SYNC, &left) : read_some(keys, n, JOB_SYNC, &left);
    sync_system_unread_counters();
    if (!left) return 0u;
    rt->job_kind  = kind;
    rt->job_keys  = keys;
    rt->job_nkeys = n;
    rt->job_done  = done;
    rt->job_total = total;
    rt->job_quiet = 0u;
    return 1u;
}

void sms_v2_job_end(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    if (rt->job_keys) sdk_SCI_FREE(rt->job_keys, __FILE__, __LINE__);
    rt->job_keys  = PNULL;
    rt->job_nkeys = 0u;
    rt->job_kind  = JOB_NONE;
}

/* Una tanda: solo pide cambios nuevos cuando Stock ya confirmo los anteriores */
uint8 sms_v2_job_step(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || rt->job_kind == JOB_NONE || !rt->job_keys) return 0u;
    if (rt->cnf_pend >= JOB_VENTANA) {
        /* 3 s sin una sola confirmacion: no van a llegar mas (o no las cuenta): seguir despacio */
        if (++rt->job_quiet < 30u) return 1u;
        rt->cnf_pend = (uint16)(JOB_VENTANA - 10u);
    }
    rt->job_quiet = 0u;
    uint8 left = 0u;
    uint16 max = (uint16)(JOB_VENTANA - rt->cnf_pend);
    uint16 n = (rt->job_kind == JOB_DELETE) ? delete_some(rt->job_keys, rt->job_nkeys, max, &left)
                                            : read_some(rt->job_keys, rt->job_nkeys, max, &left);
    rt->job_done = (uint16)(rt->job_done + n);
    if (left && n > 0u) return 1u;
    sync_system_unread_counters();
    sms_v2_job_end();
    return 0u;
}

/* "Marcar como leido" desde la lista: todos. Si son muchos queda un trabajo (job_kind) para DLG_BUSY */
void sms_v2_read_all(const char *key) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !key || !key[0]) return;
    char (*keys)[SMSV2_KEY_MAX] = (char (*)[SMSV2_KEY_MAX])sdk_SCI_ALLOCA(SMSV2_KEY_MAX, __FILE__, __LINE__);
    if (!keys) return;
    cstr_copy(keys[0], key, SMSV2_KEY_MAX);
    if (!job_start(rt, JOB_READ, keys, 1u)) sdk_SCI_FREE(keys, __FILE__, __LINE__);
}

void sms_v2_delete_thread(const char *key) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !key || !key[0]) return;
    sms_v2_clear_draft(key);
    if (sms_v2_is_orphan_key(key)) return;
    char (*keys)[SMSV2_KEY_MAX] = (char (*)[SMSV2_KEY_MAX])sdk_SCI_ALLOCA(SMSV2_KEY_MAX, __FILE__, __LINE__);
    if (!keys) return;
    cstr_copy(keys[0], key, SMSV2_KEY_MAX);
    if (!job_start(rt, JOB_DELETE, keys, 1u)) sdk_SCI_FREE(keys, __FILE__, __LINE__);
    sms_v2_voice_rest_move(rt, key, PNULL);
}

void sms_v2_delete_selected_threads(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    /* La lista esta congelada mientras se eligen conversaciones (list_win_proc no la
     * rearma en multi_del_mode): lo marcado es exactamente lo que se ve. */
    uint16 n = 0u;
    char (*keys)[SMSV2_KEY_MAX] = (char (*)[SMSV2_KEY_MAX])sdk_SCI_ALLOCA((uint32)SMSV2_KEY_MAX * SMSV2_MAX_THREADS, __FILE__, __LINE__);
    if (!keys) return;
    for (uint16 i = 0u; i < rt->list_count && rt->threads; i++) {
        SmsV2ThreadSummary *t = &SMSV2_LT(rt, i);
        if (!t->selected) continue;
        t->selected = 0u;
        sms_v2_clear_draft(t->key);
        if (!sms_v2_is_orphan_key(t->key)) cstr_copy(keys[n++], t->key, SMSV2_KEY_MAX);
    }
    if (n == 0u || !job_start(rt, JOB_DELETE, keys, n)) sdk_SCI_FREE(keys, __FILE__, __LINE__);
    rt->multi_del_mode = 0u;
    sms_v2_rebuild_threads();
}

void sms_v2_get_me_usage(uint16 *used_out, uint16 *max_out) {
    uint16 used = 0u;
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        for (uint32 box = 1u; box <= 4u; box++) {
            MMISMS_STATE_T *cur = PNULL;
            uint16 cnt = sdk_GetBoxCount(box);
            if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
            for (uint16 idx = 0u; idx < cnt; idx++) {
                cur = node_step(box, idx, cur);
                if (!cur) break;
                if (node_is_valid_sms(cur) && STATE_STORAGE(cur->flag) == MN_SMS_STORAGE_ME) {
                    MMISMS_STATE_T *seg[MSG_PARTES];
                    used = (uint16)(used + node_parts(cur, seg)); /* un SMS largo ocupa varios lugares */
                }
            }
        }
    }
    if (used_out) *used_out = used;
    if (max_out)  *max_out  = MMISMS_MAX_ME_NUM_V2;
}

void sms_v2_get_sim_usage(uint8 sim, uint16 *used_out, uint16 *max_out) {
    uint16 mx = 0u, us = 0u;
    if (sdk_IsSimOk(sim)) {
        sdk_MNSMS_GetSmsNum(sim, MN_SMS_STORAGE_SIM, &mx, &us);
    }
    if (used_out) *used_out = us;
    if (max_out)  *max_out  = mx;
}

/* =========================================================================
 * Dual SIM Selection & Sending Wrapper (with Fallback Prompt Support)
 * ========================================================================= */
uint8 sms_v2_is_dual_sim_active(void) {
    return (sdk_IsSimOk(0u) && sdk_IsSimOk(1u)) ? 1u : 0u;
}

uint8 sms_v2_resolve_send_sim(const char *key, uint8 *need_ask_out) {
    uint8 s0 = sdk_IsSimOk(0u);
    uint8 s1 = sdk_IsSimOk(1u);
    if (need_ask_out) *need_ask_out = 0u;

    if (s0 && !s1) return 0u;
    if (s1 && !s0) return 1u;
    if (!s0 && !s1) return 0xFFu;

    /* Both SIMs active */
    SmsV2PersistNv *p = sms_v2_persist();
    if (p->pref_sim == SIM_PREF_1) return 0u;
    if (p->pref_sim == SIM_PREF_2) return 1u;
    if (p->pref_sim == SIM_PREF_SAME_ORIG && key && key[0]) {
        SmsV2Runtime *rt = sms_v2_rt();
        if (rt && rt->threads) {
            for (uint16 i = 0u; i < rt->thread_count; i++) {
                if (cstr_eq(rt->threads[i].key, key)) {
                    return rt->threads[i].last_sim & 1u;
                }
            }
            if (rt->msg_count > 0u && cstr_eq(rt->cur_key, key)) {
                return rt->msgs[rt->msg_count - 1u].dual_sys & 1u;
            }
        }
    }
    if (need_ask_out) *need_ask_out = 1u;
    return 0u;
}

/* Registro ME mas nuevo de enviados (box 2) o fallidos (box 3) */
static MMISMS_STATE_T *newest_me_in_box(uint32 box) {
    MMISMS_STATE_T *best = PNULL;
    if (!sdk_SMS_IsInit() && !sdk_SMS_IsOrderReady()) return PNULL;
    MMISMS_STATE_T *cur = PNULL;
    uint16 cnt = sdk_GetBoxCount(box);
    for (uint16 idx = 0u; idx < cnt && idx < 40u; idx++) {
        cur = node_step(box, idx, cur);
        if (!cur) break;
        if (!node_is_valid_sms(cur) || STATE_STORAGE(cur->flag) != MN_SMS_STORAGE_ME) continue;
        if (!best || cur->time > best->time) best = cur;
    }
    return best;
}

static void snapshot_sent_heads(SmsV2Runtime *rt) {
    for (uint32 i = 0u; i < 2u; i++) {
        MMISMS_STATE_T *n = newest_me_in_box(2u + i);
        rt->sent_head[i]      = n;
        rt->sent_head_time[i] = n ? n->time : 0u;
        rt->sent_head_rec[i]  = n ? n->record_id : 0xFFFFu;
    }
}

/* Burbuja "enviando": solo en la conversacion a la que va el SMS, si la ventana muestra el final
 * y el registro definitivo todavia no aparecio en enviados (si no, se veria dos veces). */
static void drop_stale_sends(SmsV2Runtime *rt) {
    uint32 now = sms_v2_now_rtc();
    if (rt->send_in_progress > 0u && now > rt->last_send_time && now - rt->last_send_time > 300u) rt->send_in_progress = 0u;
}

static void append_sending_bubble(SmsV2Runtime *rt) {
    drop_stale_sends(rt); /* sin confirmacion, la burbuja "..." quedaba para siempre */
    if (!rt->send_in_progress || rt->last_send_len == 0u) return;
    if ((uint32)rt->win_start + rt->msg_count < rt->tmsg_count) return;
    char k[SMSV2_KEY_MAX];
    sms_v2_normalize_number(rt->last_send_num, k, sizeof(k));
    if (!cstr_eq(k, rt->cur_key)) return;
    if (rt->msg_count > 0u && rt->msgs[rt->msg_count - 1u].status == 1u) {
        rt->msg_count--; /* ya habia una: reemplazarla por la del ultimo envio */
    }
    if (rt->msg_count >= SMSV2_WIN_MSGS) {
        /* Ventana llena: descartar la burbuja mas vieja para mostrar la nueva */
        for (uint16 i = 1u; i < rt->msg_count; i++) {
            sdk_SCI_MEMCPY(&rt->msgs[i - 1u], &rt->msgs[i], (uint32)sizeof(SmsV2Msg));
        }
        rt->msg_count--;
        rt->win_start++;
        if (rt->msg_focus > 0) rt->msg_focus--;
    }
    SmsV2Msg *m = &rt->msgs[rt->msg_count++];
    sdk_SCI_MEMCLR(m, sizeof(*m));
    m->dual_sys    = rt->active_send_sim;
    m->is_outgoing = 1u;
    m->mo_mt       = MMISMS_MO_SEND_SUCC;
    m->status      = 1u;
    m->time        = sms_v2_now_rtc();
    m->day_break   = (rt->msg_count < 2u || !same_day(rt->msgs[rt->msg_count - 2u].time, m->time)) ? 1u : 0u;
    m->body_full   = 1u;
    cstr_copy(m->raw_num, rt->last_send_num, SMSV2_NUM_MAX);
    sdk_SCI_MEMCPY(m->body, rt->last_send_body, (uint32)rt->last_send_len * sizeof(wchar));
    m->body_len = rt->last_send_len;
}

/* El proximo envio reintenta este fallido: si sale (o vuelve a fallar y deja otro), el viejo se borra */
void sms_v2_retry_of(uint16 rec_id, uint32 time) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    rt->retry_valid = 2u;
    rt->retry_rec   = rec_id;
    rt->retry_time  = time;
}

static void drop_retried(SmsV2Runtime *rt) {
    MMISMS_STATE_T *cur = PNULL;
    uint16 cnt = sdk_GetBoxCount(3u);
    for (uint16 idx = 0u; idx < cnt && idx < SMSV2_INDEX_MAX; idx++) {
        cur = node_step(3u, idx, cur);
        if (!cur) return;
        if (node_is_valid_sms(cur) && STATE_STORAGE(cur->flag) == MN_SMS_STORAGE_ME &&
            STATE_MO_MT(cur->flag) == MMISMS_MO_SEND_FAIL && cur->record_id == rt->retry_rec && cur->time == rt->retry_time) {
            (void)free_node_chain(cur);
            return;
        }
    }
}

uint8 sms_v2_dispatch_send(uint8 sim, const char *raw_num, const wchar *text, uint16 len) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return 0u;
    uint8 retry = (rt->retry_valid == 2u) ? 1u : 0u;
    rt->retry_valid = 0u;
    if (!raw_num || !raw_num[0] || !text || len == 0u) return 0u;
    if (sms_v2_is_alnum_sender(raw_num)) return 0u; /* un remitente con nombre no es un destino */
    if (!sdk_IsSimOk(sim)) return 0u;
    if (len >= SMSV2_MAX_MSG_CHARS) return 0u; /* nunca mandar un mensaje cortado: avisa quien llama */

    /* Copias propias: raw_num y text pueden apuntar a rt->msgs[], que se corre mas abajo */
    cstr_copy(rt->last_send_num, raw_num, SMSV2_NUM_MAX);
    sdk_SCI_MEMCPY(rt->last_send_body, text, (uint32)len * sizeof(wchar));
    rt->last_send_len = len;
    rt->last_send_body[len] = 0u;

    if (sms_v2_persist()->char_encoding == 0u) {
        sms_v2_normalize_gsm_reduced(rt->last_send_body, len);
    }

    /* Native MMISMS_DEST_ADDR_INFO_T (0x1034 bytes) populated via WordlistWin's exact ABI:
       sdk_ClearDestList() + sdk_AppendDestAddr(num_ascii, num_len, buf + 2), then
       sdk_SendSmsWithData(sim, 0, buf, wstr, wlen, NULL).
       El segundo dato (is_resend) va siempre en 0: con 1, Stock (0x88b41326) no manda este texto sino
       el ultimo SMS que leyo, asi que "Reintentar" le mandaba a uno el mensaje de otro. */
    uint8 *dest_buf = (uint8 *)sdk_SCI_ALLOCA(0x1034u, __FILE__, __LINE__);
    if (!dest_buf) return 0u;
    sdk_SCI_MEMCLR(dest_buf, 0x1034u);
    sdk_ClearDestList();
    uint8 nlen = (uint8)sdk_strlen(rt->last_send_num);
    sdk_AppendDestAddr(rt->last_send_num, nlen, dest_buf + 2);

    drop_stale_sends(rt);
    rt->last_send_time = sms_v2_now_rtc();
    snapshot_sent_heads(rt); /* para saber despues si este envio creo un registro */
    if (rt->send_in_progress < 200u) rt->send_in_progress++; /* envios sin confirmar */
    rt->active_send_sim = sim;

    uint32 res = sdk_SendSmsWithData(sim, 0u, dest_buf, rt->last_send_body, len, PNULL);
    sdk_SCI_FREE(dest_buf, __FILE__, __LINE__);
    if (res == 0u) {
        if (rt->send_in_progress > 0u) rt->send_in_progress--;
        return 0u;
    }
    rt->retry_valid = retry;

    append_sending_bubble(rt);
    return 1u;
}

void sms_v2_on_send_cnf(uint32 success, uint32 sim) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    uint8 ours = (rt->send_in_progress > 0u) ? 1u : 0u;
    if (ours) rt->send_in_progress--;

    /* Sellar con la hora local SOLO el registro que creo este envio. Antes se sellaba siempre el
     * primero de enviados: si el envio fallaba (o no se guardaba), un mensaje viejo saltaba al final. */
    if (ours) {
        uint32 bi = success ? 0u : 1u;
        MMISMS_STATE_T *n = newest_me_in_box(2u + bi);
        if (n && (n != rt->sent_head[bi] || n->time != rt->sent_head_time[bi] || n->record_id != rt->sent_head_rec[bi])) {
            sms_v2_stamp_record_rtc(n->record_id, sms_v2_now_rtc());
        } else n = PNULL;
        rt->fail_rec = 0xFFFFu;
        if (n && !success) { rt->fail_rec = n->record_id; rt->fail_time = n->time; }
        /* Con otro envio en viaje no se sabe de cual es esta confirmacion: dejar el fallido */
        if (rt->retry_valid && rt->send_in_progress == 0u && (success || n)) drop_retried(rt);
        rt->retry_valid = 0u;
        snapshot_sent_heads(rt);
    }

    if (rt->msg_count > 0u && rt->msgs[rt->msg_count - 1u].is_outgoing &&
        rt->msgs[rt->msg_count - 1u].status == 1u) {
        rt->msgs[rt->msg_count - 1u].status = success ? 0u : 3u; /* enviado / fallido */
    }
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
        msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_SEND_DONE, PNULL, 0u);
    }
    /* Ofrecer la otra SIM solo si no quedan otros envios (last_send_* es del ultimo: con dos en viaje
     * se reenviaba el segundo en lugar del que fallo) y sin tapar otra pregunta abierta. */
    if (!success && ours && rt->send_in_progress == 0u && rt->last_send_len > 0u && !msdk_mmk_is_open_win(WIN_ID_SMSV2_DIALOG)) {
        uint8 other = (sim == 0u) ? 1u : 0u;
        if (sdk_IsSimOk(other)) {
            static const wchar t[] = {'E','r','r','o','r',' ','a','l',' ','e','n','v','i','a','r',0};
            wchar *w = rt->scratch_w2;
            uint8 nl = 0u;
            uint16 n = sms_v2_ascii_to_wstr("No sali\xC3\xB3" " el mensaje a ", w, 40u);
            sms_v2_lookup_contact_name(rt->last_send_num, &w[n], &nl, 30u);
            n = (uint16)(n + (nl > 0u ? nl : sms_v2_ascii_to_wstr(rt->last_send_num, &w[n], SMSV2_NUM_MAX)));
            (void)sms_v2_ascii_to_wstr(other ? ". \xC2\xBF" "Probar con la SIM 2?" : ". \xC2\xBF" "Probar con la SIM 1?", &w[n], 40u);
            sms_v2_open_dialog(DLG_SEND_RETRY_SIM, t, w, other, 0u);
        }
    }
}

/* Informe de entrega. Stock no indica aca a que mensaje corresponde: solo se marca "Entr" si el
 * ultimo envio fue a la conversacion abierta. Repintar, no recargar (recargar borraria la marca). */
void sms_v2_on_status_report(const void *param) {
    (void)param;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !rt->last_send_num[0]) return;
    char k[SMSV2_KEY_MAX];
    sms_v2_normalize_number(rt->last_send_num, k, sizeof(k));
    if (!cstr_eq(k, rt->cur_key) || !msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) return;
    for (int32 i = (int32)rt->msg_count - 1; i >= 0; i--) {
        if (rt->msgs[i].is_outgoing) {
            if (rt->msgs[i].status == 0u) rt->msgs[i].status = 2u;
            break;
        }
    }
    msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_FULL_PAINT, PNULL, 0u);
}
