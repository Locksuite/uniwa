import struct, re

# 1. Check NV header and actual LTE bands / APN DB for Argentina (MCC 722)
with open('scratch/fw_b28b/ums9117_240X320BAR_48MB_CAT1_rel_nvitem.bin', 'rb') as f:
    nv1 = f.read()
with open('scratch/fw_kosher/ums9117_240X320BAR_48MB_CAT1_rel_nvitem.bin', 'rb') as f:
    nv2 = f.read()

print("NV1 first 4 bytes:", nv1[:4].hex(), "NV2 first 4 bytes:", nv2[:4].hex())

# Check APN DB in mmi_res_240X320.bin for MCC 722 (0x02d2)
with open('scratch/fw_b28b/mmi_res_240X320.bin', 'rb') as f:
    res = f.read()

# Earlier we saw APN entries like:
# \x05\x00\xe6\x00\x02\x00 -> 0x00e6 = 230 (Czech Rep), MNC = 02 (O2 CZ)!
# \x05\x00\x1e\x01\x01\x00 -> 0x011e = 286 (Turkey), MNC = 01 (Turkcell)!
# So MCC is stored as uint16 LE right after 0x0005!
# Argentina MCC = 722 = 0x02d2 -> bytes \xd2\x02
print("\n=== Searching APN DB for Argentina MCC 722 (0x02d2) ===")
pat_722 = b'\x05\x00\xd2\x02'
pos = 0
count_722 = 0
while True:
    idx = res.find(pat_722, pos)
    if idx == -1:
        break
    mnc = struct.unpack_from('<H', res, idx + 4)[0]
    ctx = res[idx:idx+180]
    # extract readable strings (utf16 and ascii)
    strs = re.findall(rb'(?:[\x20-\x7e]\x00){3,}', ctx)
    u_strs = [s.decode('utf-16le') for s in strs]
    a_strs = [s.decode('ascii') for s in re.findall(rb'[\x20-\x7e]{3,}', ctx)]
    print(f"  Offset {idx}: MCC=722 MNC={mnc:03d} | UTF16={u_strs} | ASCII={a_strs}")
    count_722 += 1
    pos = idx + 4
print(f"Total MCC 722 APN entries found: {count_722}")

# Also check Israel MCC 425 (0x01a9) just to compare!
pat_425 = b'\x05\x00\xa9\x01'
pos = 0
count_425 = 0
while True:
    idx = res.find(pat_425, pos)
    if idx == -1:
        break
    count_425 += 1
    pos = idx + 4
print(f"Total MCC 425 (Israel) APN entries found in V05: {count_425}")
