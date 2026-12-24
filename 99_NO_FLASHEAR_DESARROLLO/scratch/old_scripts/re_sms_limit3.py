import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k = f.read()
with open('scratch/fw_b28b/ums9117_240X320BAR_48MB_CAT1_rel_nvitem.bin', 'rb') as f:
    nv = f.read()

K_BASE = 0x80a05e00
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

# Parse NV items
nv_items = {}
pos = 4
while pos + 4 <= len(nv):
    iid, ilen = struct.unpack_from('<HH', nv, pos)
    pos += 4
    nv_items[iid] = nv[pos:pos+ilen]
    pos += ilen + ((4 - (ilen % 4)) % 4)

# 1. Check all NV items of size 0x30 (48 bytes) — notice at 0x813c1568: movs r2, #0x30; bl memcpy!
print("=== NV items with len == 0x30 (48 bytes) or nearby ===")
for iid, d in sorted(nv_items.items()):
    if len(d) in (0x30, 0x34, 0x28, 0x2c, 0x38):
        pb = struct.unpack_from('<H', d, 0x1e)[0] if len(d) >= 0x22 else -1
        sms = struct.unpack_from('<H', d, 0x20)[0] if len(d) >= 0x22 else -1
        print(f"  NV 0x{iid:04x} ({iid}) len={len(d)} (0x{len(d):x}): [0x1e]=pb={pb} (0x{pb:x}), [0x20]=sms={sms} (0x{sms:x})")

# 2. Check the start of the function containing 0x813c1586 (around 0x9bb300..0x9bb580) to see what NV ID it reads!
print("\n=== Searching for NV read calls before 0x813c1586 ===")
# Look for bl #0x80acbef4 in 0x9bb000..0x9bb790
for off in range(0x9bb000, 0x9bb790, 2):
    # Check insns around bl 0x80acbef4
    pass
for insn in md.disasm(k[0x9bb100:0x9bb400], K_BASE + 0x9bb100):
    if insn.mnemonic in ('bl', 'movw', 'movs') and ('80acbef4' in insn.op_str or '#' in insn.op_str):
        if '80acbef4' in insn.op_str:
            print(f"  CALL NV READ at 0x{insn.address:08x} (file 0x{insn.address-K_BASE:x})")
            # print 12 instructions before it
            so = (insn.address - K_BASE) - 40
            for i2 in md.disasm(k[so:so+48], K_BASE + so):
                print(f"    0x{i2.address:08x}: {i2.mnemonic:<8} {i2.op_str}")

# 3. Find ALL references to 0x8196c758 (user_set_nv_sms_max_num) in KERNEL!
pat = struct.pack('<I', 0x8196c758)
pos = 0
xrefs = []
while True:
    idx = k.find(pat, pos)
    if idx == -1: break
    xrefs.append(idx)
    pos = idx + 4
print(f"\n=== XREFs to 0x8196c758 (user_set_nv_sms_max_num): {len(xrefs)} ===")
for x in xrefs:
    print(f"  pool at file 0x{x:x} (VA 0x{K_BASE+x:08x})")
    # Search for STRH writing to user_set_nv_sms_max_num nearby!
    s = max(0x200, x - 300)
    e = min(len(k), x + 100)
    for insn in md.disasm(k[s:e], K_BASE + s):
        if 'strh' in insn.mnemonic:
            print(f"    [STRH near 0x{x:x}] 0x{insn.address:08x}: {insn.mnemonic:<8} {insn.op_str}")
