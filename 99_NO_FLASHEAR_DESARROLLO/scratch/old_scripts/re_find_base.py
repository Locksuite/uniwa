import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

def find_exact_base(path, label, test_str):
    with open(path, 'rb') as f:
        data = f.read()
    # Find strings in rodata (near the end of the image, or window ID table)
    s_off = data.find(test_str)
    print(f"=== {label} ===")
    print(f"String {test_str!r} at file off 0x{s_off:x} (payload 0x{s_off-512:x})")
    
    # Also disassemble first 60 bytes of payload for USER image to see its literal pool pointers!
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    if label == 'USER':
        # Check literal pool around 0x200..0x600
        for i in range(0x200, 0x260, 2):
            pass
        for insn in md.disasm(data[0x200:0x250], 0x200):
            print(f"  0x{insn.address:04x}: {insn.mnemonic:<8} {insn.op_str}")
        # Check literal pool loaded by 49ac at 0x21e: (0x21e & ~3) + 4 + 0xac*4 = 0x220 + 0x2b0 = 0x4d0
        for off in range(0x4c0, 0x4f0, 4):
            val = struct.unpack_from('<I', data, off)[0]
            print(f"  pool[0x{off:04x}] = 0x{val:08x}")

    # Check pointers in the entire image pointing to well-known strings
    # Specifically for USER, check MMISMS_MSGBOX_MAIN_WIN_ID in the window name table (offset ~0x40c000 or similar)
    # Earlier we saw strings like 'mmisms_messageboxwin.c' and 'MMISMS_SHOWMSG_WIN_TAB'
    # Let's check what 32-bit pointers sit next to 'mmisms_messageboxwin.c' or 'mmisms_showsmswin.c'
    for idx_str in [b'mmisms_messageboxwin.c', b'MMISMS_MSGBOX_WIN_ID']:
        p = data.find(idx_str)
        if p != -1:
            print(f"  Found {idx_str} at file 0x{p:x}")
            # Search exact match for (base + p) or (base + p - 512) for common bases 0x80000000..0x89000000 step 0x1000
            # Fast way: check all 4-byte aligned words in [0x80000000, 0x90000000] whose (val - p) % 0x1000 == 0 or (val - (p-512)) % 0x1000 == 0
            hits = {}
            for o in range(512, len(data)-4, 4):
                v = struct.unpack_from('<I', data, o)[0]
                if 0x80000000 <= v <= 0x90000000:
                    d1 = v - p
                    d2 = v - (p - 512)
                    if (d1 & 0xfff) == 0 and 0x80000000 <= d1 <= 0x8fffffff:
                        hits[('file', hex(d1))] = hits.get(('file', hex(d1)), 0) + 1
                    if (d2 & 0xfff) == 0 and 0x80000000 <= d2 <= 0x8fffffff:
                        hits[('payl', hex(d2))] = hits.get(('payl', hex(d2)), 0) + 1
            print("    Base hits:", sorted(hits.items(), key=lambda x: -x[1])[:5])

find_exact_base('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'KERNEL', b'NV_ME_SMS_SUPPORTED')
find_exact_base('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'USER', b'mmisms_messageboxwin.c')
