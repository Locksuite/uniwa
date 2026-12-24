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
        print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

# 1. Check mmisms_messageboxwin.c in V05 vs V09!
# Earlier we saw 'MMISMS_MSGBOX_MAIN_WIN_ID create success' in V05 at 0x38b543 and V09 at 0x38a827!
# Let's check what box types / tabs MMISMS_MSGBOX_MAIN_WIN_ID creates in V05 and V09!
print("=== 1. Comparing mmisms_messageboxwin.c around MMISMS_MSGBOX_MAIN_WIN_ID (V05 vs V09) ===")
print("--- V05 (0x38b460..0x38b51c) ---")
disasm(u5, 0x38b460, 0x38b51c)
print("--- V09 (0x38a744..0x38a800) ---")
disasm(u9, 0x38a744, 0x38a800)

# 2. Check MMISMS_SHOW_CHAT_SMS_WIN_TAB in V05 (0x390b83): who calls the function containing 0x390b83?
print("\n=== 2. Function creating MMISMS_SHOW_CHAT_SMS_WIN_TAB in V05 (0x390b10..0x390c40) ===")
# Check where 'MMISMS_SHOW_CHAT_SMS_WIN_TAB create success' (0x390b83) is loaded via ADR or LDR
disasm(u5, 0x390bd0, 0x390cb0)

# 3. Check ALL strings in V05 and V09 mentioning 'chat' or 'Chat' or 'CHAT' in SMS context!
import re
print("\n=== 3. Checking all SMS chat functions / logs in V05 vs V09 ===")
for label, buf in [('V05', u5), ('V09', u9)]:
    hits = sorted(set(m.group(0).decode(errors='ignore') for m in re.finditer(rb'[^\x00]{0,40}chat[^\x00]{0,40}', buf, re.IGNORECASE) if b'sms' in m.group(0).lower() or b'chatbox' in m.group(0).lower()))
    print(f"  {label} ({len(hits)}): {hits}")

# 4. Check MMISMS_ORDER max count in mmismsapp_order.c (V05)!
# Search for g_mmisms_order or mmismsapp_order.c logs/asserts!
ord_off = u5.find(b'mmismsapp_order.c')
print(f"\n=== 4. mmismsapp_order.c at 0x{ord_off:x} ===")
# Print all readable strings within +-4000 bytes of mmismsapp_order.c
chunk = u5[ord_off-1000:ord_off+4000]
for s in re.findall(rb'[A-Za-z0-9_ :%<>.,=()-]{8,}', chunk):
    if any(k in s.lower() for k in [b'sms', b'order', b'max', b'num', b'full', b'200', b'chat', b'box', b'node']):
        print(" ", s.decode())
