with open('scratch/fw_b28b/EXEC_KERNEL_IMAGE.bin', 'rb') as f:
    k_data = f.read()

idx = k_data.find(b'sms_valid_num')
print('Found sms_valid_num at:', idx)
if idx != -1:
    chunk = k_data[idx-150:idx+250]
    import re
    for s in re.findall(rb'[A-Za-z0-9_():= <.,%/-]{4,}', chunk):
        print(' ', s.decode())
