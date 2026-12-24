import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB

def inspect_image_base(path, label):
    with open(path, 'rb') as f:
        data = f.read()
    print(f"=== {label} ({len(data)} bytes) ===")
    # DHTB header is 512 bytes
    payload = data[512:]
    print("First 64 bytes of payload (offset 0x200):")
    for i in range(0, 64, 4):
        v = struct.unpack_from('<I', payload, i)[0]
        print(f"  +0x{i:02x} (file 0x{512+i:03x}): 0x{v:08x}")

    # Find a unique string and search for its pointer in the binary to confirm exact base VA!
    if label == 'KERNEL':
        test_str = b'storage_indx < (MIN(mnm_me_sms_common_g.user_set_nv_sms_max_num,MN_NEW_SMS_IN_NV_MAX_NUM))'
    else:
        test_str = b'mmisms_messageboxwin.c'

    s_off = data.find(test_str)
    print(f"Test string '{test_str[:30].decode()}' at file offset 0x{s_off:x} (payload offset 0x{s_off-512:x})")

    # Search for any 4-byte aligned word whose low 12 bits match (s_off - 512) & 0xfff or s_off & 0xfff
    low12_p = (s_off - 512) & 0xfff
    low12_f = s_off & 0xfff
    candidates_p = {}
    candidates_f = {}
    for off in range(512, len(data)-4, 4):
        val = struct.unpack_from('<I', data, off)[0]
        if (val & 0xf0000000) in (0x80000000, 0x10000000, 0x00000000, 0x90000000, 0x60000000):
            if (val & 0xfff) == low12_p:
                base = val - (s_off - 512)
                if (base & 0xfff) == 0:
                    candidates_p[base] = candidates_p.get(base, 0) + 1
            if (val & 0xfff) == low12_f:
                base = val - s_off
                if (base & 0xfff) == 0:
                    candidates_f[base] = candidates_f.get(base, 0) + 1
    print("Candidate bases (VA = base + payload_off):", {hex(k): v for k, v in sorted(candidates_p.items(), key=lambda x: -x[1])[:5]})
    print("Candidate bases (VA = base + file_off):   ", {hex(k): v for k, v in sorted(candidates_f.items(), key=lambda x: -x[1])[:5]})

inspect_image_base('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'KERNEL')
print()
inspect_image_base('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'USER')
