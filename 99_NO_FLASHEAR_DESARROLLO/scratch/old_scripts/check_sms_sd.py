with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u_data = f.read()

import re

# Search for SMS export / SD card storage
print("=== SMS SD / Export functions ===")
for m in set(re.findall(rb'MMISMS_[A-Za-z0-9_]*EXPORT[A-Za-z0-9_]*', u_data)):
    print(" ", m.decode())

for m in set(re.findall(rb'MMISMS_[A-Za-z0-9_]*STORAGE[A-Za-z0-9_]*', u_data)):
    print(" ", m.decode())

for m in set(re.findall(rb'MMISMS_[A-Za-z0-9_]*CARD[A-Za-z0-9_]*', u_data)):
    print(" ", m.decode())
