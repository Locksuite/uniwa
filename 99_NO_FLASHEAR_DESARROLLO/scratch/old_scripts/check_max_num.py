with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k_data = f.read()

# Let's inspect where MN_NEW_SMS_IN_NV_MAX_NUM assert string (at 12050652) is referenced
import struct

target_va = 0x80a06000 + 12050652
b_va = struct.pack('<I', target_va)
print(f"Target VA for MN_NEW_SMS_IN_NV_MAX_NUM assert string: 0x{target_va:08x}")

# search for this pointer in the code
pos = 0
found = []
while True:
    idx = k_data.find(b_va, pos)
    if idx == -1:
        break
    found.append(idx)
    pos = idx + 4

print("Found references at:", found)

for off in found:
    print(f"\n--- Code near literal pool at {off} (0x{off:x}) ---")
    chunk = k_data[off-150:off+50]
    # print instructions before literal pool
    # look for CMP, MOV, LDR
    for i in range(0, len(chunk)-2, 2):
        hw = struct.unpack_from('<H', chunk, i)[0]
        # check if it's CMP Rx, #200 (200 is 0xc8: 0x28c8 to 0x2fc8)
        if (hw & 0xFF00) in [0x2800, 0x2900, 0x2A00, 0x2B00]: # CMP Rn, #imm
            imm = hw & 0xFF
            reg = (hw >> 8) & 0x7
            print(f"  CMP R{reg}, #{imm} at relative {i} (file {off-150+i})")
        elif (hw & 0xFF00) in [0x2000, 0x2100, 0x2200, 0x2300]: # MOV Rn, #imm
            imm = hw & 0xFF
            reg = (hw >> 8) & 0x7
            print(f"  MOV R{reg}, #{imm} at relative {i} (file {off-150+i})")
