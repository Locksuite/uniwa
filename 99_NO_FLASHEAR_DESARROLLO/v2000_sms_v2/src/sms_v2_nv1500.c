#include "sms_v2.h"

/* =========================================================================
 * NV1500 Bitfield/Nibble Management + Persistent Settings + Cold-Boot Init
 * ========================================================================= */

static uint16 crc16_ccitt(const uint8 *data, uint32 len) {
    uint16 crc = 0xFFFFu;
    for (uint32 i = 0; i < len; i++) {
        crc ^= (uint16)data[i] << 8;
        for (uint32 b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16)((crc << 1) ^ 0x1021u) : (uint16)(crc << 1);
        }
    }
    return crc;
}

static uint16 persist_calc_crc(const SmsV2PersistNv *p) {
    return crc16_ccitt((const uint8 *)p, (uint32)(sizeof(SmsV2PersistNv) - sizeof(uint16)));
}

SmsV2PersistNv *sms_v2_persist(void) {
    return (SmsV2PersistNv *)SMSV2_PERSIST_ADDR;
}

void sms_v2_persist_init_defaults(void) {
    SmsV2PersistNv *p = sms_v2_persist();
    sdk_SCI_MEMCLR(p, sizeof(*p));
    p->magic             = SMSV2_PERSIST_MAGIC;
    p->version           = 1;
    p->seq_counter       = 1;
    p->font_size         = FONT_SZ_NORMAL;
    p->pref_sim          = SIM_PREF_ASK;
    p->notify_tone       = 1;
    p->notify_vibrate    = 1;
    p->save_sent         = 1;
    p->delivery_report   = 0;
    p->char_encoding     = 0; /* Reduced GSM-7 by default */
    p->auto_draft        = 1;
    p->preferred_storage = 0; /* ME (1500 capacity) */
    p->input_mode        = IN_MODE_Abc;
    p->zman_city_idx     = 0u; /* Buenos Aires */
    p->zman_candles_idx  = 0u; /* Auto (18m / 40m JLM) */
    p->zman_dst_hours    = 0;
    p->zman_opinion_set  = 0u; /* Estandar (GRA + 8.5 deg) */
    p->heb_israel_mode   = 0u; /* Diaspora */
    p->zman_flags        = 0u;
    p->last_rtc_sec      = 0;
    p->orphan_draft_flag = 0;
    p->crc16             = persist_calc_crc(p);
}

void sms_v2_persist_save(void) {
    SmsV2PersistNv *p = sms_v2_persist();
    if (p->magic != SMSV2_PERSIST_MAGIC) {
        sms_v2_persist_init_defaults();
    } else {
        p->crc16 = persist_calc_crc(p);
    }
    /* Copy temporary 800-byte buffer on heap so NV flash never stores a stale RAM pointer or bloats task stack. */
    uint8 *tmp = (uint8 *)sdk_SCI_ALLOCA(800u, __FILE__, __LINE__);
    if (!tmp) return;
    sdk_SCI_MEMCPY(tmp, (const void *)MMISMS_RAM_NV17_ADDR, 800u);
    *(uint32 *)(tmp + 752u) = 0u; /* Never persist pointer value to flash */
    sdk_MMINV_Write(NV_SMS_PARAM_ITEM_ID, tmp);
    sdk_SCI_FREE(tmp, __FILE__, __LINE__);
}

/* Hooked right after stock boot loads NV_SMS[17] into 0x81AD05A0 (0x885e7d18) */
void sms_v2_cold_boot_init(void) {
    /* 1. CRITICAL: clear stale runtime pointer loaded from flash bytes 752..755 */
    *(volatile uint32 *)SMSV2_RT_PTR_ADDR = 0u;

    /* 2. Validate persistent SMS V2 config in bytes 756..799 */
    SmsV2PersistNv *p = sms_v2_persist();
    if (p->magic != SMSV2_PERSIST_MAGIC || p->version != 1u || p->crc16 != persist_calc_crc(p)) {
        /* First boot upgrading from stock 200-SMS uint32[200] format: clear NV17 & NV8 cleanly */
        uint8 *nv17 = (uint8 *)MMISMS_RAM_NV17_ADDR;
        sdk_SCI_MEMCLR(nv17, 756u);
        uint8 *nv8 = (uint8 *)sdk_SCI_ALLOCA(200u, __FILE__, __LINE__);
        if (nv8) {
            sdk_SCI_MEMCLR(nv8, 200u);
            sdk_MMINV_Write(NV_SMS_LOCK_ITEM_ID, nv8);
            sdk_SCI_FREE(nv8, __FILE__, __LINE__);
        }
        sms_v2_persist_init_defaults();
        sms_v2_persist_save();
    }
}

SmsV2Runtime *sms_v2_rt(void) {
    volatile uint32 *slot = (volatile uint32 *)SMSV2_RT_PTR_ADDR;
    SmsV2Runtime *rt = (SmsV2Runtime *)(*slot);
    if (!rt) {
        rt = (SmsV2Runtime *)sdk_SCI_ALLOCA((uint32)sizeof(SmsV2Runtime), __FILE__, __LINE__);
        if (rt) {
            sdk_SCI_MEMCLR(rt, (uint32)sizeof(SmsV2Runtime));
            rt->initialized     = 1;
            rt->list_sel        = -1;
            rt->msg_focus       = -1;
            rt->async_body_idx  = 0xFFFFu;
            rt->cur_input_mode  = sms_v2_persist()->input_mode;
            *slot = (uint32)rt;
        }
    }
    return rt;
}

uint16 sms_v2_next_seq(void) {
    SmsV2PersistNv *p = sms_v2_persist();
    if (p->magic != SMSV2_PERSIST_MAGIC) {
        sms_v2_persist_init_defaults();
    }
    p->seq_counter++;
    if (p->seq_counter == 0u) {
        p->seq_counter = 1u;
    }
    p->crc16 = persist_calc_crc(p);
    return p->seq_counter;
}

/* NV_SMS[8]: 200 bytes = 1600 bits -> 1 bit per ME record (0..1499) */
uint8 sms_v2_nv8_get_bit(uint16 rec_id) {
    if (rec_id >= MMISMS_MAX_ME_NUM_V2) return 0u;
    uint8 nv8[200];
    sdk_SCI_MEMCLR(nv8, sizeof(nv8));
    if (sdk_MMINV_Read(NV_SMS_LOCK_ITEM_ID, nv8) != 0u) {
        /* Fallback read returned error -> return 0 */
    }
    return (uint8)((nv8[rec_id >> 3] >> (rec_id & 7u)) & 1u);
}

void sms_v2_nv8_set_bit(uint16 rec_id, uint8 val) {
    if (rec_id >= MMISMS_MAX_ME_NUM_V2) return;
    uint8 nv8[200];
    sdk_SCI_MEMCLR(nv8, sizeof(nv8));
    sdk_MMINV_Read(NV_SMS_LOCK_ITEM_ID, nv8);
    if (val) {
        nv8[rec_id >> 3] |= (uint8)(1u << (rec_id & 7u));
    } else {
        nv8[rec_id >> 3] &= (uint8)~(1u << (rec_id & 7u));
    }
    sdk_MMINV_Write(NV_SMS_LOCK_ITEM_ID, nv8);
}

/* Cached wrapper called by hooked NV8 functions if needed */
uint8 sms_v2_get_lock_nv8(uint16 rec_id) {
    return sms_v2_nv8_get_bit(rec_id);
}

void sms_v2_set_lock_nv8(uint16 rec_id, uint8 val) {
    sms_v2_nv8_set_bit(rec_id, val);
}

/* NV_SMS[17]: 750 bytes = 1500 nibbles (4 bits per ME record, bytes 0..749) */
uint8 sms_v2_nv17_get_nibble(uint16 rec_id) {
    if (rec_id >= MMISMS_MAX_ME_NUM_V2) return 0u;
    const volatile uint8 *ram = (const volatile uint8 *)MMISMS_RAM_NV17_ADDR;
    uint8 b = ram[rec_id >> 1];
    return (rec_id & 1u) ? (uint8)((b >> 4) & 0x0Fu) : (uint8)(b & 0x0Fu);
}

void sms_v2_nv17_set_nibble(uint16 rec_id, uint8 nib) {
    if (rec_id >= MMISMS_MAX_ME_NUM_V2) return;
    volatile uint8 *ram = (volatile uint8 *)MMISMS_RAM_NV17_ADDR;
    uint8 b = ram[rec_id >> 1];
    nib &= 0x0Fu;
    if (rec_id & 1u) {
        ram[rec_id >> 1] = (uint8)((b & 0x0Fu) | (nib << 4));
    } else {
        ram[rec_id >> 1] = (uint8)((b & 0xF0u) | nib);
    }
}

/* Hook stubs replacement functions called from ROM inline hooks */
uint32 sms_v2_nv17_get_compat(uint16 rec_id) {
    return (uint32)sms_v2_nv17_get_nibble(rec_id);
}

void sms_v2_nv17_set_compat(uint16 rec_id, uint32 val) {
    sms_v2_nv17_set_nibble(rec_id, (uint8)(val & 0x0Fu));
    sms_v2_persist_save();
}
