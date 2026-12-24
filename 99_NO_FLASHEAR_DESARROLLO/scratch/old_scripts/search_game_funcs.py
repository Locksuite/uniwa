with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

# Let's search for function names starting with MMIGAME_
import re
games = sorted(set(re.findall(rb'MMIGAME_[A-Za-z0-9_]+', data)))
for g in games:
    print(g.decode())
