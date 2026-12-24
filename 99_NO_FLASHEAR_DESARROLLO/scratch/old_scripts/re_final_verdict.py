import struct, re
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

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

# === CHECK A: Trace MMISMS_SHOW_CHAT_SMS_WIN_TAB in V05 ===
# Earlier we found 'mmisms MMISMS_SHOW_CHAT_SMS_WIN_TAB create success' at 0x390b83 in V05!
# Let's disassemble the function that references 0x390b83 (around 0x390d00..0x391000 or 0x390800..0x390b00)
# Wait: search for ADR referencing 0x390b83 (or 0x390b7c) in 0x390700..0x390f00!
print("=== A1. Find who references 'mmisms MMISMS_SHOW_CHAT_SMS_WIN_TAB create success' (0x88390b7c) in V05 ===")
s_va = U_BASE + u5.find(b'mmisms MMISMS_SHOW_CHAT_SMS_WIN_TAB create success')
print(f"String VA = 0x{s_va:08x}")
for off in range(s_va - U_BASE - 1024, s_va - U_BASE, 2):
    va = U_BASE + off
    hw = struct.unpack_from('<H', u5, off)[0]
    if (hw & 0xf800) == 0xa000: # ADR Rd, #imm*4
        target = ((va + 4) & ~3) + (hw & 0xff) * 4
        if abs(target - s_va) <= 4:
            print(f"  ADR at 0x{va:08x} -> 0x{target:08x}")
            # Disassemble around it (100 bytes before to 40 bytes after)
            for insn in md.disasm(u5[off-120:off+40], va-120):
                print(f"    0x{insn.address:08x}: {insn.mnemonic:<10} {insn.op_str}")

# Also check 'mmisms HandleSmsChatMenuOptOK' in V05 (around 0xb725xx)
h_off = u5.find(b'mmisms HandleSmsChatMenuOptOK')
print(f"\n=== A2. 'mmisms HandleSmsChatMenuOptOK' in V05 at file 0x{h_off:x} (VA 0x{U_BASE+h_off:08x}) ===")
# Check what WINDOW_TABLEs exist in V05 for CHATBOX_CHILD (around 0x886a8fd4 + ...)
print("\n=== A3. Inspecting WINDOW_TABLEs around 0x886a8fd4 (MMISMS_MSGBOX_MAIN_WIN_TAB) in V05 ===")
for delta in range(0, 0x200, 4):
    w = struct.unpack_from('<I', u5, 0x6a8fd4 + delta)[0]
    if (w & 0xffff0000) == 0x00070000:
        print(f"  0x{0x886a8fd4+delta:08x} (+0x{delta:03x}): win_id/ctrl_id = 0x{w:08x}")

# === CHECK B: Check what strings/code exist in V09's injected 0x88e50000..0x88fff000 region! ===
print("\n=== B. What is inside V09's injected region (0x88e50000..0x88fff600)? ===")
inj = u9[0xe50000:]
ascii_strs = [s.decode() for s in re.findall(rb'[A-Za-z0-9_ :./-]{6,}', inj) if any(k in s.lower() for k in [b'sms', b'chat', b'msg', b'thread', b'menu', b'kosher', b'holo', b'siddur', b'zman', b'volte', b'browser', b'game'])]
print(f"  Filtered ASCII strings in V09 injected region ({len(ascii_strs)}):", ascii_strs[:30])
# Also check UTF-16LE Hebrew strings in V09 injected region!
heb_strs = []
for m in re.finditer(rb'((?:[\x90-\xff]\x05|[\x20-\x2f]\x00){3,})', inj):
    try:
        st = m.group(1).decode('utf-16le').strip()
        if any(k in st for k in ['הודע', 'סמס', 'שיח', 'שרשור', 'צ\'אט', 'דואר', 'כשר', 'וולטה']):
            if st not in heb_strs:
                heb_strs.append(st)
    except: pass
print(f"  SMS/Kosher Hebrew strings in V09 injected region ({len(heb_strs)}):", heb_strs[:30])

# === CHECK C: Check EVERY reference to 0x00070008 (NV_SMS[8]=200B) and 0x00070011 (NV_SMS[17]=800B) and s_mmisms_order in V05! ===
print("\n=== C. Checking 200-SMS limit references in V05 (mmismsapp_order.c & NV_SMS) ===")
# Search for movs/movw/cmp with 0xc8 (200) in mmismsapp_order.c region (around 0xb3c000..0xb42000) and mmisms_read/receive/appcontrol
# Also check where 0x88aae3f8 (read NV_SMS[8]) and 0x88aae422 (write NV_SMS[8]) and 0x88aae470 / 0x88aae488 (NV_SMS[17]) are called!
for name, fn_va in [
    ('Read_NV_SMS_8 (200B)', 0x88aae3f8),
    ('Write_NV_SMS_8 (200B)', 0x88aae422),
    ('Write_NV_SMS_17 (800B)', 0x88aae470),
    ('Read_NV_SMS_17 (800B)', 0x88aae488),
]:
    callers = find_bl_callers(u5, fn_va)
    print(f"  Callers of {name} (0x{fn_va:08x}): {[hex(x) for x in callers]}")
