import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def find_u32(buf, val):
    pat = struct.pack('<I', val)
    res = []
    pos = 0
    while True:
        idx = buf.find(pat, pos)
        if idx == -1: break
        res.append(idx)
        pos = idx + 4
    return res

# 1. Search for 0x00070066 (MMISMS_CHATBOX_CHILD_WIN_ID) and 0x00070068 (MMISMS_SHOW_CHAT_SMS_WIN_ID)
# Wait: remember in MOCOR, WinIDs are sometimes offset by module base (0x00070000 or 0x00070001), let's verify!
# In re_chat_trigger_and_order.py earlier, at 0x88390c22 (inside mmisms_showsmswin.c):
#   0x88390c22: ldr r0, [pc, #0x3c4] ; =0x000700c0
#   0x88390c24: subs r0, #0xb5       ; 0x000700c0 - 0xb5 = 0x0007000b = MMISMS_SHOWMSG_WIN_ID!! (idx 10 -> 0x0007000b!)
#   0x88390c42: ldr r0, [pc, #0x3a4] ; =0x000700c0
#   0x88390c44: subs r0, #0x89       ; 0x000700c0 - 0x89 = 0x00070037 !!
# So our index mapping idx -> (0x00070001 + idx) is 100% EXACT!!
# Therefore:
#   MMISMS_CHATBOX_CHILD_WIN_ID  = 0x00070066
#   MMISMS_SHOW_CHAT_SMS_WIN_ID  = 0x00070068
#   MMISMS_MSGBOX_MAIN_WIN_ID    = 0x00070011
#   MMISMS_MTBOX_CHILD_WIN_ID    = 0x00070016

print("=== 1. Where is MMISMS_CHATBOX_CHILD_WIN_ID (0x00070066) referenced in V05 and V09? ===")
for label, buf in [('V05', u5), ('V09', u9)]:
    for name, wid in [
        ('CHATBOX_CHILD (0x70066)', 0x00070066),
        ('SHOW_CHAT_SMS (0x70068)', 0x00070068),
        ('MSGBOX_MAIN   (0x70011)', 0x00070011),
        ('MTBOX_CHILD   (0x70016)', 0x00070016),
    ]:
        hits = find_u32(buf, wid)
        print(f"  {label} {name}: {len(hits)} hits -> {[hex(U_BASE+x) for x in hits[:8]]}")

# 2. Check MMISMS_MSGBOX_MAIN_WIN_ID creation in V05 (around 0x38b543) AND V09 (around 0x38a827)!
# Let's check the WinTab structs for MMISMS_MSGBOX_MAIN_WIN_ID and MMISMS_CHATBOX_CHILD_WIN_ID in V05!
# In MOCOR, a WINDOW_TABLE has {WIN_FUNC, func_ptr, WIN_ID, win_id, ...}
print("\n=== 2. Searching WINDOW_TABLEs containing 0x00070066 (CHATBOX_CHILD) and 0x00070068 (SHOW_CHAT_SMS) in V05 ===")
for name, wid in [('CHATBOX_CHILD', 0x00070066), ('SHOW_CHAT_SMS', 0x00070068), ('MSGBOX_MAIN', 0x00070011)]:
    for off in find_u32(u5, wid):
        # Check if previous uint32 is WIN_ID tag (usually 0x00000001..0x00000010)
        prev = struct.unpack_from('<I', u5, off - 4)[0]
        prev2 = struct.unpack_from('<I', u5, off - 8)[0]
        prev3 = struct.unpack_from('<I', u5, off - 12)[0]
        nxt = struct.unpack_from('<I', u5, off + 4)[0]
        if prev < 32 and (prev2 & 0xff000000) == 0x88000000:
            print(f"  {name} WIN_TAB at 0x{U_BASE+off-12:08x}: tag={prev3}, func=0x{prev2:08x}, win_id_tag={prev}, win_id=0x{wid:08x}, next=0x{nxt:08x}")

# 3. Check WHO opens/references MMISMS_CHATBOX_CHILD_WIN_ID's WIN_TAB in V05 AND V09!
print("\n=== 3. Checking XREFs to CHATBOX_CHILD_WIN_TAB in V05 vs V09 ===")
for label, buf in [('V05', u5), ('V09', u9)]:
    for off in find_u32(buf, 0x00070066):
        prev = struct.unpack_from('<I', buf, off - 4)[0]
        prev2 = struct.unpack_from('<I', buf, off - 8)[0]
        if prev < 32 and (prev2 & 0xff000000) == 0x88000000:
            tab_va = U_BASE + off - 12
            # Wait: WINDOW_TABLE starts with WIN_FUNC tag (4 bytes) before func_ptr, or sometimes WIN_HIDE_STATUS / etc.
            # Search for pointers in [tab_va - 24 .. tab_va]
            for d in range(0, 32, 4):
                xrefs = find_u32(buf, tab_va - d)
                if xrefs:
                    print(f"  {label}: CHATBOX WIN_TAB (0x{tab_va-d:08x}) XREFs: {[hex(U_BASE+x) for x in xrefs]}")
            # Also check func_ptr XREFs or code!
            print(f"  {label}: CHATBOX handler func = 0x{prev2:08x}")
            break
