#include "sms_v2.h"

/* =========================================================================
 * 4G VoLTE Local RTC Timestamp Stamping + Persistent Conversation Drafts
 * Zero dependency on SD card! Local RTC timestamps persist in spare bytes
 * +0xc8..+0xcf of NV_SMS ME item (0xC380 + rec_id) and RAM table.
 * ========================================================================= */

#define RTC_NV_MAGIC_LO 0x54u /* 'T' */
#define RTC_NV_MAGIC_HI 0x52u /* 'R' -> 0x5254 little-endian */
#define RTC_CACHE_UNSEALED 2u /* rtc_me[].valid: 1 = sello leido o puesto, 2 = ese registro no tiene sello */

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
        const SmsV2RtcEntry *c = &rt->rtc_me[rec_id];
        if (c->valid == RTC_CACHE_UNSEALED) {
            if (seq_out) *seq_out = rec_id;
            return stock_time;
        }
        /* Si Stock borro ese registro y guardo otro SMS en el mismo lugar (vista clasica, rechazar
         * una llamada con un SMS), la hora no coincide: releer en vez de darle la hora del viejo. */
        uint32 d = (stock_time > c->rtc_sec) ? stock_time - c->rtc_sec : c->rtc_sec - stock_time;
        if (d <= 600u) {
            if (seq_out) *seq_out = c->seq;
            return c->rtc_sec;
        }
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
        rt->rtc_me[rec_id].valid   = RTC_CACHE_UNSEALED;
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
    /* Llego con la pregunta "eliminar conversacion" abierta, o mientras se borra: ese no se toca */
    SmsV2Runtime *rt = sms_v2_rt();
    if (rt && STATE_STORAGE(st->flag) == MN_SMS_STORAGE_ME &&
        (rt->job_kind != JOB_NONE || (msdk_mmk_is_open_win(WIN_ID_SMSV2_DIALOG) &&
         (rt->dlg_kind == DLG_CONFIRM_DEL_THREAD || rt->dlg_kind == DLG_CONFIRM_DEL_MULTI)))) {
        uint8 ya = 0u;
        for (uint8 i = 0u; i < rt->keep_n; i++) {
            if (rt->keep_rec[i] == st->record_id) { ya = 1u; break; }
        }
        if (!ya && rt->keep_n < 16u) rt->keep_rec[rt->keep_n++] = st->record_id;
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

/* --- Borradores en la memoria permanente ---
 * Un item NV propio por borrador (0xC9E4..0xC9F5: nadie los usa en el V05, ni usuario ni kernel), con
 * la misma funcion con la que Stock guarda items propios de hasta 2812 B. Antes vivian solo en RAM y
 * se perdian al apagar, aunque el menu dice "Guardar borrador". */
#define DRAFT_NV_ID     0xC9E4u
#define DRAFT_NV_MAGIC  0x31524244u /* "DBR1" */
typedef struct {
    uint32 magic;
    uint32 crc;
    SmsV2Draft d;
} DraftNv;

static uint32 draft_crc(const SmsV2Draft *d) {
    const uint8 *p = (const uint8 *)d;
    uint32 c = 0xFFFFFFFFu;
    for (uint32 i = 0u; i < (uint32)sizeof(*d); i++) {
        c ^= p[i];
        for (uint32 b = 0u; b < 8u; b++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c;
}

static void draft_store(SmsV2Runtime *rt, const SmsV2Draft *slot) {
    uint32 i = (uint32)(slot - rt->drafts);
    if (i >= SMSV2_MAX_DRAFTS) return;
    DraftNv *n = (DraftNv *)sdk_SCI_ALLOCA((uint32)sizeof(DraftNv), __FILE__, __LINE__);
    if (!n) return;
    n->magic = DRAFT_NV_MAGIC;
    sdk_SCI_MEMCPY(&n->d, slot, (uint32)sizeof(*slot));
    n->crc = draft_crc(&n->d);
    (void)sdk_EFS_NvWrite((uint16)(DRAFT_NV_ID + i), (uint16)sizeof(DraftNv), n, 0u);
    sdk_SCI_FREE(n, __FILE__, __LINE__);
}

/* La primera vez que se usan (no al encender: el arranque no se toca) */
void sms_v2_drafts_load(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || rt->drafts_loaded) return;
    rt->drafts_loaded = 1u;
    DraftNv *n = (DraftNv *)sdk_SCI_ALLOCA((uint32)sizeof(DraftNv), __FILE__, __LINE__);
    if (!n) return;
    for (uint32 i = 0u; i < SMSV2_MAX_DRAFTS; i++) {
        sdk_SCI_MEMCLR(n, (uint32)sizeof(*n));
        if (sdk_EFS_NvRead((uint16)(DRAFT_NV_ID + i), (uint16)sizeof(DraftNv), n) != 0u) continue;
        if (n->magic != DRAFT_NV_MAGIC || n->crc != draft_crc(&n->d)) continue;
        if (n->d.used != 1u || n->d.text_len == 0u || n->d.text_len >= SMSV2_DRAFT_CHARS) continue;
        n->d.key[SMSV2_KEY_MAX - 1u] = '\0';
        n->d.raw_num[SMSV2_NUM_MAX - 1u] = '\0';
        n->d.text[n->d.text_len] = 0u;
        sdk_SCI_MEMCPY(&rt->drafts[i], &n->d, (uint32)sizeof(SmsV2Draft));
    }
    sdk_SCI_FREE(n, __FILE__, __LINE__);
}

SmsV2Draft *sms_v2_find_draft(const char *key) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !key || !key[0]) return PNULL;
    sms_v2_drafts_load();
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
    } else if (slot->text_len == len && sdk_memcmp(slot->text, text, (uint32)len * sizeof(wchar)) == 0) {
        return; /* abrir y cerrar sin cambios no debe subir la conversacion en la lista */
    }

    slot->used = 1u;
    str_copy(slot->key, key, SMSV2_KEY_MAX);
    str_copy(slot->raw_num, raw_num ? raw_num : "", SMSV2_NUM_MAX);
    slot->updated_time = sms_v2_now_rtc();
    slot->text_len     = len;
    sdk_SCI_MEMCPY(slot->text, text, (uint32)len * sizeof(wchar));
    slot->text[len] = 0u;
    draft_store(rt, slot);
}

/* Borradores sin destinatario: hasta 3 ("_ORPHAN_", "_ORPHAN2", "_ORPHAN3"). Antes habia uno solo
 * y empezar otro mensaje sin numero pisaba el anterior. */
uint8 sms_v2_is_orphan_key(const char *key) {
    static const char pre[] = "_ORPHAN";
    if (!key) return 0u;
    for (uint32 i = 0u; i < 7u; i++) if (key[i] != pre[i]) return 0u;
    return (key[7] && !key[8]) ? 1u : 0u;
}

void sms_v2_new_orphan_key(char *key_out) {
    static const char suf[3] = { '_', '2', '3' };
    char k[SMSV2_KEY_MAX];
    uint32 oldest_t = 0xFFFFFFFFu;
    uint32 pick = 0u;
    str_copy(k, "_ORPHAN_", sizeof(k));
    for (uint32 i = 0u; i < 3u; i++) {
        k[7] = suf[i];
        const SmsV2Draft *d = sms_v2_find_draft(k);
        if (!d) { pick = i; break; }
        if (d->updated_time < oldest_t) { oldest_t = d->updated_time; pick = i; }
    }
    k[7] = suf[pick];
    str_copy(key_out, k, SMSV2_KEY_MAX);
}

/* Clave del borrador de Redactar: la misma clave normalizada que usan los hilos */
void sms_v2_compose_draft_key(const SmsV2Runtime *rt, char *key_out) {
    if (rt->cmp_to_num[0]) sms_v2_normalize_number(rt->cmp_to_num, key_out, SMSV2_KEY_MAX);
    else if (rt->cmp_orphan_key[0]) str_copy(key_out, rt->cmp_orphan_key, SMSV2_KEY_MAX);
    else sms_v2_new_orphan_key(key_out);
}

void sms_v2_clear_draft(const char *key) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt || !key || !key[0]) return;
    sms_v2_drafts_load();
    for (uint32 i = 0u; i < SMSV2_MAX_DRAFTS; i++) {
        if (rt->drafts[i].used && str_eq(rt->drafts[i].key, key)) {
            sdk_SCI_MEMCLR(&rt->drafts[i], sizeof(SmsV2Draft));
            draft_store(rt, &rt->drafts[i]);
        }
    }
}
