import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k = f.read()

K_BASE = 0x80a05e00
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def find_ldr_users(data, base, pool_off):
    pool_va = base + pool_off
    # Search +-4096 bytes for LDR Rx, [PC, #imm] referencing pool_va
    start = max(0x200, pool_off - 4096)
    end = min(len(data), pool_off + 4096)
    users = []
    # Check 16-bit LDR (0x4800..0x4fff, PC+4+imm*4) and 32-bit LDR.W (0xf8df / 0xf85f)
    for off in range(start, end, 2):
        va = base + off
        hw = struct.unpack_from('<H', data, off)[0]
        if (hw & 0xf800) == 0x4800:
            imm = (hw & 0xff) * 4
            target = ((va + 4) & ~3) + imm
            if target == pool_va:
                users.append(off)
        elif (hw & 0xff7f) == 0xf85f and off + 4 <= len(data):
            hw2 = struct.unpack_from('<H', data, off + 2)[0]
            imm = hw2 & 0xfff
            u = (hw >> 7) & 1
            pc = (va + 4) & ~3
            target = pc + imm if u else pc - imm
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
                        st = data[so:so+60].split(b'\x00')[0]
                        if len(st) >= 4 and all(32 <= b < 127 for b in st):
                            extra += f" '{st.decode()}'"
            except Exception:
                pass
        print(f"  0x{insn.address:08x} (0x{insn.address-base:06x}): {insn.mnemonic:<10} {insn.op_str}{extra}")

for name, pool_off in [
    ("storage_indx < MIN(user_set, MN_NEW_SMS_IN_NV_MAX_NUM)", 0x3efe6c),
    ("user_set_nv_sms_max_num <= MN_NEW_SMS_IN_NV_MAX_NUM", 0x3f0304),
    ("common_capability last", 0x9bbb78),
]:
    users = find_ldr_users(k, K_BASE, pool_off)
    print(f"\n================ {name} (pool 0x{pool_off:x}) ================")
    print("LDR users:", [hex(u) for u in users])
    for u in users:
        print(f"--- Context around 0x{u:x} (VA 0x{K_BASE+u:08x}) ---")
        disasm_range(k, K_BASE, max(0x200, u - 140), min(len(k), u + 80))
