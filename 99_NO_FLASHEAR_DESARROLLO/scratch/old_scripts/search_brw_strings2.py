with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

chunk = data[6102000:6104000]
import re
for s in re.findall(rb'\[BRW\][A-Za-z0-9_ :.-]+', chunk):
    print(" ", s.decode())
