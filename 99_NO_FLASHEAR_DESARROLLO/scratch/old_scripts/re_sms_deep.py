import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u = f.read()
with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k = f.read()

U_BASE = 0x88000000
K_BASE = 0x80a05e00
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def disasm_buf(buf, base, start_va, end_va):
    off = start_va - base
    for insn in md.disasm(buf[off:end_va-base], start_va):
        extra = ""
        if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
            try:
                imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
                pva = ((insn.address + 4) & ~3) + imm
                val = struct.unpack_from('<I', buf, pva - base)[0]
                extra = f" ; =0x{val:08x} ({val})"
            except Exception:
                pass
        print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

print("=== 1. Functions at 0x88aae3f8..0x88aae500 (right after CB4) ===")
disasm_buf(u, U_BASE, 0x88aae3f8, 0x88aae4e0)

print("\n=== 2. UserNV Read/Write in KERNEL (0x80acb2f0..0x80acb3a0) ===")
disasm_buf(k, K_BASE, 0x80acb2f0, 0x80acb3a0)

print("\n=== 3. Check UMS9117.xml for UserNV / RunNV / EraseUserNV partition sizes ===")
with open('scratch/fw_b28b/UMS9117.xml', 'r', encoding='utf-8', errors='ignore') as fx:
    for line in fx:
        if any(x in line for x in ['NV', 'Size', 'ID>', 'Base>']):
            print(" ", line.strip())

print("\n=== 4. Check all callers of EFS_NvitemRead (0x8809e1b4) and Write (0x8809de04) in USER_IMAGE ===")
# Find BLX to 0x8809e1b4 or 0x8809de04
targets = {0x8809e1b4: 'EFS_NvitemRead', 0x8809de04: 'EFS_NvitemWrite'}
hits = []
for off in range(0x200, len(u)-4, 2):
    hw1 = struct.unpack_from('<H', u, off)[0]
    if (hw1 & 0xf800) == 0xf000:
        hw2 = struct.unpack_from('<H', u, off+2)[0]
        if (hw2 & 0xd000) == 0xc000: # BLX (imm)
            S = (hw1 >> 10) & 1
            J1 = (hw2 >> 13) & 1
            J2 = (hw2 >> 11) & 1
            I1 = ~(J1 ^ S) & 1
            I2 = ~(J2 ^ S) & 1
            val = (S << 24) | (I1 << 23) | (I2 << 22) | ((hw1 & 0x3ff) << 12) | ((hw2 & 0x7ff) << 1)
            if S: val -= (1 << 25)
            target = ((U_BASE + off + 4) & ~3) + (val & ~3)
            if target in targets:
                hits.append((U_BASE + off, targets[target]))
print(f"Total direct callers of EFS_NvitemRead/Write in USER_IMAGE: {len(hits)}")
for va, name in hits:
    # check 24 bytes before for any movw loading an NV ID
    insns = list(md.disasm(u[va-U_BASE-24:va-U_BASE], va-24))
    movws = [f"{i.mnemonic} {i.op_str}" for i in insns if i.mnemonic in ('movw', 'movs') and ('0xc' in i.op_str or 'r0,' in i.op_str)]
    print(f"  0x{va:08x} -> {name} | setup: {movws}")
