with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

import re
for term in [b'MAINMENU_PASTIME', b'MAINMENU_WIN_ID', b'MAINMENU_TOOLS', b'MAINMENU_SETTINGS']:
    idx = data.find(term)
    print(term.decode(), 'found at:', idx)
    if idx != -1:
        chunk = data[max(0, idx-60):min(len(data), idx+150)]
        print(repr(chunk))
