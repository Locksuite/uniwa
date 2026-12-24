import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k = f.read()
with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u = f.read()

K_BASE = 0x80a05e00
U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def find_ldr_users(data, base, pool_off):
    pool_va = base + pool_off
    start = max(0x200, pool_off - 1024)
    end = min(len(data), pool_off + 1024)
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

# 1. Find where [0x81711e7c + 0x10] is WRITTEN in KERNEL!
pat = struct.pack('<I', 0x81711e7c)
pos = 0
print("=== Searching KERNEL for writes to [0x81711e7c + 0x10] ===")
while True:
    idx = k.find(pat, pos)
    if idx == -1: break
    for usr in find_ldr_users(k, K_BASE, idx):
        insns = list(md.disasm(k[usr:usr+32], K_BASE + usr))
        line = " | ".join(f"{i.mnemonic} {i.op_str}" for i in insns[:6])
        if '#0x10' in line and 'str' in line:
            print(f"  WRITE at 0x{K_BASE+usr:08x} (file 0x{usr:06x}): {line}")
            # Disassemble full function around usr
            for i2 in md.disasm(k[usr-16:usr+40], K_BASE + usr - 16):
                print(f"    0x{i2.address:08x}: {i2.mnemonic:<8} {i2.op_str}")
    pos = idx + 4

# 2. Also check in USER_IMAGE for references to 0x81711e7c or MNSMS_RegNvSmsMaxNumCallback or similar!
# And check USER_IMAGE for MMISMS_NV_ReadSmsItem / MMISMS_NV_WriteSmsItem / MMISMS order list!
print("\n=== Searching USER_IMAGE for NV SMS functions / limits ===")
import re
for s in [b'mmisms_read.c', b'mmisms_receive.c', b'mmisms_set.c', b'mmismsapp_order.c', b'mmismsapp_main.c']:
    off = u.find(s)
    print(f"  {s.decode()} at file 0x{off:x} (VA 0x{U_BASE+off:08x})")
