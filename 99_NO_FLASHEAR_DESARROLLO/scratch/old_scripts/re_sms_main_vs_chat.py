import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def disasm(buf, start_va, end_va):
    off = start_va - U_BASE
    for insn in md.disasm(buf[off:end_va-U_BASE], start_va):
        extra = ""
        if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
            try:
                imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
                pva = ((insn.address + 4) & ~3) + imm
                val = struct.unpack_from('<I', buf, pva - U_BASE)[0]
                extra = f" ; =0x{val:08x}"
            except Exception: pass
        print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

print("=== 1. V05 EnterSmsCorrespondingMenu (0x88b72e1c..0x88b72ec0) ===")
disasm(u5, 0x88b72e1c, 0x88b72ec0)

print("\n=== 2. What is at 0x88b72e7e -> 0x8838dd9c, 0x88384f46, 0x88b55f20, 0x88b73010, 0x886104c2, 0x885c8e28? ===")
for fn in [0x880c06f8, 0x8838dd9c, 0x88384f46, 0x88b55f20, 0x88b73010, 0x886104c2, 0x885c8e28]:
    print(f"  --- Target 0x{fn:08x} ---")
    disasm(u5, fn, fn + 48)

print("\n=== 3. Check WHO calls MMISMS_EnterSMSMainMenuWin (0x88b72ce6 in V05, 0x880d098a in V09)! ===")
# First verify exact start of MMISMS_EnterSMSMainMenuWin in V09
# In V05 it's 0x88b72ce6 (0x216 bytes before 0x88b72efc 'mmisms_mainmenuwin.c')
# In V09 'mmisms_mainmenuwin.c' is at 0x880d0ba0 -> 0x880d0ba0 - 0x216 = 0x880d098a!
print("V09 0x880d098a check:")
disasm(u9, 0x880d098a, 0x880d09b0)

def find_bl_callers(buf, target_va):
    res = []
    for off in range(0x200, len(buf)-4, 2):
        hw1 = struct.unpack_from('<H', buf, off)[0]
        if (hw1 & 0xf800) == 0xf000:
            hw2 = struct.unpack_from('<H', buf, off+2)[0]
            if (hw2 & 0xd000) == 0xd000: # BL (imm)
                S = (hw1 >> 10) & 1
                J1 = (hw2 >> 13) & 1
                J2 = (hw2 >> 11) & 1
                I1 = ~(J1 ^ S) & 1
                I2 = ~(J2 ^ S) & 1
                val = (S << 24) | (I1 << 23) | (I2 << 22) | ((hw1 & 0x3ff) << 12) | ((hw2 & 0x7ff) << 1)
                if S: val -= (1 << 25)
                if U_BASE + off + 4 + val == target_va:
                    res.append(U_BASE + off)
    return res

print("V05 BL callers of EnterSMSMainMenuWin (0x88b72ce6):", [hex(x) for x in find_bl_callers(u5, 0x88b72ce6)])
print("V09 BL callers of EnterSMSMainMenuWin (0x880d098a):", [hex(x) for x in find_bl_callers(u9, 0x880d098a)])

# Also check V05/V09 pointer references (e.g. from main menu icon table!)
for label, buf, va in [('V05', u5, 0x88b72ce7), ('V09', u9, 0x880d098b)]:
    pat = struct.pack('<I', va)
    pos, hits = 0, []
    while True:
        idx = buf.find(pat, pos)
        if idx == -1: break
        hits.append(U_BASE + idx)
        pos = idx + 4
    print(f"{label} ptr refs to 0x{va:08x}: {[hex(x) for x in hits]}")
