with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u_data = f.read()

import re

for off in [3609904, 3750178, 3752844]:
    print(f"=== Offset {off} (0x{off:x}) ===")
    chunk = u_data[max(0, off-500):min(len(u_data), off+500)]
    c_files = re.findall(rb'[a-zA-Z0-9_]+\.c\x00', chunk)
    print("  Nearby C files:", [c.decode().strip('\x00') for c in c_files])
    logs = re.findall(rb'MMISMS[A-Za-z0-9_ :%=-]+', chunk)
    print("  Nearby logs:", [l.decode() for l in logs[:5]])
