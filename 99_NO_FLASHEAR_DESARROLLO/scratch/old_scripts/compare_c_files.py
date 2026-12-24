import re

with open('scratch/fw_kosher/EXEC_USER_IMAGE.bin', 'rb') as f:
    u_kosh = f.read()
with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u_b28 = f.read()

c_kosh = set(re.findall(rb'[a-zA-Z0-9_]+\.c\x00', u_kosh))
c_b28 = set(re.findall(rb'[a-zA-Z0-9_]+\.c\x00', u_b28))

print("C files only in Kosher:")
for c in sorted(c_kosh - c_b28):
    print(" +", c.decode().strip('\x00'))

print("\nC files only in Original (removed in Kosher):")
for c in sorted(c_b28 - c_kosh):
    print(" -", c.decode().strip('\x00'))
