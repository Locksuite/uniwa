import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def disasm(buf, start_off, end_off):
    for insn in md.disasm(buf[start_off:end_off], U_BASE + start_off):
        extra = ""
        if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
            try:
                imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
                pva = ((insn.address + 4) & ~3) + imm
                val = struct.unpack_from('<I', buf, pva - U_BASE)[0]
                extra = f" ; =0x{val:08x}"
                if U_BASE + 0x200 <= val < U_BASE + len(buf):
                    so = val - U_BASE
                    st = buf[so:so+50].split(b'\x00')[0]
                    if len(st) >= 4 and all(32 <= b < 127 for b in st):
                        extra += f" '{st.decode()}'"
            except Exception:
                pass
        elif insn.mnemonic == 'adr':
            try:
                imm = int(insn.op_str.split('#')[1], 0)
                pva = ((insn.address + 4) & ~3) + imm
                so = pva - U_BASE
                st = buf[so:so+50].split(b'\x00')[0]
                if len(st) >= 3 and all(32 <= b < 127 for b in st):
                    extra = f" ; '{st.decode()}'"
            except Exception:
                pass
        print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

# 1. Compare MMISMS_EnterSMSMainMenuWin in V05 vs V09!
# In V05, 'mmisms main menu is open' is at 0x384ae4, 'MMISMS_EnterSMSMainMenuWin create success' is at 0xb72f3f
# In V09, 'mmisms main menu is open' is at 0xd0bbc, 'MMISMS_EnterSMSMainMenuWin create success' is at 0xd0be3
print("=== 1A. V05 EnterSMSMainMenuWin (before 0xb72efc) ===")
# Check what's right around 'mmisms main menu is open' in V05 (0x384ae4) and V09 (0xd0bbc)
print("V05 around 0x384a00..0x384ae0:")
disasm(u5, 0x384a20, 0x384ae4)

print("\n=== 1B. V09 around 0xd0b60..0xd0c60 (strings) and code around 0xd0a00..0xd0b14 ===")
print("V09 strings at 0xd0ba0..0xd0c80:", repr(u9[0xd0ba0:0xd0c80]))
disasm(u9, 0xd0a20, 0xd0b14)

print("\n=== 1C. V05 around 0xb72da0..0xb72e70 ===")
print("V05 strings at 0xb72efc..0xb72fc0:", repr(u5[0xb72efc:0xb72fc0]))
disasm(u5, 0xb72da0, 0xb72e70)

# 2. Check MMISMS_SHOW_CHAT_SMS_WIN_TAB in V05 (0x390b83) vs V09 (0xb85893)!
print("\n=== 2A. V05 MMISMS_SHOW_CHAT_SMS_WIN_TAB creation (before 0x390b83) ===")
disasm(u5, 0x390a60, 0x390b20)
print("\n=== 2B. V09 MMISMS_SHOW_CHAT_SMS_WIN_TAB creation (before 0xb85893) ===")
disasm(u9, 0xb85770, 0xb85830)
