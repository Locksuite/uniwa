import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def disasm_u(start_off, end_off):
    for insn in md.disasm(u[start_off:end_off], U_BASE + start_off):
        extra = ""
        if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
            try:
                imm_s = insn.op_str.split('#')[1].split(']')[0]
                imm = int(imm_s, 0)
                pool_va = ((insn.address + 4) & ~3) + imm
                po = pool_va - U_BASE
                if 0 <= po <= len(u) - 4:
                    val = struct.unpack_from('<I', u, po)[0]
                    extra = f" ; =0x{val:08x} ({val})"
                    if U_BASE + 0x200 <= val < U_BASE + len(u):
                        so = val - U_BASE
                        st = u[so:so+50].split(b'\x00')[0]
                        if len(st) >= 4 and all(32 <= b < 127 for b in st):
                            extra += f" '{st.decode()}'"
            except Exception:
                pass
        print(f"  0x{insn.address:08x} (0x{insn.address-U_BASE:06x}): {insn.mnemonic:<10} {insn.op_str}{extra}")

# Find who uses pool 0x5ebb54 (VA 0x885ebb54)
pool_va = U_BASE + 0x5ebb54
print("=== Disasm around 0x5ebb54 in USER_IMAGE (V05) ===")
# Check 1024 bytes before 0x5ebb54 for LDR referencing 0x885ebb54
for off in range(0x5eb700, 0x5ebb54, 2):
    va = U_BASE + off
    hw = struct.unpack_from('<H', u, off)[0]
    if (hw & 0xf800) == 0x4800:
        imm = (hw & 0xff) * 4
        if ((va + 4) & ~3) + imm == pool_va:
            print(f"Found LDR user at 0x{off:x} (VA 0x{va:08x})!")
            disasm_u(off - 64, off + 64)
    elif (hw & 0xff7f) == 0xf85f:
        hw2 = struct.unpack_from('<H', u, off + 2)[0]
        imm = hw2 & 0xfff
        pc = (va + 4) & ~3
        target = pc + imm if ((hw >> 7) & 1) else pc - imm
        if target == pool_va:
            print(f"Found LDR.W user at 0x{off:x} (VA 0x{va:08x})!")
            disasm_u(off - 64, off + 64)

# Also check if 0x5ebb54 is a trampoline (like LDR PC, [PC, #0] or BX)!
print("\n=== Bytes directly before 0x5ebb54 ===")
disasm_u(0x5ebb20, 0x5ebb60)
