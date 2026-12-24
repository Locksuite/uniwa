import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

# 1. Dump sms_nv_len[] at 0x881332a0 (27 uint16 entries)
print("=== 1. sms_nv_len[] at 0x881332a0 (V05) ===")
lens = [struct.unpack_from('<H', u5, 0x1332a0 + i*2)[0] for i in range(27)]
for i, l in enumerate(lens):
    print(f"  NV_SMS[{i:2d}] (0x0007{i:04x}): {l} bytes (0x{l:x})")

# 2. Check MMISMS_ORDER max count in mmismsapp_order.c (around 0xb3c5dc and g_mmisms_order)
# Let's check what 0x885e81be cleared (g_mmisms_global = 0x81ace958, size = 0x2704)
# And check mmismsapp_main.c around 0x885e81f4..0x885e8280 to see what else is initialized!
print("\n=== 2. MMIAPISMS_InitModule continuation (0x885e81e8..0x885e8280) ===")
for insn in md.disasm(u5[0x5e81e8:0x5e8280], 0x885e81e8):
    extra = ""
    if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
        try:
            imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
            pva = ((insn.address + 4) & ~3) + imm
            val = struct.unpack_from('<I', u5, pva - U_BASE)[0]
            extra = f" ; =0x{val:08x} ({val})"
        except Exception:
            pass
    print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

# 3. Check SMS CHAT MODE in V05 vs V09!
# Find MMISMS_EnterSMSMainMenuWin in BOTH V05 and V09!
print("\n=== 3. SMS Main Menu & Chat Mode in V05 vs V09 ===")
for label, buf in [('V05 (Original)', u5), ('V09 (Kosher)', u9)]:
    print(f"\n--- {label} ---")
    for s in [b'mmisms main menu is open', b'MMISMS_EnterSMSMainMenuWin create success', b'MMISMS_MSGBOX_MAIN_WIN_ID create success', b'MMISMS_SHOW_CHAT_SMS_WIN_TAB create success']:
        off = buf.find(s)
        print(f"  '{s.decode()}' at file 0x{off:x}")
    # Check mmisms_mainmenuwin.c functions in both!
    mm_off = buf.find(b'mmisms_mainmenuwin.c')
    print(f"  mmisms_mainmenuwin.c at 0x{mm_off:x}")
    # Disassemble 120 bytes before mm_off to see EnterSMSMainMenuWin!
    start = mm_off - 140
    for insn in md.disasm(buf[start:mm_off], U_BASE + start):
        print(f"    0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")
