import os, hashlib

files = [
    "fdl1.bin", "fdl2.bin", "ums9117_240X320BAR_48MB_CAT1_rel_nvitem.bin",
    "boot0.bin", "boot1.bin", "EXEC_USER_IMAGE.bin", "mmi_res_240X320.bin",
    "NEMOL_CAT1_EVS_DM_DSP.bin", "T117_CAT1_LTEA_DSP.bin", "EXEC_KERNEL_IMAGE.bin",
    "PM_nemol_cm4.bin", "PM_nemol_cm4_AB.bin", "ums9117_240X320BAR_48MB_CAT1_rel_deltanv.bin",
    "UMS9117.xml"
]

header = f"{'File':<45} | {'V05 (Original)':<20} | {'V09 (Kosher)':<20} | {'Status':<10}"
print(header)
print("-" * len(header))

for f in files:
    p1 = os.path.join("scratch/fw_b28b", f)
    p2 = os.path.join("scratch/fw_kosher", f)
    s1 = os.path.getsize(p1) if os.path.exists(p1) else -1
    s2 = os.path.getsize(p2) if os.path.exists(p2) else -1
    h1 = hashlib.md5(open(p1, "rb").read()).hexdigest() if s1 != -1 else ""
    h2 = hashlib.md5(open(p2, "rb").read()).hexdigest() if s2 != -1 else ""
    ident = "IDENTICAL" if h1 == h2 else "DIFFERENT"
    print(f"{f:<45} | {s1:>10} ({h1[:6]}) | {s2:>10} ({h2[:6]}) | {ident:<10}")
