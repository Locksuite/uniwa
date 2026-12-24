import struct, re
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
K_BASE = 0x80a05e00
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

# 1. Find UserNV partition size in KERNEL (around 'UserNV' at 0xbd06ae and 'usernv.c' at 0xc5630)
print("=== 1. UserNV Partition Size in KERNEL ===")
# Check struct around 'UserNV' at 0xbd06ae
off_unv = k5.find(b'UserNV')
print(f"  'UserNV' at file 0x{off_unv:x}, context: {repr(k5[off_unv-60:off_unv+120])}")
# Also search for XREFs to VA of 'UserNV' (K_BASE + off_unv)
va_unv = K_BASE + off_unv
pat = struct.pack('<I', va_unv)
pos = 0
while True:
    idx = k5.find(pat, pos)
    if idx == -1: break
    print(f"  XREF to 'UserNV' at file 0x{idx:x} (VA 0x{K_BASE+idx:08x}):")
    for o in range(idx - 16, idx + 48, 4):
        print(f"    0x{K_BASE+o:08x}: 0x{struct.unpack_from('<I', k5, o)[0]:08x}")
    pos = idx + 4

# Check strings in usernv.c (0xc5630) and usernv_device.c (0x3a660)
for name, o in [('usernv_device.c', 0x3a660), ('usernv.c', 0xc5630)]:
    chunk = k5[max(0, o-200):min(len(k5), o+1500)]
    strs = [s.decode() for s in re.findall(rb'[A-Za-z0-9_ :%<>.,=()-]{8,}', chunk) if any(w in s.lower() for w in [b'nv', b'size', b'max', b'sector', b'block', b'page', b'full', b'id'])]
    print(f"  Strings near {name}: {strs[:10]}")

# Check flash partition table in boot1.bin or fdl2.bin!
with open('scratch/fw_b28b/fdl2.bin', 'rb') as f:
    fdl2 = f.read()
for s in [b'UserNV', b'USERNV', b'NV', b'RunningNV', b'RunNV']:
    idx = fdl2.find(s)
    if idx != -1:
        print(f"  fdl2 '{s.decode()}' at 0x{idx:x}: {repr(fdl2[max(0,idx-16):idx+48])}")

# 2. Check EVERY access to g_mmisms_global + 0x1c48 (800-byte array) in V05!
# 0x81ace958 + 0x1c48 = 0x81ad05a0
# Also check 0x81acf958 + 0xc48 (since earlier we saw LDR r0, =0x81ace958; add r0, #0x1000; ldrb [r0, #0xc48])
print("\n=== 2. Checking accesses to 0x81ad05a0 or offset #0xc48 in V05 ===")
for target in [0x81ad05a0, 0x81ace958, 0x81acf958]:
    pat = struct.pack('<I', target)
    cnt = u5.count(pat)
    print(f"  Pointers to 0x{target:08x} in V05: {cnt}")
# Check where 0x885e8f2c (called right before Write_NV_SMS_8 at 0x880b50ca!) writes!
print("  Disasm 0x885e8f2c (writes to folder_type/sim_id array?):")
for insn in md.disasm(u5[0x5e8f2c:0x5e8f70], 0x885e8f2c):
    extra = ""
    if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
        try:
            imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
            val = struct.unpack_from('<I', u5, ((insn.address+4)&~3)+imm - U_BASE)[0]
            extra = f" ; =0x{val:08x}"
        except: pass
    print(f"    0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

# 3. Check if V05 has MMISMS_CHATBOX_CHILD_WIN_ID handler code (search 'mmisms chatbox event ptr PNULL' XREFs in V05!)
print("\n=== 3. Checking MMISMS_CHATBOX in V05 (who uses 'mmisms chatbox event ptr PNULL') ===")
pos = 0
while True:
    idx = u5.find(b'mmisms chatbox event ptr PNULL', pos)
    if idx == -1: break
    print(f"  Found 'mmisms chatbox event ptr PNULL' at V05 file 0x{idx:x} (VA 0x{U_BASE+idx:08x})")
    # Check nearest .c string before it
    c_hits = list(re.finditer(rb'[a-zA-Z0-9_]+\.c\x00', u5[max(0, idx-2000):idx]))
    if c_hits:
        print("    Nearest .c:", c_hits[-1].group(0)[:-1].decode())
    pos = idx + 10

# 4. Check V09 injected code: does V09 implement its own threaded SMS viewer in 0x88e50000..0x88fff600?
print("\n=== 4. Checking V09 injected region for SMS / conversation strings (all Hebrew containing שיח / הודע / סמס) ===")
inj = u9[0xe50000:]
# Check hooks in V09! Compare first 4 bytes of V09 functions against V05? No, easier:
# Search for all `b.w` instructions in V09's ORIGINAL code region (0x200..0xd80000) that jump into 0x88e50000..0x89000000!!
hooks = []
for off in range(0x200, 0xd80000, 2):
    hw1 = struct.unpack_from('<H', u9, off)[0]
    if (hw1 & 0xf800) == 0xf000:
        hw2 = struct.unpack_from('<H', u9, off+2)[0]
        if (hw2 & 0xd000) == 0x9000 or (hw2 & 0xd000) == 0xd000: # B.W or BL
            S = (hw1 >> 10) & 1
            J1 = (hw2 >> 13) & 1
            J2 = (hw2 >> 11) & 1
            I1 = ~(J1 ^ S) & 1
            I2 = ~(J2 ^ S) & 1
            val = (S << 24) | (I1 << 23) | (I2 << 22) | ((hw1 & 0x3ff) << 12) | ((hw2 & 0x7ff) << 1)
            if S: val -= (1 << 25)
            target = U_BASE + off + 4 + val
            if 0x88e50000 <= target <= 0x89000000:
                hooks.append((U_BASE + off, target, 'BL' if (hw2 & 0x4000) else 'B.W'))
print(f"  TOTAL HOOKS in V09 original code jumping into 0x88e50000+ injected section: {len(hooks)}")
for src, dst, kind in hooks[:40]:
    # Find nearest .c file around src
    so = src - U_BASE
    c_hits = list(re.finditer(rb'[a-zA-Z0-9_]+\.c\x00', u9[max(0, so-4000):min(len(u9), so+4000)]))
    cname = c_hits[0].group(0)[:-1].decode() if c_hits else "?"
    print(f"    {kind} 0x{src:08x} -> 0x{dst:08x} (near {cname})")
