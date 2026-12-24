with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k_data = f.read()

import struct

# In ARM Thumb, loading 44 (0x2c) or passing 0x2c to NVITEM_Read
# Let's search for literal pools with 0x002c or MOV R0/R1, #0x2c
# MOV R0, #44 -> 20 2c
# MOV R1, #44 -> 21 2c
# MOV R2, #44 -> 22 2c
for pat, desc in [(b'\x2c\x20', 'MOV R0, #44'), (b'\x2c\x21', 'MOV R1, #44'), (b'\x2c\x22', 'MOV R2, #44')]:
    pos = 0
    while True:
        idx = k_data.find(pat, pos)
        if idx == -1:
            break
        # check if nearby has NV or Read
        chunk = k_data[max(0, idx-40):min(len(k_data), idx+60)]
        if any(k in chunk.lower() for k in [b'nv', b'read', b'sms', b'item']):
            print(f"{desc} at {idx}: {repr(chunk)}")
        pos = idx + 2
