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
    res, pos = [], 0
    while True:
        idx = buf.find(pat, pos)
        if idx == -1: break
        res.append(idx)
        pos = idx + 4
    return res

def inspect_wintab(buf, label, win_id_va):
    off = win_id_va - U_BASE
    print(f"=== {label} around 0x{win_id_va:08x} ===")
    for o in range(off - 40, off + 16, 4):
        w = struct.unpack_from('<I', buf, o)[0]
        va = U_BASE + o
        xrefs = find_u32(buf, va)
        xr_s = f"  <-- XREFs: {[hex(U_BASE+x) for x in xrefs]}" if xrefs else ""
        print(f"  0x{va:08x}: 0x{w:08x}{xr_s}")

inspect_wintab(u5, "V05 CHATBOX_CHILD", 0x8840a238)
inspect_wintab(u5, "V05 SHOW_CHAT_SMS", 0x88bf7374)
inspect_wintab(u9, "V09 CHATBOX_CHILD", 0x88c1efc8)
inspect_wintab(u9, "V09 SHOW_CHAT_SMS", 0x88c1f018)
