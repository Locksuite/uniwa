with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

for term in [b'mmibrowser_wintable.c', b'mmigame_wintab.c', b'mmigame_snake_wintab.c']:
    idx = data.find(term)
    print(term.decode(), 'found at:', idx)
    if idx != -1:
        chunk = data[max(0, idx-50):min(len(data), idx+500)]
        print(repr(chunk))
