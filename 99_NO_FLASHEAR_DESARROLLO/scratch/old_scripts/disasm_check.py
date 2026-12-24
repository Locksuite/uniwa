with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k_data = f.read()

import struct

# Let's inspect bytes from 4133000 to 4133240
# In ARM Thumb, let's decode instructions
chunk = k_data[4133000:4133240]
for i in range(0, len(chunk)-2, 2):
    hw = struct.unpack_from('<H', chunk, i)[0]
    file_off = 4133000 + i
    # check comparisons or immediates
    # CMP Rn, #imm (0x2800 | (Rn << 8) | imm)
    if (hw & 0xF800) == 0x2800:
        reg = (hw >> 8) & 0x7
        imm = hw & 0xFF
        print(f"[{file_off:x}] CMP R{reg}, #{imm} (0x{imm:x})")
    elif (hw & 0xF800) == 0x2000:
        reg = (hw >> 8) & 0x7
        imm = hw & 0xFF
        print(f"[{file_off:x}] MOV R{reg}, #{imm} (0x{imm:x})")
    # LDR.N Rn, [PC, #imm]
    elif (hw & 0xF800) == 0x4800:
        reg = (hw >> 8) & 0x7
        imm = (hw & 0xFF) * 4
        # target address = (file_off & ~3) + 4 + imm
        target_off = (file_off & ~3) + 4 + imm
        if target_off + 4 <= len(k_data):
            val = struct.unpack_from('<I', k_data, target_off)[0]
            print(f"[{file_off:x}] LDR R{reg}, [PC, #{imm}] -> 0x{val:08x} ({val})")
