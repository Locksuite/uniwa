with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

idx = data.find(b'mmibrowser_manager_func.c')
print("Found mmibrowser_manager_func.c at:", idx)
if idx != -1:
    chunk = data[idx:idx+3000]
    import re
    for s in re.findall(rb'\[BRW\][A-Za-z0-9_ :.-]+', chunk):
        print(" ", s.decode())
