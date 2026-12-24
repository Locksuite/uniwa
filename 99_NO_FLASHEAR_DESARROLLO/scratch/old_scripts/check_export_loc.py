with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u_data = f.read()

idx = u_data.find(b'MMISMS_SETTING_EXPORT_LOC_WIN_ID')
print("Found at:", idx)
chunk = u_data[idx-100:idx+400]
print(repr(chunk))
