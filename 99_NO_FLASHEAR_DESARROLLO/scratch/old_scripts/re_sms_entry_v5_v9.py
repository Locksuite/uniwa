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
                if U_BASE + 0x200 <= val < U_BASE + len(buf):
                    so = val - U_BASE
                    st = buf[so:so+50].split(b'\x00')[0]
                    if len(st) >= 4 and all(32 <= b < 127 for b in st):
                        extra += f" '{st.decode()}'"
            except Exception: pass
        print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

# 1. Inspect 0x881389a0 (V05) and 0x88145810 (V09) — the WINDOW_TABLE referencing SHOW_CHAT_SMS!
print("=== 1. V05 around 0x881389a0 ===")
for o in range(0x138970, 0x1389e0, 4):
    print(f"  0x{U_BASE+o:08x}: 0x{struct.unpack_from('<I', u5, o)[0]:08x}")

print("=== 1B. V09 around 0x88145810 ===")
for o in range(0x1457e0, 0x145850, 4):
    print(f"  0x{U_BASE+o:08x}: 0x{struct.unpack_from('<I', u9, o)[0]:08x}")

# 2. Check MMISMS_EnterSMSMainMenuWin in V05 (find who references 'MMISMS_EnterSMSMainMenuWin create success' at 0xb72f3f)
# Look at 0x88b72d00..0x88b72ec0 (full EnterSmsCorrespondingMenu + EnterSMSMainMenuWin in V05!)
print("\n=== 2. V05 mmisms_mainmenuwin.c code (0x88b72c80..0x88b72e80) ===")
disasm(u5, 0x88b72c80, 0x88b72d90)

# 3. Check ALL functions that call MMISMS_OpenChatBox or MMISMS_EnterSmsBox or MMISMS_SHOW_CHAT_SMS_WIN_TAB!
# Where is 0x881389a0 (or its table start) referenced in V05?
# Wait: let's check what 0x8838b4ec..0x8838b51a is in mmisms_messageboxwin.c:
# Earlier we saw 0x8838b543 = 'MMISMS_MSGBOX_MAIN_WIN_ID create success'
# Let's disassemble 0x8838b51c..0x8838b664 (around MMISMS_MSGBOX_MAIN_WIN_ID creation!) in V05!
print("\n=== 3. V05 MMISMS_MSGBOX_MAIN_WIN_ID creation (0x8838b580..0x8838b720) ===")
disasm(u5, 0x8838b580, 0x8838b720)
