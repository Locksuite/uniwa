with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

idx = 0
while True:
    idx = data.find(b'MMIBROWSER_Init', idx)
    if idx == -1:
        break
    print(f"Found MMIBROWSER_Init at {idx}")
    chunk = data[max(0, idx-40):min(len(data), idx+100)]
    print(repr(chunk))
    idx += len(b'MMIBROWSER_Init')
