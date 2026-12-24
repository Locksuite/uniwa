with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u_data = f.read()

import re
# find nearest .c before and after 3609904
before_c = [m.start() for m in re.finditer(rb'[a-zA-Z0-9_]+\.c\x00', u_data[:3609904])]
after_c = [m.start() for m in re.finditer(rb'[a-zA-Z0-9_]+\.c\x00', u_data[3609904:3609904+100000])]

if before_c:
    b_off = before_c[-1]
    print("Nearest C file before:", u_data[b_off:b_off+40].split(b'\x00')[0].decode())
if after_c:
    a_off = 3609904 + after_c[0]
    print("Nearest C file after:", u_data[a_off:a_off+40].split(b'\x00')[0].decode())
