#include "sms_v2.h"

/* =========================================================================
 * 4G VoLTE Local RTC Timestamp Stamping + Persistent Conversation Drafts
 * Zero dependency on SD card! Local RTC timestamps persist in spare bytes
 * +0xc8..+0xcf of NV_SMS ME item (0xC380 + rec_id) and RAM table.
 * ========================================================================= */

#define RTC_NV_MAGIC_LO 0x54u /* 'T' */
#define RTC_NV_MAGIC_HI 0x52u /* 'R' -> 0x5254 little-endian */

uint32 sms_v2_now_rtc(void) {
    uint32 t = sdk_GetCurTimeSec();
    SmsV2PersistNv *p = sms_v2_persist();
    if (t == 0u) {
        t = p->last_rtc_sec + 1u;
    } else if (t < p->last_rtc_sec && (p->last_rtc_sec - t) < 15u) {
        /* Guard small clock jitter against out-of-order equality within the same second */
        t = p->last_rtc_sec;
    }
    if (t > p->last_rtc_sec) {
        p->last_rtc_sec = t;
    }
    return t;
}

void sms_v2_stamp_record_rtc(uint16 rec_id, uint32 rtc_sec) {
    if (rec_id >= MMISMS_MAX_ME_NUM_V2) return;
    SmsV2Runtime *rt = (SmsV2Runtime *)(*(volatile uint32 *)SMSV2_RT_PTR_ADDR);
    uint16 seq = sms_v2_next_seq();

    if (rt) {
        rt->rtc_me[rec_id].valid   = 1u;
        rt->rtc_me[rec_id].seq     = seq;
        rt->rtc_me[rec_id].rtc_sec = rtc_sec;
    }

    /* Persist into unused tail +0xc8..+0xcf of NV[0xC380 + rec_id] */
    MMISMS_NV_RECORD_T rec;
    if (sdk_EFS_NvRead((uint16)(NV_SMS_BASE_ME_ID + rec_id), sizeof(rec), &rec) == 0u) {
        rec.raw[0xC8] = RTC_NV_MAGIC_LO;
        rec.raw[0xC9] = RTC_NV_MAGIC_HI;
        rec.raw[0xCA] = (uint8)(seq & 0xFFu);
        rec.raw[0xCB] = (uint8)((seq >> 8) & 0xFFu);
        rec.raw[0xCC] = (uint8)(rtc_sec & 0xFFu);
        rec.raw[0xCD] = (uint8)((rtc_sec >> 8) & 0xFFu);
        rec.raw[0xCE] = (uint8)((rtc_sec >> 16) & 0xFFu);
        rec.raw[0xCF] = (uint8)((rtc_sec >> 24) & 0xFFu);
        sdk_EFS_NvWrite((uint16)(NV_SMS_BASE_ME_ID + rec_id), sizeof(rec), &rec, 0u);
    }
}

uint32 sms_v2_get_effective_time(uint16 rec_id, uint32 stock_time, uint16 *seq_out) {
    SmsV2Runtime *rt = (SmsV2Runtime *)(*(volatile uint32 *)SMSV2_RT_PTR_ADDR);
    if (rec_id < MMISMS_MAX_ME_NUM_V2 && rt && rt->rtc_me[rec_id].valid) {
        if (seq_out) *seq_out = rt->rtc_me[rec_id].seq;
        return rt->rtc_me[rec_id].rtc_sec;
    }
    if (rec_id < MMISMS_MAX_ME_NUM_V2) {
        MMISMS_NV_RECORD_T rec;
        if (sdk_EFS_NvRead((uint16)(NV_SMS_BASE_ME_ID + rec_id), sizeof(rec), &rec) == 0u) {
            if (rec.raw[0xC8] == RTC_NV_MAGIC_LO && rec.raw[0xC9] == RTC_NV_MAGIC_HI) {
                uint16 seq = (uint16)rec.raw[0xCA] | ((uint16)rec.raw[0xCB] << 8);
                uint32 ts  = (uint32)rec.raw[0xCC] |
                             ((uint32)rec.raw[0xCD] << 8) |
                             ((uint32)rec.raw[0xCE] << 16) |
                             ((uint32)rec.raw[0xCF] << 24);
                if (rt) {
                    rt->rtc_me[rec_id].valid   = 1u;
                    rt->rtc_me[rec_id].seq     = seq;
                    rt->rtc_me[rec_id].rtc_sec = ts;
                }
                if (seq_out) *seq_out = seq;
                return ts;
            }
        }
    }
    /* Sin sello RTC propio: cachear tambien el resultado negativo. Antes cada reconstruccion
     * de la lista releia de flash el registro NV de CADA SMS sin sello (hasta 1500 lecturas). */
    if (rec_id < MMISMS_MAX_ME_NUM_V2 && rt) {
        rt->rtc_me[rec_id].valid   = 1u;
        rt->rtc_me[rec_id].seq     = rec_id;
        rt->rtc_me[rec_id].rtc_sec = stock_time;
    }
    if (seq_out) *seq_out = (uint16)(rec_id & 0xFFFFu);
    return stock_time;
}

/* Hooked after InsertNewMtToOrder inserts an incoming MT SMS */
void sms_v2_on_incoming_sms_order(MMISMS_STATE_T *st) {
    if (!st) return;
    uint32 now_rtc = sms_v2_now_rtc();
    st->time = now_rtc;
    if (STATE_STORAGE(st->flag) == MN_SMS_STORAGE_ME && st->record_id < MMISMS_MAX_ME_NUM_V2) {
        sms_v2_stamp_record_rtc(st->record_id, now_rtc);
    }
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_LIST) || msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
        MmiWinId win = msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD) ? WIN_ID_SMSV2_THREAD : WIN_ID_SMSV2_LIST;
        msdk_mmk_post_win_msg(win, MSG_SMSV2_REFRESH, PNULL, 0u);
    }
}

/* Hooked when BootRead reconstructs each ME MMISMS_STATE_T from flash */
void sms_v2_on_boot_read_record(uint16 rec_id, MMISMS_STATE_T *st) {
    if (!st) return;
    uint16 seq = 0u;
    uint32 ts = sms_v2_get_effective_time(rec_id, st->time, &seq);
    if (ts != 0u) {
        st->time = ts;
    }
}

/* =========================================================================
 * Conversation Drafts (per-thread key + "_ORPHAN_" sin destinatario)
 * ========================================================================= */
static uint8 str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) return 0u;
    }
    return (*a == *b) ? 1u : 0u;
}

static void str_copy(char *dst, const char *src, uint32 cap) {
    if (!cap) return;
    uint32 i = 0u;
    while (i + 1u < cap && src && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

SmsV2Draft *sms_v2_find_draft(const char *key) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !key || !key[0]) return PNULL;
    for (uint32 i = 0u; i < SMSV2_MAX_DRAFTS; i++) {
        if (rt->drafts[i].used && str_eq(rt->drafts[i].key, key)) {
            return &rt->drafts[i];
        }
    }
    return PNULL;
}

void sms_v2_save_draft(const char *key, const char *raw_num, const wchar *text, uint16 len) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !key || !key[0]) return;
    if (len == 0u || !text) {
        sms_v2_clear_draft(key);
        return;
    }
    if (len >= SMSV2_DRAFT_CHARS) len = SMSV2_DRAFT_CHARS - 1u;

    SmsV2Draft *slot = sms_v2_find_draft(key);
    if (!slot) {
        uint32 oldest_idx = 0u;
        uint32 oldest_t   = 0xFFFFFFFFu;
        for (uint32 i = 0u; i < SMSV2_MAX_DRAFTS; i++) {
            if (!rt->drafts[i].used) {
                slot = &rt->drafts[i];
                break;
            }
            if (rt->drafts[i].updated_time < oldest_t) {
                oldest_t   = rt->drafts[i].updated_time;
                oldest_idx = i;
            }
        }
        if (!slot) slot = &rt->drafts[oldest_idx];
    }

    slot->used = 1u;
    str_copy(slot->key, key, SMSV2_KEY_MAX);
    str_copy(slot->raw_num, raw_num ? raw_num : "", SMSV2_NUM_MAX);
    slot->updated_time = sms_v2_now_rtc();
    slot->text_len     = len;
    sdk_SCI_MEMCPY(slot->text, text, (uint32)len * sizeof(wchar));
    slot->text[len] = 0u;

    if (str_eq(key, "_ORPHAN_")) {
        sms_v2_persist()->orphan_draft_flag = 1u;
        sms_v2_persist_save();
    }
}

void sms_v2_clear_draft(const char *key) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !key || !key[0]) return;
    for (uint32 i = 0u; i < SMSV2_MAX_DRAFTS; i++) {
        if (rt->drafts[i].used && str_eq(rt->drafts[i].key, key)) {
            sdk_SCI_MEMCLR(&rt->drafts[i], sizeof(SmsV2Draft));
        }
    }
    if (str_eq(key, "_ORPHAN_")) {
        sms_v2_persist()->orphan_draft_flag = 0u;
        sms_v2_persist_save();
    }
}

/* SFS calls disabled on hardware (C:\ is invalid / extra stack args in SFS_CreateFile reset phone) */
void sms_v2_sync_drafts_to_sfs(void) {
}

void sms_v2_load_drafts_from_sfs(void) {
}
