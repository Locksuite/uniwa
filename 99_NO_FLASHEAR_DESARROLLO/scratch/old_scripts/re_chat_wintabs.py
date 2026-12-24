import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u5 = f.read()
with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u9 = f.read()

U_BASE = 0x88000000
md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)

def dump_words(buf, va, before=16, after=32):
    off = va - U_BASE
    print(f"  Dump around 0x{va:08x}:")
    for o in range(off - before, off + after, 4):
        w = struct.unpack_from('<I', buf, o)[0]
        mark = " <---" if o == off else ""
        print(f"    0x{U_BASE+o:08x}: 0x{w:08x}{mark}")

print("=== V05 CHATBOX_CHILD (0x8840a238) & SHOW_CHAT_SMS (0x88bf7374) ===")
dump_words(u5, 0x8840a238, 16, 48)
dump_words(u5, 0x88bf7374, 16, 48)

print("\n=== V09 CHATBOX_CHILD (0x88c1efc8, 0x88f908d8) & SHOW_CHAT_SMS (0x88c1f018, 0x88f935f0) ===")
dump_words(u9, 0x88c1efc8, 16, 48)
dump_words(u9, 0x88c1f018, 16, 48)
dump_words(u9, 0x88f908d8, 16, 32)
dump_words(u9, 0x88f935f0, 16, 32)
