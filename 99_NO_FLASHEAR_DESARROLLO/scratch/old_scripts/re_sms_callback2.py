import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k = f.read()
with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u = f.read()

K_BASE = 0x80a05e00
U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

# 1. Print log string at 0x80df9f74 + 4 + 0x3e4 (aligned to 4)
s_va = ((0x80df9f74 + 4) & ~3) + 0x3e4
s_off = s_va - K_BASE
print("Log string at 0x80df9f6e:", repr(k[s_off:s_off+80].split(b'\x00')[0]))

# 2. Check where 0x80df9f6f (Thumb address of 0x80df9f6e) appears in KERNEL (e.g. export table!) and in USER_IMAGE!
pat = struct.pack('<I', 0x80df9f6f)
print("Occurrences of 0x80df9f6f in KERNEL:")
pos = 0
while True:
    idx = k.find(pat, pos)
    if idx == -1: break
    print(f"  KERNEL file 0x{idx:x} (VA 0x{K_BASE+idx:08x})")
    pos = idx + 4

print("Occurrences of 0x80df9f6f in USER_IMAGE:")
pos = 0
while True:
    idx = u.find(pat, pos)
    if idx == -1: break
    print(f"  USER file 0x{idx:x} (VA 0x{U_BASE+idx:08x})")
    pos = idx + 4

# 3. Also check if USER_IMAGE has an import/trampoline table calling into KERNEL (0x80df9f6e)!
# Remember in USER_IMAGE, how does USER_IMAGE call KERNEL functions?
# Let's check for ANY pointer in USER_IMAGE to 0x80df9f6f or nearby, or search for the log string name!
# Let's also check 0x80df9f6e (even) just in case
pat_e = struct.pack('<I', 0x80df9f6e)
for label, d, b in [('KERNEL', k, K_BASE), ('USER', u, U_BASE)]:
    idx = d.find(pat_e)
    if idx != -1:
        print(f"Even 0x80df9f6e in {label} at 0x{idx:x} (VA 0x{b+idx:08x})")
