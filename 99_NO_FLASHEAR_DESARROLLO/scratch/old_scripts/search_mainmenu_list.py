with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

chunk = data[6929500:6931500]
import re
for m in re.findall(rb'[A-Z0-9_]{6,}', chunk):
    print(" ", m.decode())
