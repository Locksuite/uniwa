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

# 1. Check ALL pools holding 0x8196c758 in KERNEL, and show the 5 instructions right after each LDR!
pat = struct.pack('<I', 0x8196c758)
pos = 0
print("=== ALL USERS OF 0x8196c758 (user_set_nv_sms_max_num) IN KERNEL ===")
while True:
    idx = k.find(pat, pos)
    if idx == -1: break
    users = find_ldr_users(k, K_BASE, idx)
    for usr in users:
        insns = list(md.disasm(k[usr:usr+24], K_BASE + usr))
        # Check if any of the next 6 insns writes (strh) to it!
        line = " | ".join(f"{i.mnemonic} {i.op_str}" for i in insns[:6])
        if 'str' in line or usr == users[0]:
            mark = " <<< WRITE!" if 'str' in line else ""
            print(f"  0x{K_BASE+usr:08x} (0x{usr:06x}): {line}{mark}")
    pos = idx + 4

# 2. Also check where MNSMS_SetNvSmsMaxNum or user_set_nv_sms_max_num is called from USER_IMAGE!
# Remember UserImg calls Kernel via jump table / API or direct call!
# Let's check for any string in USER_IMAGE mentioning 'max_num', '200', 'sms_num', 'NV_SMS', 'SetMax', 'MMISMS_MAX'
import re
print("\n=== Searching USER_IMAGE for SMS limit strings/logs ===")
for m in re.finditer(rb'mmisms[^\x00]{0,60}(?:max|num|full|200|limit|nv|cap)[^\x00]{0,40}', u, re.IGNORECASE):
    s = m.group(0)
    if all(32 <= b < 127 or b in (10, 13) for b in s):
        print(f"  0x{m.start():06x}: {s.decode()}")
