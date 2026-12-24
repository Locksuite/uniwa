import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()
with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k5 = f.read()

U_BASE = 0x88000000
K_BASE = 0x80a05e00
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

# 1. Disassemble ALL functions around 0x88aae34a..0x88aae800 in V05 (the entire mmisms_nv.c file!!)
print("=== Searching for MOVW imm in 0xc000..0xd000 in mmisms_nv region (0xaae200..0xaae900) ===")
for insn in md.disasm(u5[0xaae200:0xaae800], U_BASE + 0xaae200):
    if '0xc' in insn.op_str or '0x50' in insn.op_str or '0xc8' in insn.op_str or 'blx' in insn.mnemonic:
        if insn.mnemonic in ('movw', 'movs', 'cmp', 'addw', 'subw', 'blx', 'push'):
            print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")

# 2. Check ALL movw instructions across ENTIRE USER_IMAGE (V05) loading any immediate in 0xc300..0xcfff!
print("\n=== ALL MOVW instructions in USER_IMAGE (V05) with imm in 0xc300..0xcfff ===")
# Thumb-2 MOVW Rd, #imm16: hw1 = 11110 i 100100 imm4, hw2 = 0 imm3 Rd imm8
found_ids = {}
for off in range(0x200, len(u5)-4, 2):
    hw1 = struct.unpack_from('<H', u5, off)[0]
    if (hw1 & 0xfbf0) == 0xf240:
        hw2 = struct.unpack_from('<H', u5, off+2)[0]
        if (hw2 & 0x8000) == 0:
            i = (hw1 >> 10) & 1
            imm4 = hw1 & 0xf
            imm3 = (hw2 >> 12) & 7
            imm8 = hw2 & 0xff
            imm16 = (imm4 << 12) | (i << 11) | (imm3 << 8) | imm8
            if 0xc300 <= imm16 <= 0xcfff:
                found_ids.setdefault(imm16, []).append(U_BASE + off)
for k_id in sorted(found_ids.keys()):
    print(f"  0x{k_id:04x} ({k_id}): {len(found_ids[k_id])} hits -> {[hex(x) for x in found_ids[k_id][:5]]}")

# 3. Check 0x80a41135, 0x80a41145, 0x80a41155 in KERNEL (EFS_NvitemRead/Write/Delete) to see if EFS checks max NV ID!
print("\n=== Disasm KERNEL 0x80a41134..0x80a41180 ===")
for insn in md.disasm(k5[0x80a41134-K_BASE : 0x80a41180-K_BASE], 0x80a41134):
    print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")

# 4. Find CB3 (0x0000c380 + movs r3, #0xc8) in V09 Kosher!
# Look for the exact instruction pattern of CB1/CB3 in V09!
pat_c380 = u5[0xaae34e:0xaae356] # movw r1, #0xc380; add.w r6, r0, r1
idx9 = u9.find(pat_c380)
print(f"\n=== V09 Kosher CB1/CB3 check (found at 0x{idx9:x}) ===")
if idx9 != -1:
    for insn in md.disasm(u9[idx9+0x50:idx9+0x80], U_BASE + idx9 + 0x50):
        print(f"  V09 0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")
