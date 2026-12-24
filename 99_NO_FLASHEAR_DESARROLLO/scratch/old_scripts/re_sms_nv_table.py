import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

# 1. Check what string CB3 logs at 0x88aae3b2 (adr r2, #0x300) and CB4 logs!
s3_off = ((0x88aae3b2 + 4) & ~3) + 0x300 - U_BASE
print("CB3 log string:", repr(u5[s3_off:s3_off+80].split(b'\x00')[0]))

# 2. Check V09 (Kosher) for the exact same log string to see what V09 sets!
s3_str = u5[s3_off:s3_off+40].split(b'\x00')[0]
idx9 = u9.find(s3_str)
print("Same log string in V09 at:", hex(idx9) if idx9 != -1 else "NOT FOUND")
if idx9 != -1:
    # Disassemble ~0x300 bytes before idx9 in V09
    start9 = idx9 - 0x340
    for insn in md.disasm(u9[start9:start9+0x60], U_BASE + start9):
        if insn.mnemonic in ('movs', 'movw', 'strh', 'push', 'pop') or '0xc8' in insn.op_str:
            print(f"  V09 0x{insn.address:08x}: {insn.mnemonic:<8} {insn.op_str}")

# 3. Search ALL occurrences of 0xc380..0xc600 in USER_IMAGE (V05) as movw immediates or NV item tables!
# Also check the MMI NV length table! Where is EFS_NvitemRead (0x8809e1b4) / MMI_ReadNVItem / NV_ITEM_LEN?
# Let's check what 0x8809e1b4 and 0x8809de04 are (they are veneers to KERNEL EFS_NvitemRead / Write)!
print("\n=== Checking veneers 0x8809e1b4, 0x8809de04, 0x885ec784 ===")
for v in [0x8809e1b4, 0x8809de04, 0x885ec784]:
    off = v - U_BASE
    w1, w2 = struct.unpack_from('<II', u5, off)
    print(f"  0x{v:08x}: insn=0x{w1:08x}, target=0x{w2:08x}")

# 4. Find the NV item ID table in USER_IMAGE!
# In Spreadtrum MOCOR, every module registers its NV length table via MMI_RegModuleNv(module_id, nv_len_table, size)!
# For SMS module, the NV table has 200 (or N) consecutive entries of 0x00e8 (232 bytes = sizeof(MN_SMS_NV_ITEM_T))!!
# Let's search USER_IMAGE for a run of >= 50 consecutive uint16 values equal to 0x00e8 (232)!!
pat_e8 = struct.pack('<H', 0x00e8) * 50
pos = 0
print("\n=== Searching USER_IMAGE (V05) for runs of 0x00e8 (232-byte SMS NV length table) ===")
while True:
    idx = u5.find(pat_e8, pos)
    if idx == -1: break
    # Count exact length of consecutive 0x00e8 uint16s!
    cnt = 0
    while idx + cnt*2 + 2 <= len(u5) and struct.unpack_from('<H', u5, idx + cnt*2)[0] == 0x00e8:
        cnt += 1
    print(f"  Found run of {cnt} x 0x00e8 at file 0x{idx:x} (VA 0x{U_BASE+idx:08x})")
    # Print 20 uint16s before and 20 uint16s after!
    before = [struct.unpack_from('<H', u5, idx - 40 + i*2)[0] for i in range(20)]
    after  = [struct.unpack_from('<H', u5, idx + cnt*2 + i*2)[0] for i in range(20)]
    print("    20 entries BEFORE:", before)
    print("    20 entries AFTER: ", after)
    pos = idx + cnt*2

# Also check V09 for runs of 0x00e8!
pos = 0
print("\n=== Searching USER_IMAGE (V09 Kosher) for runs of 0x00e8 ===")
while True:
    idx = u9.find(pat_e8, pos)
    if idx == -1: break
    cnt = 0
    while idx + cnt*2 + 2 <= len(u9) and struct.unpack_from('<H', u9, idx + cnt*2)[0] == 0x00e8:
        cnt += 1
    print(f"  V09 Found run of {cnt} x 0x00e8 at file 0x{idx:x}")
    pos = idx + cnt*2
