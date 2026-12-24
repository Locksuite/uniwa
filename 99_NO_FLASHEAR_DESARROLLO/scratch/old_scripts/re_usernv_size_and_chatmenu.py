import struct, re
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k5 = f.read()
with open('scratch/fw_b28b/fdl2.bin', 'rb') as f:
    fdl2 = f.read()
with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()

K_BASE = 0x80a05e00
U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

# 1. Check UserNV partition size in KERNEL (look at usernv.c / usernv_device.c functions!)
# Remember 'usernv_device.c' is at file 0x3a660, 'usernv.c' at file 0xc5630
print("=== 1. Disasm around usernv_device.c (0x3a660) & usernv.c (0xc5630) in KERNEL ===")
# Check strings in KERNEL containing 'usernv' or 'USERNV' or 'SPIFLASH' or partition table
for m in re.finditer(rb'[^\x00]{0,40}(?:usernv|user_nv|NV_PART|nv_size|fixednv|runningnv)[^\x00]{0,40}', k5, re.IGNORECASE):
    s = m.group(0)
    if all(32 <= b < 127 or b in (10,13) for b in s):
        print(f"  K 0x{m.start():x}: {s.decode().strip()}")

# Also check fdl2.bin for NAND partition table!
# Remember in UMS9117.xml, Base IDs are: 0x90000001 (NV), 0x90000003 (EraseRunNV), 0x9000001a (EraseUserNV)
# Search for 0x9000001a in fdl2.bin!
print("\n=== 2. Searching fdl2.bin for 0x9000001a (UserNV) and NAND partition table ===")
pat_unv = struct.pack('<I', 0x9000001a)
pos = 0
while True:
    idx = fdl2.find(pat_unv, pos)
    if idx == -1: break
    print(f"  fdl2 0x{idx:x}:")
    for o in range(max(0, idx-32), min(len(fdl2), idx+48), 4):
        print(f"    0x{o:05x}: 0x{struct.unpack_from('<I', fdl2, o)[0]:08x}")
    pos = idx + 4

# Search for 0x9000001a in KERNEL too!
pos = 0
while True:
    idx = k5.find(pat_unv, pos)
    if idx == -1: break
    print(f"  kernel 0x{idx:x}:")
    for o in range(max(0, idx-16), min(len(k5), idx+32), 4):
        print(f"    0x{o:06x}: 0x{struct.unpack_from('<I', k5, o)[0]:08x}")
    pos = idx + 4

# Look for partition size table in fdl2.bin (e.g. sizes like 0x20000, 0x40000, 0x80000, 0x100000, 0x200000)
# Look for strings like 'usernv', 'runningnv', 'nv', 'mmires', 'userimg' in fdl2.bin
print("\n=== 3. Partition names/strings in fdl2.bin ===")
for s in re.findall(rb'[A-Za-z0-9_ :.%/-]{6,}', fdl2):
    sl = s.decode().lower()
    if any(w in sl for w in ['nv', 'part', 'flash', 'nand', 'size', 'addr', 'block', 'user', 'mmi', 'fs']):
        print(" ", s.decode())

# 4. Check what 0x88391e44 ('mmisms HandleSmsChatMenuOptOK') is in V05!
print("\n=== 4. Disasm before 'mmisms HandleSmsChatMenuOptOK' (0x88391e44) in V05 ===")
for insn in md.disasm(u5[0x391da0:0x391e20], 0x88391da0):
    print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")

# 5. Check ALL accesses to g_mmisms_global + 0x1c48 (offset 0xc48 in Thumb-2!) in V05!
# Search for #0xc48 in V05 (12-bit imm = 0xc48 in ldrb.w / str.w / ldr.w)!
print("\n=== 5. Checking all references to 0x81ad05a0 in V05 ===")
pat_a0 = struct.pack('<I', 0x81ad05a0)
pos = 0
while True:
    idx = u5.find(pat_a0, pos)
    if idx == -1: break
    print(f"  0x81ad05a0 pool at 0x{U_BASE+idx:08x}")
    pos = idx + 4
