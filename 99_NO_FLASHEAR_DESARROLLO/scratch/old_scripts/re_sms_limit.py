import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k = f.read()

K_BASE = 0x80a05e00 # VA = K_BASE + file_off
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def k_va_to_off(va):
    return va - K_BASE

def find_xrefs(data, base, target_file_off):
    va = base + target_file_off
    pat = struct.pack('<I', va)
    res = []
    pos = 0
    while True:
        idx = data.find(pat, pos)
        if idx == -1: break
        res.append(idx)
        pos = idx + 4
    return va, res

# 1. Find XREFs to the three assert strings mentioning MN_NEW_SMS_IN_NV_MAX_NUM!
strings = [
    b'storage_indx < (MIN(mnm_me_sms_common_g.user_set_nv_sms_max_num,MN_NEW_SMS_IN_NV_MAX_NUM))',
    b'mnm_me_sms_common_g.user_set_nv_sms_max_num <= MN_NEW_SMS_IN_NV_MAX_NUM',
    b'mnsms_me_sms_common_g.me_header.sms_in_me_valid_num <= MN_NEW_SMS_IN_NV_MAX_NUM',
    b'record_id <= (MIN(mnm_me_sms_common_g.user_set_nv_sms_max_num,MN_NEW_SMS_IN_NV_MAX_NUM) )',
    b'common_capablility last: ussd_flag 0x%x, pb_max_entry 0x%x, sms_valid_num 0x%x',
]

for s in strings:
    off = k.find(s)
    if off == -1:
        print("NOT FOUND:", s)
        continue
    va, xrefs = find_xrefs(k, K_BASE, off)
    print(f"\n=== String: {s.decode()[:75]} ===")
    print(f"  File off: 0x{off:x}, VA: 0x{va:08x}, XREFs ({len(xrefs)}): {[hex(x) for x in xrefs[:6]]}")
    for x in xrefs[:2]:
        # Disassemble 160 bytes BEFORE the literal pool entry!
        start = max(0x200, x - 160)
        print(f"  --- Disasm before XREF 0x{x:x} (VA 0x{K_BASE+x:08x}) ---")
        for insn in md.disasm(k[start:x], K_BASE + start):
            # Annotate ldr from pc
            extra = ""
            if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
                try:
                    imm_s = insn.op_str.split('#')[1].split(']')[0]
                    imm = int(imm_s, 0)
                    pool_va = ((insn.address + 4) & ~3) + imm
                    pool_off = k_va_to_off(pool_va)
                    if 0 <= pool_off <= len(k) - 4:
                        val = struct.unpack_from('<I', k, pool_off)[0]
                        extra = f" ; [0x{pool_va:08x}] = 0x{val:08x}"
                        if K_BASE + 0x200 <= val < K_BASE + len(k):
                            so = k_va_to_off(val)
                            st = k[so:so+50].split(b'\x00')[0]
                            if len(st) >= 4 and all(32 <= b < 127 for b in st):
                                extra += f" -> '{st.decode()}'"
                except Exception:
                    pass
            print(f"    0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")
