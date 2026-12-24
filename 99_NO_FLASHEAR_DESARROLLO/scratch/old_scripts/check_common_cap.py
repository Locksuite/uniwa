with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k_data = f.read()

import struct, re
str_idx = k_data.find(b'common_capablility last')
print(f"String at {str_idx}")
target_va = 0x80a06000 + str_idx
b_va = struct.pack('<I', target_va)

pos = 0
matches = []
while True:
    idx = k_data.find(b_va, pos)
    if idx == -1: break
    matches.append(idx)
    pos = idx + 4
print("Found references at:", matches)

for m in matches:
    chunk = k_data[m-100:m+20]
    print(f"Code near {m}:")
    # look for constants or LDR
    for i in range(0, len(chunk)-4, 4):
        val = struct.unpack_from('<I', chunk, i)[0]
        print(f"  {m-100+i:x}: 0x{val:08x}")
