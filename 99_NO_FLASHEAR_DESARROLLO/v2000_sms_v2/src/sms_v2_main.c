#include "sms_v2.h"
#ifndef V2000_HOST_SIM /* el simulador host no incluye las apps de calendario */
#include "../apps/hebrew_cal/hebrew_cal.h"
#include "../apps/zmanim/zmanim.h"
#include "../apps/epub_reader/epub_reader.h"
#include "../apps/games/games_app.h"
#endif

/* =========================================================================
 * Stock V05 Entry Points, NV1500/RTC Bridges & Hook Trampolines
 * Zero .data / zero .bss compliant.
 * ========================================================================= */

#ifndef V2000_HOST_SIM
/* Freestanding intrinsics emitted by GCC struct copies/clears */
__attribute__((used)) void *memcpy(void *dst, const void *src, size_t n) {
    uint8 *d = (uint8 *)dst;
    const uint8 *s = (const uint8 *)src;
    while (n--) *d++ = *s++;
    return dst;
}

__attribute__((used)) void *memmove(void *dst, const void *src, size_t n) {
    uint8 *d = (uint8 *)dst;
    const uint8 *s = (const uint8 *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

__attribute__((used)) void *memset(void *dst, int c, size_t n) {
    uint8 *d = (uint8 *)dst;
    uint8 v = (uint8)c;
    while (n--) *d++ = v;
    return dst;
}

#endif /* !V2000_HOST_SIM */

/* Classic SMS main menu window ID (verified at 0x88b72ce8) */
#define MMISMS_CLASSIC_MAINMENU_WIN_ID 0x00000043u

static uint8 main_str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a++ != *b++) return 0u;
    }
    return (*a == *b) ? 1u : 0u;
}

/* F1 Font Scale Rule (replaces GUI_ConvertSize @ 0x8801bd34):
 * sizes <= 16 unchanged; size >= 200 capped at 200;
 * sizes > 16 scaled via 16 + ((size - 16) * 3 + 4) / 8 (38->24, 30->21, 56->31). */
uint16 sms_v2_hook_font_conv(uint16 size) {
    uint32 r = (uint32)size;
    if (r >= 200u) return 200u;
    if (r > 16u) {
        r = 16u + (((r - 16u) * 3u + 4u) >> 3);
    }
    return (uint16)r;
}

/* Resume Stock EnterMainSms (0x8836f6d2) when SMS subsystem is not yet ready */
#ifdef V2000_HOST_SIM
static void enter_main_stock_resume(void) { }
#else
__attribute__((naked)) static void enter_main_stock_resume(void) {
    __asm__ volatile(
        ".syntax unified\n\t"
        ".thumb\n\t"
        "movs   r0, #0x43\n\t"
        "push   {r4, lr}\n\t"
        "ldr    r12, =0x8836f6d7\n\t"
        "bx     r12\n\t"
    );
}
#endif

void sms_v2_hook_enter_main(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (rt && rt->allow_classic_once) {
        rt->allow_classic_once = 0u;
        sdk_EnterClassicSms(0u);
        return;
    }
    sms_v2_open_list();
}

void sms_v2_hook_enter_main_pre(void) {
    SmsV2Runtime *rt = (SmsV2Runtime *)(*(volatile uint32 *)SMSV2_RT_PTR_ADDR);
    if (rt && rt->allow_classic_once) {
        rt->allow_classic_once = 0u;
        sdk_EnterClassicSms(0u);
        return;
    }
    if (!sdk_SMS_IsInit() || !sdk_SMS_IsOrderReady()) {
        enter_main_stock_resume();
        return;
    }
    sms_v2_open_list();
}

uint8 sms_v2_hook_enter_box(uint32 box_type) {
    (void)box_type;
    SmsV2Runtime *rt = sms_v2_rt();
    if ((rt && rt->allow_classic_once) ||
        msdk_mmk_is_open_win(MMI_WIN_ID(MMISMS_CLASSIC_MAINMENU_WIN_ID)) ||
        msdk_mmk_is_open_win(MMI_WIN_ID(0x00070043u))) {
        if (rt) rt->allow_classic_once = 0u;
        return 1u; /* Fall through to classic folder box */
    }
    sms_v2_open_list();
    return 0u;
}

void sms_v2_hook_enter_new_sms(void) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (!rt) return;
    sms_v2_open_compose("", PNULL, 0u);
}

/* Open a message directly inside its conversation thread (hooks 0x88390930 & 0x883909AC) */
void sms_v2_hook_show_msg(void *read_buf) {
    (void)read_buf;
    MMISMS_STATE_T *st = sdk_GetCurOrderId();
    if (st && ((uint32)st >> 28) == 8u) {
        char raw[SMSV2_NUM_MAX], key[SMSV2_KEY_MAX];
        sms_v2_node_addr(st, raw, sizeof(raw)); /* tambien remitentes alfanumericos (SUBE, bancos) */
        if (raw[0]) {
            sms_v2_normalize_number(raw, key, sizeof(key));
            sms_v2_open_thread(key, raw);
            return;
        }
    }
    sms_v2_open_list();
}

static uint32 find_newest_unread(char *key_out, char *raw_out, uint32 *distinct_senders) {
    key_out[0] = '\0';
    raw_out[0] = '\0';
    if (distinct_senders) *distinct_senders = 0u;
    if (!sdk_SMS_IsInit() && !sdk_SMS_IsOrderReady()) return 0u;

    uint16 cnt = sdk_GetBoxCount(1u);
    if (cnt > SMSV2_INDEX_MAX) cnt = SMSV2_INDEX_MAX;

    uint32 best_t = 0u, any = 0u, unread_t = 0u, unread_any = 0u, dcnt = 0u;
    char first_k[SMSV2_KEY_MAX], best_k[SMSV2_KEY_MAX], best_raw[SMSV2_NUM_MAX];
    sdk_SCI_MEMCLR(first_k, sizeof(first_k));
    sdk_SCI_MEMCLR(best_k, sizeof(best_k));
    sdk_SCI_MEMCLR(best_raw, sizeof(best_raw));

    MMISMS_STATE_T *st = PNULL;
    for (uint16 i = 0u; i < cnt; i++) {
        /* seguir la lista: GetOrderByBox cuenta desde el principio cada vez */
        st = (st && ((uint32)st->next_ptr >> 28) == 8u) ? st->next_ptr : sdk_GetOrderByBox(1u, i);
        if (!st || ((uint32)st >> 28) != 8u) break;
        if (STATE_BOX(st->flag) != 0u) continue;
        char raw[SMSV2_NUM_MAX], k[SMSV2_KEY_MAX];
        /* Antes se salteaban los remitentes alfanumericos (GetAddrByOrder devuelve 0 para ellos) y
         * "Leer" abria la conversacion equivocada. */
        sms_v2_node_addr(st, raw, sizeof(raw));
        sms_v2_normalize_number(raw, k, sizeof(k));
        uint32 tm = st->time;
        uint8 mo_mt = (uint8)STATE_MO_MT(st->flag);
        if (mo_mt == MMISMS_MT_NOT_READ || mo_mt == MMISMS_MT_SR_NOT_READ) {
            if (!first_k[0]) {
                uint32 j = 0u;
                while (k[j] && j + 1u < SMSV2_KEY_MAX) { first_k[j] = k[j]; j++; }
                first_k[j] = '\0';
                dcnt = 1u;
            } else if (!main_str_eq(first_k, k)) {
                dcnt = 2u;
            }
            if (!unread_any || tm >= unread_t) {
                unread_any = 1u;
                unread_t = tm;
                uint32 j = 0u;
                while (k[j] && j + 1u < SMSV2_KEY_MAX) { best_k[j] = k[j]; j++; }
                best_k[j] = '\0';
                j = 0u;
                while (raw[j] && j + 1u < SMSV2_NUM_MAX) { best_raw[j] = raw[j]; j++; }
                best_raw[j] = '\0';
            }
        }
        if (!any || tm >= best_t) {
            any = 1u;
            best_t = tm;
            if (!unread_any) {
                uint32 j = 0u;
                while (k[j] && j + 1u < SMSV2_KEY_MAX) { best_k[j] = k[j]; j++; }
                best_k[j] = '\0';
                j = 0u;
                while (raw[j] && j + 1u < SMSV2_NUM_MAX) { best_raw[j] = raw[j]; j++; }
                best_raw[j] = '\0';
            }
        }
    }

    if (distinct_senders) *distinct_senders = dcnt;
    if (!unread_any && !any) return 0u;
    for (uint32 j = 0u; j < SMSV2_KEY_MAX; j++) { key_out[j] = best_k[j]; if (!best_k[j]) break; }
    for (uint32 j = 0u; j < SMSV2_NUM_MAX; j++) { raw_out[j] = best_raw[j]; if (!best_raw[j]) break; }
    return 1u;
}

/* Hook for New SMS Alert 'Leer' (0x885C88E2, bypasses Stock crasher 0x88B3C686) */
void sms_v2_hook_alert_read(void) {
    char key[SMSV2_KEY_MAX], raw[SMSV2_NUM_MAX];
    uint32 dcnt = 0u;
    if (find_newest_unread(key, raw, &dcnt) && dcnt <= 1u && key[0]) {
        sms_v2_open_thread(key, raw);
        return;
    }
    sms_v2_open_list();
}

/* Hook for Incoming SMS Alert Prompt (0x885C8B82): live-refresh open UI & suppress popup if reading same thread */
void sms_v2_hook_incoming_refresh(void) {
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_LIST)) {
        msdk_mmk_post_win_msg(WIN_ID_SMSV2_LIST, MSG_SMSV2_CHAT_REFRESH, PNULL, 0u);
    }
    if (msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
        msdk_mmk_post_win_msg(WIN_ID_SMSV2_THREAD, MSG_SMSV2_CHAT_REFRESH, PNULL, 0u);
    }
    if (msdk_mmk_is_focus_win(WIN_ID_SMSV2_THREAD)) {
        SmsV2Runtime *rt = (SmsV2Runtime *)(*(volatile uint32 *)SMSV2_RT_PTR_ADDR);
        if (rt) {
            char key[SMSV2_KEY_MAX], raw[SMSV2_NUM_MAX];
            uint32 dcnt = 0u;
            if (find_newest_unread(key, raw, &dcnt) && main_str_eq(key, rt->cur_key)) {
                return;
            }
        }
    }
    sdk_ShowNewMsgPrompt();
}

/* Hook for WriteNewMessageWithData (0x88388FF0): opens Compose V2 prefilled (e.g. Call Logs -> Write SMS / Forward) */
void sms_v2_hook_write_with_data(uint32 dual_sys, const MMI_STRING_T *msg, uint32 arg2, const uint8 *dest_num, uint16 dest_len) {
    SmsV2Runtime *rt = sms_v2_rt();
    if (rt && rt->allow_classic_once) {
        rt->allow_classic_once = 0u;
        sdk_WriteMsgWithData_Stock(dual_sys, msg, arg2, dest_num, dest_len);
        return;
    }
    char num[SMSV2_NUM_MAX];
    sdk_SCI_MEMCLR(num, sizeof(num));
    if (dest_num) {
        uint16 lim = dest_len ? dest_len : (SMSV2_NUM_MAX - 1u);
        if (lim >= SMSV2_NUM_MAX) lim = SMSV2_NUM_MAX - 1u;
        uint16 i = 0u;
        for (; i < lim && dest_num[i]; i++) {
            num[i] = (char)dest_num[i];
        }
        num[i] = '\0';
    }
    const wchar *wptr = (msg && msg->wstr_ptr) ? msg->wstr_ptr : PNULL;
    uint16 wlen = (msg && msg->wstr_len) ? msg->wstr_len : 0u;
    sms_v2_open_compose(num, wptr, wlen);
}

/* --- Hook 1: Post-NV17 Boot Init (replaces blx SCI_FREE at 0x885e7d20) --- */
void sms_v2_hook_boot_post_nv17(void *ptr, const char *file, uint32 line) {
    sdk_SCI_FREE(ptr, file, line);
    sms_v2_cold_boot_init();
}

/* --- Hook 2 & 3: NV1500 Capacity, NV[8] Lock Bitfield, NV[17] Nibbles --- */
uint32 sms_v2_hook_get_max_me(uint16 *max_out) {
    if (max_out) {
        *max_out = (uint16)MMISMS_MAX_ME_NUM_V2; /* 1500 */
    }
    return 1u;
}

void sms_v2_hook_nv17_write(const void *buf) {
    if (!buf) return;
    if ((uint32)buf != MMISMS_RAM_NV17_ADDR) {
        sdk_SCI_MEMCPY((void *)MMISMS_RAM_NV17_ADDR, buf, 750u);
    }
    sms_v2_persist_save();
}

uint32 sms_v2_hook_nv8_get(uint16 rec_id) {
    return (uint32)sms_v2_get_lock_nv8(rec_id);
}

void sms_v2_hook_nv8_set(uint16 rec_id, uint32 val) {
    sms_v2_set_lock_nv8(rec_id, (uint8)(val ? 1u : 0u));
}

void sms_v2_hook_set_folder_nibble(uint16 rec_id, uint32 folder) {
    sms_v2_nv17_set_compat(rec_id, folder);
}

void sms_v2_hook_set_folder_nibble_fast(uint16 rec_id, uint32 folder) {
    sms_v2_nv17_set_nibble(rec_id, (uint8)(folder & 0x0Fu));
}

/* 5.o acceso a NV17: la rutina de borrado de Stock (0x880b61e0) leia nv17[rec] como uint32[200].
 * Con nibbles y rec_id hasta 1499 leia otro dato y no limpiaba la carpeta del SMS borrado. */
uint32 sms_v2_hook_get_folder_nibble(uint16 rec_id) {
    return (uint32)sms_v2_nv17_get_nibble(rec_id);
}

/* Safe replacement for stock MMISMS_SetSmsLockByList (0x88b3d910) avoiding stack bloat */
uint32 sms_v2_hook_nv8_lock_list(MMISMS_STATE_T *st, uint32 is_lock) {
    uint8 *nv8 = (uint8 *)sdk_SCI_ALLOCA(200u, __FILE__, __LINE__);
    if (!nv8) return 0u;
    sdk_SCI_MEMCLR(nv8, 200u);
    uint8 nv8_loaded = 0u;
    uint32 dirty = 0u;
    uint32 lock_bit = is_lock ? 1u : 0u;

    typedef uint32 (*FnSimCheck)(void);
    typedef void   (*FnSimLock)(uint16, uint8);
    FnSimCheck sim_busy   = (FnSimCheck)0x88af2cd3u;
    FnSimLock  sim_lock1  = (FnSimLock)0x885b6b53u;
    FnSimLock  sim_lock2  = (FnSimLock)0x88b599e5u;
    FnSimLock  sim_done2  = (FnSimLock)0x88b56769u;
    FnSimLock  sim_lock3  = (FnSimLock)0x88b5827du;

    MMISMS_STATE_T *cur = st;
    uint32 g1 = 0u;
    while (cur && ((uint32)cur >> 28) == 8u && g1++ < 2200u) {
        if ((cur->flag & 0x8000u) != 0u) {
            uint32 box = STATE_BOX(cur->flag);
            if (box == 0u) {
                MMISMS_STATE_T *seg = cur;
                uint32 g2 = 0u;
                while (seg && ((uint32)seg >> 28) == 8u && g2++ < 64u) {
                    seg->flag &= ~0x8000u;
                    if (STATE_STORAGE(seg->flag) == MN_SMS_STORAGE_ME) {
                        if (!nv8_loaded) {
                            sdk_MMINV_Read(NV_SMS_LOCK_ITEM_ID, nv8);
                            nv8_loaded = 1u;
                        }
                        uint16 rid = seg->record_id;
                        if (rid < MMISMS_MAX_ME_NUM_V2) {
                            if (lock_bit) nv8[rid >> 3] |= (uint8)(1u << (rid & 7u));
                            else          nv8[rid >> 3] &= (uint8)~(1u << (rid & 7u));
                        }
                        if (lock_bit) seg->flag |= 0x10000u;
                        else          seg->flag &= ~0x10000u;
                        dirty |= 1u;
                    }
                    seg = seg->longsms_next;
                }
            } else if (box == 1u) {
                cur->flag &= ~0x8000u;
                if (sim_busy() == 0u) {
                    if (lock_bit) cur->flag |= 0x10000u; else cur->flag &= ~0x10000u;
                    sim_lock1(cur->record_id, (uint8)lock_bit);
                    dirty |= 2u;
                }
            } else if (box == 2u) {
                cur->flag &= ~0x8000u;
                if (sim_busy() == 0u) {
                    if (lock_bit) cur->flag |= 0x10000u; else cur->flag &= ~0x10000u;
                    sim_lock2(cur->record_id, (uint8)lock_bit);
                    sim_done2(0u, 0u);
                    dirty |= 4u;
                }
            } else if (box == 3u || box == 4u) { /* la tabla de Stock (0x88b3d94c) manda los dos al mismo lugar */
                cur->flag &= ~0x8000u;
                if (sim_busy() == 0u) {
                    if (lock_bit) cur->flag |= 0x10000u; else cur->flag &= ~0x10000u;
                    sim_lock3(cur->record_id, (uint8)lock_bit);
                    dirty |= 8u;
                }
            }
        }
        cur = cur->next_ptr;
    }

    if ((dirty & 1u) != 0u && nv8_loaded) {
        sdk_MMINV_Write(NV_SMS_LOCK_ITEM_ID, nv8);
    }
    sdk_SCI_FREE(nv8, __FILE__, __LINE__);
    return dirty;
}

/* --- Hook 4: BootRead Local RTC Recovery + Folder Nibble Read --- */
uint32 sms_v2_hook_bootread_me(uint16 rec_id, uint32 *time_ptr) {
    if (time_ptr) {
        uint16 seq = 0u;
        uint32 eff = sms_v2_get_effective_time(rec_id, *time_ptr, &seq);
        if (eff != 0u) {
            *time_ptr = eff;
        }
    }
    return (uint32)sms_v2_nv17_get_nibble(rec_id);
}

#ifndef V2000_HOST_SIM /* de aca en adelante: trampolines ARM y direcciones crudas de Stock */
/* --- Hook 5: Signal Switch Wrappers (Send CNF / Incoming MT / Status Report) --- */
#define SMS_OP_ESTADO(op) ((uint32 *)((op) + 0x1504u)) /* 1 guardando, 2 en espera, 3 mandando, 4 no se pudo */
void sms_v2_hook_send_cnf(const uint8 *sig) {
    typedef void (*FnStockSendCnf)(const void *);
    typedef uint8 *(*FnCurOp)(uint32 tipo);
    typedef uint32 (*FnHasNext)(const void *);
    uint8 *volatile *actual = (uint8 *volatile *)0x81ad224cu; /* operacion de SMS en curso */
    uint8 *op = PNULL, quedan = 0u;
    uint32 cause = 1u, sim = 0u, sigue = 0u;
    if (sig) {
        cause = *(const uint32 *)(sig + 0x10u);
        sim   = *(const uint32 *)(sig + 0x18u);
        op    = ((FnCurOp)0x88b3f6f9u)(3u);
        /* Un SMS largo se confirma parte por parte. Mirar ANTES de Stock (que ya manda la que sigue)
         * si falta alguna, con su misma pregunta: 0x88b40962 usa esta para decidir. */
        if (op && cause == 0u && ((FnHasNext)0x88b3f769u)(op + 0x1cu)) sigue = 1u;
        if (op) quedan = op[1];
        /* 0x88b40e80 solo reintenta con estado 3 ("mandando"). A un SMS que espero su turno detras de otro, Stock
         * lo manda dejandolo en 2 ("en espera"): sin reintento y sin aviso. Sin copia guardada (+0x1c), el que
         * no espero va en 3 (0x88b402b8): ponerlo igual. */
        if (op && cause != 0u && op == *actual && op[0x1cu] == 0u && *SMS_OP_ESTADO(op) == 2u) *SMS_OP_ESTADO(op) = 3u;
    }
    ((FnStockSendCnf)0x88b40f37u)(sig);
    if (!sig || sigue) return;
    /* Con señal mala Stock insiste solo hasta 3 veces (0x88b42108 gasta uno de op[1] y vuelve a mandar): todavia
     * no fallo. Ofrecer ahora la otra SIM podia mandarlo dos veces. */
    if (op && cause != 0u && quedan > 0u && *actual == op && op[1] == (uint8)(quedan - 1u) &&
        *SMS_OP_ESTADO(op) == 3u) return;
    sms_v2_on_send_cnf((cause == 0u) ? 1u : 0u, sim);
}

/* Confirmacion de un cambio de estado o borrado: es el reloj de los trabajos largos */
void sms_v2_hook_status_cnf(const void *sig) {
    typedef void (*FnStockStatusCnf)(const void *);
    ((FnStockStatusCnf)0x880b6341u)(sig);
    sms_v2_on_status_cnf();
}

/* Los no leidos estan en dos sublistas, ordenadas por la hora de la red. Un SMS con hora vieja entra en el medio:
 * mirar si cambio el primero no alcanza. bits = un bit por registro; con buscar = 1 devuelve el que no estaba. */
static MMISMS_STATE_T *recorrer_no_leidos(uint32 *bits, uint8 buscar) {
    for (uint32 l = 0xC4u; l <= 0xC8u; l += 4u) {
        MMISMS_STATE_T *cur = *(MMISMS_STATE_T * volatile *)(MMISMS_ORDER_LIST_ADDR + l);
        for (uint32 g = 0u; cur && ((uint32)cur >> 28) == 8u && g < 2000u; g++, cur = cur->next_ptr) {
            MMISMS_STATE_T *seg = cur;
            for (uint32 k = 0u; seg && ((uint32)seg >> 28) == 8u && k < 8u; k++, seg = seg->longsms_next) {
                uint32 r = seg->record_id;
                if (STATE_STORAGE(seg->flag) != MN_SMS_STORAGE_ME || r >= MMISMS_MAX_ME_NUM_V2) continue;
                if (!buscar) bits[r >> 5] |= 1u << (r & 31u);
                else if (!(bits[r >> 5] & (1u << (r & 31u)))) return seg;
            }
        }
    }
    return PNULL;
}

uint32 sms_v2_hook_sms_ind(const uint8 *sig) {
    typedef uint32 (*FnStockSmsInd)(const void *);
    uint32 estaban[(MMISMS_MAX_ME_NUM_V2 + 31u) / 32u];
    sdk_SCI_MEMCLR(estaban, sizeof(estaban));
    (void)recorrer_no_leidos(estaban, 0u);
    uint32 res = ((FnStockSmsInd)0x885c6ea9u)(sig);
    MMISMS_STATE_T *nuevo = recorrer_no_leidos(estaban, 1u);
    if (nuevo) {
        sms_v2_on_incoming_sms_order(nuevo);
    } else if (msdk_mmk_is_open_win(WIN_ID_SMSV2_LIST) || msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD)) {
        MmiWinId win = msdk_mmk_is_open_win(WIN_ID_SMSV2_THREAD) ? WIN_ID_SMSV2_THREAD : WIN_ID_SMSV2_LIST;
        msdk_mmk_post_win_msg(win, MSG_SMSV2_REFRESH, PNULL, 0u);
    }
    return res;
}

void sms_v2_hook_status_rep(const void *sig) {
    typedef void (*FnStockStatusRep)(const void *);
    ((FnStockStatusRep)0x885c72d3u)(sig);
    sms_v2_on_status_report(sig);
}

/* --- Hook 6: Naked Trampoline for EnterMessageBoxWin (0x8838b124) --- */
__attribute__((naked)) static void enter_box_stock_resume(uint32 box_type __attribute__((unused))) {
    __asm__ volatile(
        ".syntax unified\n\t"
        ".thumb\n\t"
        "push.w {r4, r5, r6, r7, r8, lr}\n\t"
        "ldr    r1, =0x8838b51c\n\t"
        "mov    r4, r0\n\t"
        "ldr    r12, =0x8838b12d\n\t"
        "bx     r12\n\t"
    );
}

void sms_v2_hook_enter_box_entry(uint32 box_type) {
    if (sms_v2_hook_enter_box(box_type)) {
        enter_box_stock_resume(box_type);
    }
}

/* =========================================================================
 * MainMenu Extension (9 Stock Items -> 13 Items: +Cal. Hebreo, +Zmanim, +Lector, +Juegos)
 * Stride = 24 bytes per item matching Stock table at 0x8841565c.
 * ========================================================================= */

typedef struct {
    uint32 menu_id;
    uint32 text_id;
    uint32 icon_id;
    uint32 active_icon_id;
    uint32 enter_func;
    uint32 arg0;
} V2000MainMenuRawItem;

static const wchar k_mm_hebcal_lbl[] = { 'C','a','l','.',' ','H','e','b','r','e','o', 0 };
static const wchar k_mm_zmanim_lbl[] = { 'Z','m','a','n','i','m', 0 };
static const wchar k_mm_reader_lbl[] = { 'L','e','c','t','o','r', 0 };
static const wchar k_mm_games_lbl[]  = { 'J','u','e','g','o','s', 0 };

const V2000MainMenuRawItem g_v2000_mainmenu_table[13] = {
    { 0x00000016u, 0x40000006u, 0x400000D1u, 0x400000DAu, 0x883E53B5u, 0u },
    { 0x00000024u, 0x40000DD3u, 0x400000C1u, 0x400000DAu, 0x883E53A9u, 0u },
    { 0x00000008u, 0x40000005u, 0x400000D5u, 0x400000DAu, 0x883E53B9u, 0u },
    { 0x00000001u, 0x40000DDBu, 0x400000D8u, 0x400000DAu, 0x883E53CDu, 0u },
    { 0x00000004u, 0x40000007u, 0x400000D6u, 0x400000DAu, 0x883E53C1u, 0u },
    { 0x00000006u, 0x40000B4Cu, 0x400000D4u, 0x400000DAu, 0x883E53B1u, 0u },
    { 0x00000019u, 0x40000DC9u, 0x400000C8u, 0x400000DAu, 0x883E53BDu, 0u },
    { 0x00000022u, 0x40000DBCu, 0x400000C9u, 0x400000DAu, 0x883E53C9u, 0u },
    { 0x00000002u, 0x40000DE2u, 0x400000D9u, 0x400000DAu, 0x883E53C5u, 0u },
    { 0x00000051u, 0u,          0x400000BEu, 0x400000DAu, (uint32)hebrew_cal_menu_entry,  0u },
    { 0x00000052u, 0u,          0x400000C5u, 0x400000DAu, (uint32)zmanim_menu_entry,      0u },
    { 0x00000053u, 0u,          0x400000CEu, 0x400000DAu, (uint32)epub_reader_menu_entry, 0u },
    { 0x00000054u, 0u,          0x400000CFu, 0x400000DAu, (uint32)games_menu_entry,       0u }
};

uint32 v2000_hook_mainmenu_get_item(uint32 menu_id, uint32 group_id, uint32 *item_out) {
    if (group_id == 0u && menu_id >= 0x51u && menu_id <= 0x54u) {
        if (!item_out) return 0u;
        sdk_SCI_MEMCLR(item_out, 64u);
        const wchar *lbl = k_mm_hebcal_lbl;
        uint32 len       = 11u;
        uint32 icon_id   = 0x400000BEu;
        uint32 fn        = (uint32)hebrew_cal_menu_entry | 1u;
        if (menu_id == 0x52u) {
            lbl = k_mm_zmanim_lbl; len = 6u; icon_id = 0x400000C5u; fn = (uint32)zmanim_menu_entry | 1u;
        } else if (menu_id == 0x53u) {
            lbl = k_mm_reader_lbl; len = 6u; icon_id = 0x400000CEu; fn = (uint32)epub_reader_menu_entry | 1u;
        } else if (menu_id == 0x54u) {
            lbl = k_mm_games_lbl;  len = 6u; icon_id = 0x400000CFu; fn = (uint32)games_menu_entry | 1u;
        }
        item_out[0]  = group_id;     /* +0x00: group_id (matches Stock strd r1, sl, [r4]) */
        item_out[1]  = menu_id;      /* +0x04: menu_id */
        item_out[2]  = 2u;           /* +0x08: MMIMAINMENU_TEXT_TYPE_BUFFER */
        item_out[3]  = (uint32)lbl;  /* +0x0c: wstr ptr */
        item_out[4]  = len;          /* +0x10: char_len (low 16 bits read via ldrh) */
        item_out[5]  = 1u;           /* +0x14: static item flag */
        item_out[6]  = icon_id;      /* +0x18: 60x60 mod[1] icon */
        item_out[8]  = 1u;           /* +0x20: active icon type */
        item_out[9]  = 0x400000DAu;  /* +0x24: slot[217] focus ring */
        item_out[11] = fn;           /* +0x2c: enter function (Thumb) */
        item_out[13] = 0u;           /* +0x34: user arg0 */
        return 1u;
    }
    return sdk_MainMenu_GetStaticItemData(menu_id, group_id, item_out);
}
#endif /* !V2000_HOST_SIM */
