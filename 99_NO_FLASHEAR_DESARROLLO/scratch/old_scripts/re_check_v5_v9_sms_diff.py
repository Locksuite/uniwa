import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

# 1. Decode the SMS Window ID name table (Module 7 = 0x0007xxxx) in V05!
# Earlier we saw fixed-width 50-byte strings around 0x40b500..0x40ca00!
# Let's find the start of module 7 win IDs!
first_sms_win = u5.find(b'MMISMS_NEWMSG_WIN_ID')
# Let's search for the first MMISMS_ win ID in the 0x40b000..0x40d000 region
import re
win_matches = list(re.finditer(rb'MMISMS_[A-Z0-9_]+WIN_ID\x00+', u5[0x40b000:0x40d000]))
print(f"=== 1. SMS Window IDs in table ({len(win_matches)} entries) ===")
# Check stride between consecutive entries
if len(win_matches) >= 2:
    stride = win_matches[1].start() - win_matches[0].start()
    print(f"  Table starts at 0x{0x40b000 + win_matches[0].start():x}, stride = {stride} bytes")
    base_tbl = 0x40b000 + win_matches[0].start()
    # Check 5 entries before it just to find index 0 (0x00070001)
    for i in range(-2, len(win_matches)+2):
        off = base_tbl + i * stride
        s = u5[off:off+stride].split(b'\x00')[0].decode(errors='ignore')
        if i < 25 or 'CHAT' in s or 'BOX' in s or 'SHOW' in s or 'MAIN' in s:
            print(f"  idx {i:3d} (0x0007{i+1:04x}?): {s}")

# 2. Check the 5 child window functions called by MMISMS_MSGBOX_MAIN_WIN_ID:
# 0x885c79d6, 0x885c7a36, 0x885c7b56, 0x885c7ba0, 0x885c7cf0
print("\n=== 2. What are 0x885c79d6..0x885c7cf0? (Check strings/constants inside them) ===")
for fn in [0x885c79d6, 0x885c7a36, 0x885c7b56, 0x885c7ba0, 0x885c7cf0]:
    off = fn - U_BASE
    print(f"  Fn 0x{fn:08x}:")
    for insn in md.disasm(u5[off:off+60], fn):
        if insn.mnemonic in ('ldr', 'adr', 'movw', 'movs', 'bl'):
            extra = ""
            if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
                try:
                    imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
                    pva = ((insn.address + 4) & ~3) + imm
                    val = struct.unpack_from('<I', u5, pva - U_BASE)[0]
                    extra = f" ; =0x{val:08x}"
                except Exception: pass
            print(f"    0x{insn.address:08x}: {insn.mnemonic:<8} {insn.op_str}{extra}")

# 3. Check MMISMS_ORDER size in mmismsapp_order.c (V05)!
# Remember MMIAPISMS_InitModule called 0x885e7dbc right after registering callbacks!
# Let's disassemble 0x885e7dbc (and check what global arrays/sizes it initializes!)
print("\n=== 3. Disasm 0x885e7dbc (called by MMIAPISMS_InitModule) ===")
for insn in md.disasm(u5[0x5e7dbc:0x5e7e30], 0x885e7dbc):
    extra = ""
    if insn.mnemonic.startswith('ldr') and '[pc,' in insn.op_str:
        try:
            imm = int(insn.op_str.split('#')[1].split(']')[0], 0)
            pva = ((insn.address + 4) & ~3) + imm
            val = struct.unpack_from('<I', u5, pva - U_BASE)[0]
            extra = f" ; =0x{val:08x} ({val})"
        except Exception: pass
    print(f"  0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}{extra}")

# 4. Check what cs.c, lr.c, sr.c, aspeed.c are in V09!
print("\n=== 4. Inspecting V09 extra C files (cs.c, lr.c, sr.c, aspeed.c) ===")
for fn in [b'cs.c\x00', b'lr.c\x00', b'sr.c\x00', b'aspeed.c\x00']:
    idx = u9.find(fn)
    if idx != -1:
        chunk = u9[max(0, idx-100):min(len(u9), idx+200)]
        strs = [s.decode() for s in re.findall(rb'[A-Za-z0-9_ .:/-]{4,}', chunk)]
        print(f"  {fn[:-1].decode()}: {strs[:10]}")
