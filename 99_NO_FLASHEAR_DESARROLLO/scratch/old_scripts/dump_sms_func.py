with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    data = f.read()

import struct

chunk = data[4133100:4133350]
print("Code around offset 4133240:")
for i in range(0, len(chunk)-4, 4):
    val = struct.unpack_from('<I', chunk, i)[0]
    print(f"Offset {4133100+i:x} ({4133100+i}): 0x{val:08x}")
