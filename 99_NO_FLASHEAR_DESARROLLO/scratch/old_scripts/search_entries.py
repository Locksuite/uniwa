with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

import re

# Look for functions that open browser
print("=== Browser entry functions ===")
for m in set(re.findall(rb'MMIBROWSER_[A-Za-z0-9_]+', data)):
    s = m.decode()
    if any(k in s.lower() for k in ['enter', 'open', 'init', 'start', 'main', 'win_id']):
        print(" ", s)

print("\n=== Game entry functions ===")
for m in set(re.findall(rb'MMIGAME_[A-Za-z0-9_]+', data)):
    s = m.decode()
    if any(k in s.lower() for k in ['enter', 'open', 'init', 'start', 'main', 'win_id']):
        print(" ", s)
