#include "v09_sdk.h"

/* =========================================================================
 * UNIWA V2000 (G3_AR / V09) Maximum Safe Phone (ME) SMS Storage: 1,500 SMS
 *
 * Verified Hardware & Kernel Limits:
 * - EXEC_KERNEL_IMAGE MNSMS hard ceiling: MN_NEW_SMS_IN_NV_MAX_NUM = 0x5DC = 1500
 *   (Kernel static RAM array 0x81967C88[1500]; SCI_ASSERT <= 1500)
 * - Kernel UserNV partition (0x1000001A): 4.00 MB (4096 KB), accepts IDs 0xC350..0xFFFF
 *   1500 SMS * ~248 B = 372 KB (< 10% of UserNV partition).
 * - OrderList pool allocator (0x880AC67A): dynamic heap 120 B/node (~206 KB for 1760 nodes).
 * - G3 SMSX (0x88F98000): walks up to 4,000 order-list nodes, 300 threads x 300 msgs/thread.
 *
 * Zero-Collision UserNV ID Map:
 * - rec_id   0.. 199 -> 0xC380 + rec_id         (0xC380..0xC447, keeps existing 200 SMS)
 * - rec_id 200..1499 -> 0xD000 + (rec_id - 200) (0xD000..0xD513, 0 refs in V09/G3/ALT/Kernel)
 * - NEVER touches G3 NV (0xC448..0xC5BC), JarLock NV (0xC5C0), or Contacts (0xCB50..0xCF48).
 *
 * Compact Metadata Layouts (Zero NV item resize required):
 * - NV[8]  (0x00070008, 200 B): 1-bit packed lock flags -> supports 1,600 SMS (uses 188 B)
 * - NV[17] (0x00070011, 800 B @ 0x81ACD98C): 4-bit packed folder nibbles -> supports 1,500 SMS
 *   in bytes 0..749, with legacy uint32[200] auto-migration marker '15NV' at bytes 796..799.
 *
 * Hard Constraints:
 * - .data == 0, .bss == 0, stack <= 512 B per function, -ffixed-r9, -Werror
 * ========================================================================= */

static void sms_memclr(void *dst, uint32 n) {
    volatile uint8 *p = (volatile uint8 *)dst;
    while (n-- > 0u) {
        *p++ = 0u;
    }
}

static uint16 sms1500_rec_to_nvid(uint16 rec_id) {
    if (rec_id < SMS1500_STOCK_COUNT) {
        return (uint16)(SMS1500_NV_BASE_LO + rec_id);
    }
    return (uint16)(SMS1500_NV_BASE_HI + (rec_id - SMS1500_STOCK_COUNT));
}

/* --- 1. MNSMS NV Callbacks (0x882DB516 / 0x882DB550 / 0x882DB572 / 0x882DB588) --- */

/* Replaces 0x882DB572: BOOLEAN MMISMS_NV_GetMaxSmsNum(uint16 *max_num_ptr) */
uint32 sms1500_get_max_nv_sms(uint16 *max_num_ptr) {
    if (max_num_ptr != PNULL) {
        *max_num_ptr = SMS1500_MAX_ME_SMS;
    }
    return 1u;
}

/* Replaces 0x882DB516: BOOLEAN MMISMS_NV_ReadSmsItem(uint16 rec_id, uint8 *buf) */
uint32 sms1500_read_nv_sms(uint16 rec_id, void *buf) {
    uint16 nv_id;
    if (buf == PNULL || rec_id >= SMS1500_MAX_ME_SMS) {
        return 0u;
    }
    sms_memclr(buf, SMS1500_ITEM_SIZE);
    nv_id = sms1500_rec_to_nvid(rec_id);
    return (v09_EFS_NvitemRead(nv_id, SMS1500_ITEM_SIZE, buf) == 0u) ? 1u : 0u;
}

/* Replaces 0x882DB550: BOOLEAN MMISMS_NV_WriteSmsItem(BOOLEAN is_async, uint16 rec_id, const uint8 *buf)
 * Exact Stock V09 polarity (0x882DB554): sync = (is_async == 0) ? 1 : 0. */
uint32 sms1500_write_nv_sms(uint32 is_async, uint16 rec_id, const void *buf) {
    uint16 nv_id;
    uint32 sync;
    if (buf == PNULL || rec_id >= SMS1500_MAX_ME_SMS) {
        return 0u;
    }
    nv_id = sms1500_rec_to_nvid(rec_id);
    sync = (is_async == 0u) ? 1u : 0u;
    return (v09_EFS_NvitemWrite(nv_id, SMS1500_ITEM_SIZE, buf, sync) == 0u) ? 1u : 0u;
}

/* Replaces 0x882DB588: BOOLEAN MMISMS_NV_DelAllSmsItem(uint16 count)
 * Splits erase into [0xC380..0xC447] and [0xD000..0xD513] so G3 NV (0xC448..0xC5BC),
 * JarLock NV (0xC5C0), and Contacts (0xCB50..0xCF48) are NEVER wiped! */
uint32 sms1500_del_all_nv_sms(uint16 count) {
    uint16 lo_cnt, hi_cnt;
    uint32 err_lo, err_hi = 0u;
    if (count == 0u) {
        return 1u;
    }
    if (count > SMS1500_MAX_ME_SMS) {
        count = SMS1500_MAX_ME_SMS;
    }
    lo_cnt = (count > SMS1500_STOCK_COUNT) ? SMS1500_STOCK_COUNT : count;
    err_lo = v09_EFS_NvitemDeleteRange(SMS1500_NV_BASE_LO,
                                       (uint16)(SMS1500_NV_BASE_LO + lo_cnt - 1u));
    if (count > SMS1500_STOCK_COUNT) {
        hi_cnt = (uint16)(count - SMS1500_STOCK_COUNT);
        err_hi = v09_EFS_NvitemDeleteRange(SMS1500_NV_BASE_HI,
                                           (uint16)(SMS1500_NV_BASE_HI + hi_cnt - 1u));
    }
    return (err_lo == 0u && err_hi == 0u) ? 1u : 0u;
}

/* --- 2. NV[8] Lock Flags (0x00070008, 200 B -> 1,600 packed 1-bit flags) --- */

static void sms1500_nv8_set_bit_buf(uint8 *buf, uint32 rec_id, uint32 locked) {
    uint32 byte_idx;
    uint8 mask;
    if (buf == PNULL || rec_id >= SMS1500_MAX_ME_SMS) {
        return;
    }
    byte_idx = rec_id >> 3;
    mask = (uint8)(1u << (rec_id & 7u));
    if (locked != 0u) {
        buf[byte_idx] |= mask;
    } else {
        buf[byte_idx] &= (uint8)(~mask);
    }
}

/* Replaces 0x882DB5C4: uint8 NV8_Get(uint16 rec_id) */
uint32 sms1500_nv8_get(uint16 rec_id) {
    uint8 buf[SMS1500_NV8_BYTES];
    if (rec_id >= SMS1500_MAX_ME_SMS) {
        return 0u;
    }
    sms_memclr(buf, sizeof(buf));
    if (v09_MMINV_Read(SMS1500_NV8_ID, buf) != 0u) {
        v09_MMINV_Write(SMS1500_NV8_ID, buf);
    }
    return (uint32)((buf[rec_id >> 3] >> (rec_id & 7u)) & 1u);
}

/* Replaces 0x882DB5EE: void NV8_Set(uint16 rec_id, uint8 locked) */
void sms1500_nv8_set(uint16 rec_id, uint32 locked) {
    uint8 buf[SMS1500_NV8_BYTES];
    if (rec_id >= SMS1500_MAX_ME_SMS) {
        return;
    }
    sms_memclr(buf, sizeof(buf));
    if (v09_MMINV_Read(SMS1500_NV8_ID, buf) != 0u) {
        v09_MMINV_Write(SMS1500_NV8_ID, buf);
    }
    sms1500_nv8_set_bit_buf(buf, (uint32)rec_id, locked);
    v09_MMINV_Write(SMS1500_NV8_ID, buf);
}

/* Helper invoked by naked wrapper sms1500_nv8_locklist_bit at 0x880ADAB8 */
void sms1500_nv8_locklist_apply(uint32 node_ptr, uint32 buf_ptr, uint32 locked) {
    uint32 rec_id;
    if (node_ptr == 0u || buf_ptr == 0u) {
        return;
    }
    rec_id = *(const uint32 *)(node_ptr + 8u);
    sms1500_nv8_set_bit_buf((uint8 *)buf_ptr, rec_id, locked);
}

/* Inline hook target at 0x880ADAB8 (inside V09 NV8_LockList 0x880ADA5C):
 * Stock did: strb r6, [r2, r1] (overflows 200 B stack buf when rec_id >= 200!).
 * Live regs across loop: r0=node_ptr, r2=buf_ptr(sp), r5=dirty, r6=locked.
 * Preserves r0-r3, r12, lr (6 regs = 24 B, 8-byte aligned SP). */
__attribute__((naked)) void sms1500_nv8_locklist_bit(void) {
    __asm__ volatile (
        "push {r0, r1, r2, r3, r12, lr}\n\t"
        "mov  r1, r2\n\t"
        "mov  r2, r6\n\t"
        "bl   sms1500_nv8_locklist_apply\n\t"
        "pop  {r0, r1, r2, r3, r12, pc}\n\t"
    );
}

/* --- 3. NV[17] Folder Table (0x00070011, 800 B @ 0x81ACD98C -> 1,500 nibbles) --- */

static void sms1500_nv17_pack_legacy_in_place(uint8 *buf) {
    uint8 packed[100];
    uint32 i;
    sms_memclr(packed, sizeof(packed));
    for (i = 0u; i < SMS1500_STOCK_COUNT; i++) {
        uint32 old_val = *(const uint32 *)(buf + (i * 4u));
        uint8 nib = (uint8)(old_val & 0x07u);
        if ((i & 1u) == 0u) {
            packed[i >> 1] = (uint8)((packed[i >> 1] & 0xF0u) | nib);
        } else {
            packed[i >> 1] = (uint8)((packed[i >> 1] & 0x0Fu) | (uint8)(nib << 4));
        }
    }
    sms_memclr(buf, SMS1500_NV17_BYTES);
    for (i = 0u; i < 100u; i++) {
        buf[i] = packed[i];
    }
    *(uint32 *)(buf + 796u) = SMS1500_NV17_MAGIC;
}

/* Replaces 0x882DB654: void MMISMS_NV17_Read(uint8 *buf)
 * Runs ONCE at boot inside MMISMS_Init (0x885EE032) on a clean, shallow stack (0x20 B).
 * Performs the one-time legacy uint32[200] -> 4-bit nibble migration safely before BootRead1/2. */
void sms1500_nv17_read(uint8 *buf) {
    if (buf == PNULL) {
        return;
    }
    if (v09_MMINV_Read(0x00070011u, buf) != 0u) {
        sms_memclr(buf, SMS1500_NV17_BYTES);
        *(uint32 *)(buf + 796u) = SMS1500_NV17_MAGIC;
        v09_MMISMS_NV17_Write(buf);
        return;
    }
    if (*(const uint32 *)(buf + 796u) != SMS1500_NV17_MAGIC) {
        sms1500_nv17_pack_legacy_in_place(buf);
        v09_MMISMS_NV17_Write(buf);
    }
}

/* Pure 0-byte-stack leaf reader called by BootRead1 (0x885D05CE), BootRead2 (0x885D09C2),
 * and DeleteFolder check (0x880BF0E8). NEVER calls MMINV_Write inside deep BootRead stacks! */
uint32 sms1500_nv17_get_folder(uint16 rec_id) {
    const uint8 *ram = (const uint8 *)SMS1500_NV17_RAM;
    uint8 b;
    if (rec_id >= SMS1500_MAX_ME_SMS) {
        return 0u;
    }
    if (*(const uint32 *)(ram + 796u) != SMS1500_NV17_MAGIC) {
        if (rec_id < SMS1500_STOCK_COUNT) {
            return *(const uint32 *)(ram + ((uint32)rec_id * 4u)) & 0x07u;
        }
        return 0u;
    }
    b = ram[rec_id >> 1];
    return (uint32)(((rec_id & 1u) != 0u) ? ((b >> 4) & 0x07u) : (b & 0x07u));
}

/* Called by inline RAM folder update (0x880AE838) */
void sms1500_nv17_set_folder_ram(uint16 rec_id, uint32 folder) {
    uint8 *ram = (uint8 *)SMS1500_NV17_RAM;
    uint8 nib = (uint8)(folder & 0x07u);
    uint32 idx;
    if (*(const uint32 *)(ram + 796u) != SMS1500_NV17_MAGIC) {
        sms1500_nv17_pack_legacy_in_place(ram);
    }
    if (rec_id >= SMS1500_MAX_ME_SMS) {
        return;
    }
    idx = (uint32)rec_id >> 1;
    if ((rec_id & 1u) == 0u) {
        ram[idx] = (uint8)((ram[idx] & 0xF0u) | nib);
    } else {
        ram[idx] = (uint8)((ram[idx] & 0x0Fu) | (uint8)(nib << 4));
    }
}

/* Replaces 0x885EF254: void MMISMS_SetNvFolderType(uint16 rec_id, uint32 folder) */
void sms1500_nv17_set_folder(uint16 rec_id, uint32 folder) {
    sms1500_nv17_set_folder_ram(rec_id, folder);
    v09_MMISMS_NV17_Write((const void *)SMS1500_NV17_RAM);
}
