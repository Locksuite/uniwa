import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k = f.read()

K_BASE = 0x80a05e00
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def find_ldr_users(data, base, pool_off):
    pool_va = base + pool_off
    start = max(0x200, pool_off - 2048)
    end = min(len(data), pool_off + 2048)
    users = []
    for off in range(start, end, 2):
        va = base + off
        hw = struct.unpack_from('<H', data, off)[0]
        if (hw & 0xf800) == 0x4800:
            imm = (hw & 0xff) * 4
            if ((va + 4) & ~3) + imm == pool_va:
                users.append(off)
        elif (hw & 0xff7f) == 0xf85f and off + 4 <= len(data):
            hw2 = struct.unpack_from('<H', data, off + 2)[0]
            imm = hw2 & 0xfff
            pc = (va + 4) & ~3
            target = pc + imm if ((hw >> 7) & 1) else pc - imm
            if target == pool_va:
                users.append(off)
    return users

def disasm_range(data, base, start_off, end_off):
    for insn in md.disasm(data[start_off:end_off], base + start_off):
        extra = ""
        if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
            try:
                imm_s = insn.op_str.split('#')[1].split(']')[0]
                imm = int(imm_s, 0)
                pool_va = ((insn.address + 4) & ~3) + imm
                po = pool_va - base
                if 0 <= po <= len(data) - 4:
                    val = struct.unpack_from('<I', data, po)[0]
                    extra = f" ; =0x{val:08x} ({val})"
                    if base + 0x200 <= val < base + len(data):
                        so = val - base
                        st = data[so:so+50].split(b'\x00')[0]
                        if len(st) >= 4 and all(32 <= b < 127 for b in st):
                            extra += f" '{st.decode()}'"
            except Exception:
                pass
        print(f"  0x{insn.address:08x} (0x{insn.address-base:06x}): {insn.mnemonic:<10} {insn.op_str}{extra}")

print("=== 1. Users of pool 0x3f0304 (user_set_nv_sms_max_num <= MN_NEW_SMS_IN_NV_MAX_NUM) ===")
for u in find_ldr_users(k, K_BASE, 0x3f0304):
    print(f"--- Function around 0x{u:x} ---")
    disasm_range(k, K_BASE, u - 80, u + 80)

print("\n=== 2. Function at 0x80e3a8f8 (file 0x434af8) ===")
disasm_range(k, K_BASE, 0x434ae0, 0x434bf0)

print("\n=== 3. Function around 0x80df6740 / MNSMS init (check ALL occurrences of 0x8196c758 with STRH) ===")
# Search for pool 0x70b94c (VA 0x8111174c) and 0xb2f4dc (VA 0x815352dc)
for po in [0x70b94c, 0xb2f4dc]:
    users = find_ldr_users(k, K_BASE, po)
    print(f"Pool 0x{po:x} users: {[hex(x) for x in users]}")
    for u in users:
        disasm_range(k, K_BASE, u - 20, u + 80)
