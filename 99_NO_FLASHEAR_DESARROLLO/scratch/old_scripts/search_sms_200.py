with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u_data = f.read()

# Inspect SMS code region (3,500,000 to 4,000,000)
sms_region = u_data[3500000:4000000]

import struct

patterns = [
    (b'\xc8\x20', 'MOVS R0, #200'),
    (b'\xc8\x21', 'MOVS R1, #200'),
    (b'\xc8\x22', 'MOVS R2, #200'),
    (b'\xc8\x23', 'MOVS R3, #200'),
    (b'\xc8\x28', 'CMP R0, #200'),
    (b'\xc8\x29', 'CMP R1, #200'),
    (b'\xc8\x2a', 'CMP R2, #200'),
    (b'\xc8\x2b', 'CMP R3, #200'),
    (b'\xc8\x2c', 'CMP R4, #200'),
]

print("Matches in SMS region:")
for pat, desc in patterns:
    pos = 0
    while True:
        idx = sms_region.find(pat, pos)
        if idx == -1:
            break
        abs_off = 3500000 + idx
        # print context
        ctx = sms_region[max(0, idx-20):min(len(sms_region), idx+20)]
        print(f"  {desc} at abs {abs_off} (0x{abs_off:x})")
        pos = idx + 2
