import re

with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

for target in [b'holosys', b'holoutil', b'aspeed']:
    idx = data.find(target)
    if idx != -1:
        chunk = data[max(0, idx-100):min(len(data), idx+1500)]
        print(f"=== {target.decode()} strings ===")
        for s in re.findall(rb'[A-Za-z0-9_ -]{4,}', chunk):
            print(" ", s.decode())
