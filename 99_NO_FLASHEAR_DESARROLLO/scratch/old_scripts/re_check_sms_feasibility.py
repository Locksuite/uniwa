import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k5 = f.read()
with open('scratch/fw_b28b/fdl2.bin', 'rb') as f:
    fdl2 = f.read()

U_BASE = 0x88000000
K_BASE = 0x80a05e00
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def find_bl_callers(buf, base, target_va):
    res = []
    for off in range(0x200, len(buf)-4, 2):
        hw1 = struct.unpack_from('<H', buf, off)[0]
        if (hw1 & 0xf800) == 0xf000:
            hw2 = struct.unpack_from('<H', buf, off+2)[0]
            if (hw2 & 0xd000) == 0xd000:
                S = (hw1 >> 10) & 1
                J1 = (hw2 >> 13) & 1
                J2 = (hw2 >> 11) & 1
                I1 = ~(J1 ^ S) & 1
                I2 = ~(J2 ^ S) & 1
                val = (S << 24) | (I1 << 23) | (I2 << 22) | ((hw1 & 0x3ff) << 12) | ((hw2 & 0x7ff) << 1)
                if S: val -= (1 << 25)
                if base + off + 4 + val == target_va:
                    res.append(base + off)
    return res

# 1. Who calls 0x883909ac (MMISMS_OpenShowChatSmsWin) in V05?
print("=== 1. Callers of 0x883909ac (MMISMS_OpenShowChatSmsWin) in V05 ===")
c_chat = find_bl_callers(u5, U_BASE, 0x883909ac)
print("  BL callers:", [hex(x) for x in c_chat])
for c in c_chat:
    off = c - U_BASE
    print(f"  Context around 0x{c:08x}:")
    for insn in md.disasm(u5[off-36:off+20], c-36):
        print(f"    0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")

# Also check what 0x885e7d0a (caller of Read_NV_SMS_17 = 800B) does!
print("\n=== 2. Caller of Read_NV_SMS_17 (800B) at 0x885e7d0a ===")
for insn in md.disasm(u5[0x5e7ce0:0x5e7d50], 0x885e7ce0):
    print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")

# 3. Check callers of Read_NV_SMS_8 (200B) and Write_NV_SMS_8 (200B)!
print("\n=== 3. Caller of Read_NV_SMS_8 at 0x88b5b958 & Write_NV_SMS_8 at 0x880b50d4 ===")
for va in [0x88b5b958, 0x880b50d4, 0x88b3d8b4]:
    print(f"  --- Around 0x{va:08x} ---")
    for insn in md.disasm(u5[va-U_BASE-28:va-U_BASE+24], va-28):
        print(f"    0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")

# 4. Check s_mmisms_order (mmismsapp_order.c) allocation!
# Search for strings/allocs near mmismsapp_order.c (0xb3c5dc) — how does MMISMS_InsertSmsToOrder work?
print("\n=== 4. Disasm near mmismsapp_order.c (0x88b3c4c0..0x88b3c5d8) ===")
for insn in md.disasm(u5[0xb3c4e0:0xb3c5d8], 0x88b3c4e0):
    extra = ""
    if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
        try:
            imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
            pva = ((insn.address + 4) & ~3) + imm
            val = struct.unpack_from('<I', u5, pva - U_BASE)[0]
            extra = f" ; =0x{val:08x} ({val})"
        except Exception: pass
    print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

# 5. Check UserNV partition size in fdl2.bin and EXEC_KERNEL_IMAGE.bin!
print("\n=== 5. Searching for UserNV / USER_NV partition size in fdl2 & Kernel ===")
import re
for label, buf in [('fdl2', fdl2), ('kernel', k5)]:
    for m in re.finditer(rb'(?:user_nv|usernv|USERNV|USER_NV)[^\x00]{0,60}', buf, re.IGNORECASE):
        s = m.group(0)
        if all(32 <= b < 127 or b in (10,13) for b in s):
            print(f"  {label} 0x{m.start():x}: {s.decode().strip()}")
