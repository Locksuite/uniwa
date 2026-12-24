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

/* Decode MMISMS_STATE_T packed BCD / ASCII address (byte[0]=npi/ton or len) */
void sms_v2_bcd_to_ascii(const uint8 *num_field, uint8 num_len, char *out, uint32 cap) {
    if (!out || !cap) return;
    out[0] = '\0';
    if (!num_field || num_len == 0u) return;

    /* At +0x10: num_field[0] = num_type (0x91=intl, 0x81=nat, 0xd0=alpha), num_field[1..] = packed BCD or ASCII */
    uint8 ton_npi = num_field[0];
    uint32 pos = 0u;

    /* Detect plain ASCII stored directly vs BCD digits */
    if ((ton_npi & 0x70u) == 0x50u || (ton_npi >= '0' && ton_npi <= '9') || ton_npi == '+') {
        uint8 start = ((ton_npi & 0xF0u) == 0xD0u) ? 1u : 0u;
        uint32 max_b = num_len;
        if (max_b > 30u) max_b = 30u;
        for (uint32 i = start; i < max_b && pos + 1u < cap; i++) {
            uint8 ch = num_field[i];
            if (ch == 0u || ch == 0xFFu) break;
            if (ch >= 0x20u && ch < 0x7Fu) out[pos++] = (char)ch;
        }
        out[pos] = '\0';
        return;
    }

    if ((ton_npi & 0x70u) == 0x10u && pos + 1u < cap) {
        out[pos++] = '+';
    }

    static const char bcd_tbl[16] = "0123456789*#abc\0";
    uint8 bcd_bytes = num_len;
    if (bcd_bytes > 20u) bcd_bytes = 20u;
    for (uint32 i = 1u; i <= bcd_bytes && pos + 1u < cap; i++) {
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
static uint8 is_gsm7_basic(wchar ch) {
    if (ch <= 0x7Fu) {
        /* Exclude non-GSM ASCII symbols handled as UCS2 unless mapped */
        if (ch == '`' || ch == '{' || ch == '}' || ch == '[' || ch == ']' ||
            ch == '~' || ch == '\\' || ch == '|' || ch == '^') return 0u;
        return 1u;
    }
    /* Standard GSM 03.38 European / Spanish chars present in basic table */
    switch (ch) {
        case 0x00A1: /* ¡ */ case 0x00BF: /* ¿ */ case 0x00D1: /* Ñ */ case 0x00F1: /* ñ */
        case 0x00E9: /* é */ case 0x00E8: /* è */ case 0x00E0: /* à */ case 0x00FC: /* ü */
        case 0x00F9: /* ù */ case 0x00E4: /* ä */ case 0x00F6: /* ö */ case 0x00C9: /* É */
        case 0x00E7: /* ç */ case 0x00A3: /* £ */ case 0x00A5: /* ¥ */
            return 1u;
        default:
            return 0u;
    }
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

/* Reduced Spanish GSM-7 mapping (converts á/í/ó/ú -> a/i/o/u to keep 160-char GSM-7 mode!) */
void sms_v2_normalize_gsm_reduced(wchar *text, uint16 len) {
    if (!text) return;
    for (uint16 i = 0u; i < len; i++) {
        switch (text[i]) {
            case 0x00E1: /* á */ text[i] = 'a'; break;
            case 0x00ED: /* í */ text[i] = 'i'; break;
            case 0x00F3: /* ó */ text[i] = 'o'; break;
            case 0x00FA: /* ú */ text[i] = 'u'; break;
            case 0x00C1: /* Á */ text[i] = 'A'; break;
            case 0x00C9:         break; /* É is in GSM7 basic */
            case 0x00CD: /* Í */ text[i] = 'I'; break;
            case 0x00D3: /* Ó */ text[i] = 'O'; break;
            case 0x00DA: /* Ú */ text[i] = 'U'; break;
            case 0x00DC: /* Ü */ text[i] = 0x00DC; break;
            default: break;
        }
    }
}

void sms_v2_count_segments(const wchar *text, uint16 len, uint8 *is_ucs2_out,
                           uint16 *used_out, uint16 *limit_out, uint16 *parts_out, uint16 *rem_out) {
    SmsV2PersistNv *p = sms_v2_persist();
    uint8 force_full = (p->char_encoding == 1u) ? 1u : 0u;
    uint8 ucs2 = 0u;
    uint16 septets = 0u;

    for (uint16 i = 0u; i < len; i++) {
        wchar ch = text[i];
        if (!force_full && (ch == 0x00E1 || ch == 0x00ED || ch == 0x00F3 || ch == 0x00FA ||
                            ch == 0x00C1 || ch == 0x00CD || ch == 0x00D3 || ch == 0x00DA)) {
            septets++; /* Normalized to GSM-7 on send */
        } else if (is_gsm7_basic(ch)) {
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
    switch (code) {
        case 0x00: return '@'; case 0x01: return 0x00A3; case 0x02: return '$'; case 0x03: return 0x00A5;
        case 0x04: return 0x00E8; case 0x05: return 0x00E9; case 0x06: return 0x00F9; case 0x07: return 0x00EC;
        case 0x08: return 0x00F2; case 0x09: return 0x00C7; case 0x0A: return '\n'; case 0x0D: return '\r';
        case 0x11: return '_'; case 0x1E: return 0x00DF; case 0x1F: return 0x00C9;
        case 0x24: return 0x00A4; case 0x40: return 0x00A1; case 0x5B: return 0x00C4;
        case 0x5C: return 0x00D6; case 0x5D: return 0x00D1; case 0x5E: return 0x00DC;
        case 0x5F: return 0x00A7; case 0x60: return 0x00BF; case 0x7B: return 0x00E4;
        case 0x7C: return 0x00F6; case 0x7D: return 0x00F1; case 0x7E: return 0x00FC;
        case 0x7F: return 0x00E0;
        default: return (wchar)code;
    }
}

static uint8 node_is_valid_sms(const MMISMS_STATE_T *st) {
    if (!st || ((uint32)st >> 28) != 8u) return 0u;
    return (STATE_BOX(st->flag) == 0u) ? 1u : 0u;
}


static void node_get_addr_ascii(const MMISMS_STATE_T *cur, char *raw, uint32 cap) {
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
                uint8 is_ucs2 = ((dcs & 0x0Cu) == 0x08u) ? 1u : 0u;
                uint8 is_8bit = ((dcs & 0x0Cu) == 0x04u) ? 1u : 0u;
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
    uint8 keep_name = (cstr_eq(t->key, key) && (t->lazy_flags & SMSV2_LAZY_NAME)) ? 1u : 0u;
    wchar saved_name[32];
    uint8 saved_len = 0u;
    if (keep_name) {
        saved_len = t->name_len;
        sdk_SCI_MEMCPY(saved_name, t->name, sizeof(saved_name));
    }
    sdk_SCI_MEMCLR(t, sizeof(*t));
    cstr_copy(t->key, key, SMSV2_KEY_MAX);
    cstr_copy(t->raw_num, raw ? raw : "", SMSV2_NUM_MAX);
    if (keep_name) {
        sdk_SCI_MEMCPY(t->name, saved_name, sizeof(saved_name));
        t->name_len = saved_len;
        t->lazy_flags = SMSV2_LAZY_NAME;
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
    sdk_SCI_MEMCPY(t->preview, dr->text, (uint32)cp * sizeof(wchar));
    t->preview[cp] = 0u;
    t->preview_len = cp;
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
    node_get_addr_ascii(cur, raw, SMSV2_NUM_MAX);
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
        uint16 cnt = sdk_GetBoxCount(box);
        for (uint16 idx = 0u; idx < cnt && scanned < SMSV2_INDEX_MAX; idx++) {
            MMISMS_STATE_T *cur = sdk_GetOrderByBox(box, idx);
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

    /* 1. Borrador sin destinatario ("Sin destinatario") */
    SmsV2Draft *orphan = sms_v2_find_draft("_ORPHAN_");
    if (orphan && orphan->text_len > 0u) {
        int32 tid = store_add_thread(rt, st, "_ORPHAN_", "");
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
            uint16 cnt = sdk_GetBoxCount(box);
            for (uint16 idx = 0u; idx < cnt && scanned < SMSV2_INDEX_MAX; idx++) {
                MMISMS_STATE_T *cur = sdk_GetOrderByBox(box, idx);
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
    }

    /* 3. Borradores por conversacion */
    for (uint32 d = 0u; d < SMSV2_MAX_DRAFTS; d++) {
        SmsV2Draft *dr = &rt->drafts[d];
        if (!dr->used || dr->text_len == 0u || cstr_eq(dr->key, "_ORPHAN_")) continue;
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
            if (cstr_eq(SMSV2_LT(rt, i).key, old_key)) {
                rt->list_sel = (int16)i;
                break;
            }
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

static void decode_msg_from_idx(SmsV2Runtime *rt, SmsV2Msg *m, const SmsV2IdxEnt *e) {
    MMISMS_STATE_T *cur = e->node;
    sdk_SCI_MEMCLR(m, sizeof(*m));
    m->record_id   = e->rec_id;
    m->storage     = (uint8)(e->flags & 3u);
    m->dual_sys    = (uint8)((e->flags >> 2) & 1u);
    m->mo_mt       = e->mo_mt;
    m->is_outgoing = (e->mo_mt >= MMISMS_MO_SEND_FAIL) ? 1u : 0u;
    m->native_flag = cur ? cur->flag : 0u;
    m->node_ptr    = cur;
    m->time        = e->time;
    m->seq         = e->seq;
    if (e->mo_mt == MMISMS_MO_SEND_FAIL) m->status = 3u;
    else if (e->mo_mt == MMISMS_MO_DRAFT) m->status = 4u;
    else m->status = 0u;
    if (!cur) return;

    node_get_addr_ascii(cur, m->raw_num, SMSV2_NUM_MAX);
    if (!rt->cur_raw_num[0] && m->raw_num[0]) cstr_copy(rt->cur_raw_num, m->raw_num, SMSV2_NUM_MAX);

    uint8 full_ok = 0u;
    uint16 total_len = decode_me_nv_tpdu_text(cur, m->body, SMSV2_MAX_MSG_CHARS, &full_ok);
    m->body_full = full_ok;
    m->part_count = (cur->longsms_max > 0u) ? cur->longsms_max : 1u;
    MMISMS_STATE_T *part = cur->longsms_next;
    uint8 pguard = 0u;
    while (part && ((uint32)part >> 28) == 8u && pguard++ < 12u && total_len + 4u < SMSV2_MAX_MSG_CHARS) {
        uint8 pfull = 0u;
        uint16 add = decode_me_nv_tpdu_text(part, &m->body[total_len],
                                            (uint16)(SMSV2_MAX_MSG_CHARS - total_len), &pfull);
        total_len = (uint16)(total_len + add);
        if (!pfull) m->body_full = 0u;
        part = part->longsms_next;
    }
    m->body_len = total_len;
    m->body[total_len] = 0u;
}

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

void sms_v2_load_thread_anchor(const char *key, const char *raw_num, const MMISMS_STATE_T *anchor) {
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
            if (st->idx[st->thread_msgs[p]].node == anchor) {
                start = (p >= SMSV2_WIN_MSGS / 2u) ? (uint16)(p - SMSV2_WIN_MSGS / 2u) : 0u;
                break;
            }
        }
    }
    load_window(rt, start);
}

void sms_v2_load_thread(const char *key, const char *raw_num) {
    sms_v2_load_thread_anchor(key, raw_num, PNULL);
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
        uint16 cnt = sdk_GetBoxCount(1u);
        if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
        for (uint16 idx = 0u; idx < cnt; idx++) {
            MMISMS_STATE_T *cur = sdk_GetOrderByBox(1u, idx);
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

static void set_thread_read_state(const char *key, uint8 mark_read) {
    if (!key || !key[0]) return;
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        uint16 cnt = sdk_GetBoxCount(1u);
        if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
        for (uint16 idx = 0u; idx < cnt; idx++) {
            MMISMS_STATE_T *cur = sdk_GetOrderByBox(1u, idx);
            if (!node_is_valid_sms(cur)) continue;
            uint8 mo_mt = (uint8)STATE_MO_MT(cur->flag);
            if (mo_mt >= MMISMS_MT_NOT_READ && mo_mt <= MMISMS_MT_SR_HAVE_READ) {
                char raw[SMSV2_NUM_MAX], k[SMSV2_KEY_MAX];
                node_get_addr_ascii(cur, raw, sizeof(raw));
                sms_v2_normalize_number(raw, k, sizeof(k));
                if (cstr_eq(k, key)) {
                    MMISMS_STATE_T *seg = cur;
                    uint8 seg_g = 0u;
                    while (seg && ((uint32)seg >> 28) == 8u && seg_g++ < 16u) {
                        uint8 st = (uint8)STATE_STORAGE(seg->flag);
                        uint8 sim = (uint8)(STATE_DUAL_SYS(seg->flag) & 1u);
                        uint8 smt = (uint8)STATE_MO_MT(seg->flag);
                        if (mark_read && (smt == MMISMS_MT_NOT_READ || smt == MMISMS_MT_SR_NOT_READ)) {
                            seg->flag = STATE_SET_MO_MT(seg->flag,
                                                        (smt == MMISMS_MT_NOT_READ) ? MMISMS_MT_HAVE_READ : MMISMS_MT_SR_HAVE_READ);
                            sdk_MNSMS_UpdateSmsStatus(sim, st, seg->record_id, MN_SMS_MT_READED);
                        } else if (!mark_read && (smt == MMISMS_MT_HAVE_READ || smt == MMISMS_MT_SR_HAVE_READ)) {
                            seg->flag = STATE_SET_MO_MT(seg->flag,
                                                        (smt == MMISMS_MT_HAVE_READ) ? MMISMS_MT_NOT_READ : MMISMS_MT_SR_NOT_READ);
                            sdk_MNSMS_UpdateSmsStatus(sim, st, seg->record_id, MN_SMS_MT_TO_BE_READ);
                        }
                        seg = seg->longsms_next;
                    }
                }
            }
        }
    }
    sync_system_unread_counters();
}

void sms_v2_mark_thread_read(const char *key)   { set_thread_read_state(key, 1u); }
void sms_v2_mark_thread_unread(const char *key) { set_thread_read_state(key, 0u); }

void sms_v2_delete_message(uint16 rec_id, uint8 storage, uint8 dual_sys) {
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        for (uint32 box = 1u; box <= 4u; box++) {
            uint16 cnt = sdk_GetBoxCount(box);
            if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
            for (uint16 idx = 0u; idx < cnt; idx++) {
                MMISMS_STATE_T *cur = sdk_GetOrderByBox(box, idx);
                if (!node_is_valid_sms(cur)) continue;
                if (cur->record_id == rec_id && STATE_STORAGE(cur->flag) == storage) {
                    cur->flag = STATE_SET_MO_MT(cur->flag, 0u) | (0x7u << 9);
                    MMISMS_STATE_T *part = cur->longsms_next;
                    uint8 pguard = 0u;
                    while (part && ((uint32)part >> 28) == 8u && pguard++ < 12u) {
                        sdk_MNSMS_UpdateSmsStatus((uint8)(STATE_DUAL_SYS(part->flag) & 1u),
                                                  (uint8)STATE_STORAGE(part->flag), part->record_id, MN_SMS_FREE_SPACE);
                        part->flag = STATE_SET_MO_MT(part->flag, 0u) | (0x7u << 9);
                        part = part->longsms_next;
                    }
                    break;
                }
            }
        }
    }
    sdk_MNSMS_UpdateSmsStatus(dual_sys, storage, rec_id, MN_SMS_FREE_SPACE);
    if (storage == MN_SMS_STORAGE_ME && rec_id < MMISMS_MAX_ME_NUM_V2) {
        sms_v2_set_lock_nv8(rec_id, 0u);
        SmsV2Runtime *rt = sms_v2_rt();
        if (rt) rt->rtc_me[rec_id].valid = 0u; /* el rec_id puede reutilizarse: invalidar cache RTC */
    }
    sync_system_unread_counters();
}

void sms_v2_delete_thread(const char *key) {
    if (!key || !key[0]) return;
    sms_v2_clear_draft(key);
    if (cstr_eq(key, "_ORPHAN_")) return;

    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        for (uint32 box = 1u; box <= 4u; box++) {
            uint16 cnt = sdk_GetBoxCount(box);
            if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
            for (uint16 idx = 0u; idx < cnt; idx++) {
                MMISMS_STATE_T *cur = sdk_GetOrderByBox(box, idx);
                if (!node_is_valid_sms(cur)) continue;
                char raw[SMSV2_NUM_MAX], k[SMSV2_KEY_MAX];
                node_get_addr_ascii(cur, raw, sizeof(raw));
                sms_v2_normalize_number(raw, k, sizeof(k));
                if (cstr_eq(k, key)) {
                    MMISMS_STATE_T *seg = cur;
                    uint8 pguard = 0u;
                    while (seg && ((uint32)seg >> 28) == 8u && pguard++ < 12u) {
                        uint8 st  = (uint8)STATE_STORAGE(seg->flag);
                        uint8 sim = (uint8)(STATE_DUAL_SYS(seg->flag) & 1u);
                        seg->flag = STATE_SET_MO_MT(seg->flag, 0u) | (0x7u << 9);
                        sdk_MNSMS_UpdateSmsStatus(sim, st, seg->record_id, MN_SMS_FREE_SPACE);
                        if (st == MN_SMS_STORAGE_ME && seg->record_id < MMISMS_MAX_ME_NUM_V2) {
                            sms_v2_set_lock_nv8(seg->record_id, 0u);
                            SmsV2Runtime *rtc = sms_v2_rt();
                            if (rtc) rtc->rtc_me[seg->record_id].valid = 0u;
                        }
                        seg = seg->longsms_next;
                    }
                }
            }
        }
    }
    sync_system_unread_counters();
}

void sms_v2_delete_selected_threads(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    for (uint16 i = 0u; i < rt->list_count && rt->threads; i++) {
        if (SMSV2_LT(rt, i).selected) {
            sms_v2_delete_thread(SMSV2_LT(rt, i).key);
        }
    }
    rt->multi_del_mode = 0u;
    sms_v2_rebuild_threads();
}

void sms_v2_get_me_usage(uint16 *used_out, uint16 *max_out) {
    uint16 used = 0u;
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        for (uint32 box = 1u; box <= 4u; box++) {
            uint16 cnt = sdk_GetBoxCount(box);
            if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;
            for (uint16 idx = 0u; idx < cnt; idx++) {
                MMISMS_STATE_T *cur = sdk_GetOrderByBox(box, idx);
                if (node_is_valid_sms(cur) && STATE_STORAGE(cur->flag) == MN_SMS_STORAGE_ME) {
                    used++;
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

uint8 sms_v2_dispatch_send(uint8 sim, const char *raw_num, const wchar *text, uint16 len, uint8 is_resend) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !raw_num || !raw_num[0] || !text || len == 0u) return 0u;
    if (!sdk_IsSimOk(sim)) return 0u;

    /* Normalize text copy when Reduced GSM-7 mode is active */
    cstr_copy(rt->last_send_num, raw_num, SMSV2_NUM_MAX);
    uint16 cp = (len < SMSV2_MAX_MSG_CHARS) ? len : (uint16)(SMSV2_MAX_MSG_CHARS - 1u);
    sdk_SCI_MEMCPY(rt->last_send_body, text, (uint32)cp * sizeof(wchar));
    rt->last_send_len = cp;
    rt->last_send_body[cp] = 0u;

    if (sms_v2_persist()->char_encoding == 0u) {
        sms_v2_normalize_gsm_reduced(rt->last_send_body, cp);
    }

    /* Native MMISMS_DEST_ADDR_INFO_T (0x1034 bytes) populated via WordlistWin's exact ABI:
       sdk_ClearDestList() + sdk_AppendDestAddr(num_ascii, num_len, buf + 2), then
       sdk_SendSmsWithData(sim, is_resend, buf, wstr, wlen, NULL) */
    uint8 *dest_buf = (uint8 *)sdk_SCI_ALLOCA(0x1034u, __FILE__, __LINE__);
    if (!dest_buf) return 0u;
    sdk_SCI_MEMCLR(dest_buf, 0x1034u);
    sdk_ClearDestList();
    uint8 nlen = (uint8)sdk_strlen(raw_num);
    if (nlen > 40u) nlen = 40u;
    sdk_AppendDestAddr(raw_num, nlen, dest_buf + 2);

    rt->send_in_progress = 1u;
    rt->active_send_sim  = sim;

    uint32 res = sdk_SendSmsWithData(sim, is_resend, dest_buf, rt->last_send_body, cp, PNULL);
    sdk_SCI_FREE(dest_buf, __FILE__, __LINE__);
    if (res == 0u) {
        rt->send_in_progress = 0u;
        return 0u;
    }

    /* Stamp outgoing local RTC timestamp on UI optimistically */
    if (rt->msg_count >= SMSV2_WIN_MSGS) {
        /* Ventana llena: descartar la burbuja mas vieja para mostrar la nueva */
        for (uint16 i = 1u; i < rt->msg_count; i++) {
            sdk_SCI_MEMCPY(&rt->msgs[i - 1u], &rt->msgs[i], (uint32)sizeof(SmsV2Msg));
        }
        rt->msg_count--;
        rt->win_start++;
    }
    {
        SmsV2Msg *m = &rt->msgs[rt->msg_count++];
        sdk_SCI_MEMCLR(m, sizeof(*m));
        m->dual_sys    = sim;
        m->is_outgoing = 1u;
        m->mo_mt       = MMISMS_MO_SEND_SUCC;
        m->status      = 1u; /* Sending... */
        m->time        = sms_v2_now_rtc();
        m->seq         = sms_v2_next_seq();
        m->day_break   = (rt->msg_count < 2u || (rt->msgs[rt->msg_count - 2u].time / 86400u) != (m->time / 86400u)) ? 1u : 0u;
        m->body_full   = 1u;
        cstr_copy(m->raw_num, raw_num, SMSV2_NUM_MAX);
        uint16 ml = (cp < SMSV2_MAX_MSG_CHARS) ? cp : (uint16)(SMSV2_MAX_MSG_CHARS - 1u);
        sdk_SCI_MEMCPY(m->body, rt->last_send_body, (uint32)ml * sizeof(wchar));
        m->body_len = ml;
    }
    return 1u;
}

void sms_v2_on_send_cnf(uint32 success, uint32 sim) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    rt->send_in_progress = 0u;

    /* Stamp latest ME outgoing record in sent/failed box with exact local RTC */
    if (sdk_SMS_IsInit() || sdk_SMS_IsOrderReady()) {
        for (uint32 box = 2u; box <= 3u; box++) {
            uint16 cnt = sdk_GetBoxCount(box);
            for (uint16 idx = 0u; idx < cnt && idx < 40u; idx++) {
                MMISMS_STATE_T *cur = sdk_GetOrderByBox(box, idx);
                if (node_is_valid_sms(cur) && STATE_STORAGE(cur->flag) == MN_SMS_STORAGE_ME) {
                    sms_v2_stamp_record_rtc(cur->record_id, sms_v2_now_rtc());
                    box = 4u;
                    break;
                }
            }
        }
    }

    if (success) {
        if (rt->msg_count > 0u && rt->msgs[rt->msg_count - 1u].is_outgoing &&
            rt->msgs[rt->msg_count - 1u].status == 1u) {
            rt->msgs[rt->msg_count - 1u].status = 0u; /* Sent! */
        }
        if (msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
            msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_SEND_DONE, (const void *)1u, 0u);
        }
    } else {
        if (rt->msg_count > 0u && rt->msgs[rt->msg_count - 1u].is_outgoing &&
            rt->msgs[rt->msg_count - 1u].status == 1u) {
            rt->msgs[rt->msg_count - 1u].status = 3u; /* Failed ! */
        }
        uint8 other = (sim == 0u) ? 1u : 0u;
        if (sdk_IsSimOk(other) && rt->last_send_len > 0u) {
            static const wchar t[] = {'E','r','r','o','r',' ','a','l',' ','e','n','v','i','a','r',0};
            static const wchar b[] = {'F','a','l','l','o',' ','e','n',' ','S','I','M','.',' ','P','r','o','b','a','r',' ','o','t','r','a',' ','S','I','M','?',0};
            sms_v2_open_dialog(DLG_SEND_RETRY_SIM, t, b, other, 0u);
        } else if (msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
            msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_SEND_DONE, (const void *)0u, 0u);
        }
    }
}

void sms_v2_on_status_report(const void *param) {
    (void)param;
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    /* Update most recent outgoing non-failed message to Delivered (status=2) */
    for (int32 i = (int32)rt->msg_count - 1; i >= 0; i--) {
        if (rt->msgs[i].is_outgoing && rt->msgs[i].status == 0u) {
            rt->msgs[i].status = 2u; /* ✓✓ */
            break;
        }
    }
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
        msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_REFRESH, PNULL, 0u);
    }
}
