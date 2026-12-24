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

print("=== 1. V05 MMISMS_EnterMessageBoxWin (0x8838b124..0x8838b200) ===")
disasm(u5, 0x8838b124, 0x8838b220)

print("\n=== 2. Check V05: what is box_type 5/6 in MMISMS_EnterMessageBoxWin / MMISMS_OpenChatBox? ===")
# Look at 0x8838b46a earlier: cmp r0, #6 (in mmisms_messageboxwin.c!)
# Check ALL functions in V05 that reference 0x8840a238 (CHATBOX_CHILD) or box_type == 6!
# Remember earlier 0x88138984 pointed to 0x8840a1c0 (which is 0x78 bytes = 3 * 40 bytes before 0x8840a238!)
# Let's dump the 40-byte entries starting at 0x8840a1c0!
print("Entries at 0x8840a1c0 (stride 40 bytes):")
for i in range(6):
    va = 0x8840a1c0 + i * 40
    wid = struct.unpack_from('<I', u5, va - U_BASE)[0]
    print(f"  [{i}] 0x{va:08x}: win_id=0x{wid:08x}")

print("\n=== 3. Check what V09's hook at 0x88e5703c actually does (conceptually, NOT to copy) ===")
disasm(u9, 0x88e5703c, 0x88e570b0)
