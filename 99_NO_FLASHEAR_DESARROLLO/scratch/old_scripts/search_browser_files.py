import re

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

c_files = sorted(set(re.findall(rb'[a-zA-Z0-9_]+\.c\x00', data)))
for f in c_files:
    fn = f.decode().strip('\x00').lower()
    if any(k in fn for k in ['browser', 'wap', 'opera', 'game', 'snake', 'net', 'http', 'dorado', 'facebook']):
        print(" ", fn)
