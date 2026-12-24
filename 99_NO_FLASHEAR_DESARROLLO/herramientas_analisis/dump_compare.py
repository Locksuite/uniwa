import sys, os, hashlib
try:
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
except Exception:
    pass

B = r'C:\V2000\99_NO_FLASHEAR_DESARROLLO'
BK = r'C:\V2000\03_MI_BACKUP_CELULAR'
cands = {
    'userimg': {
        'STOCK_V05': B + r'\scratch\fw_b28b\EXEC_USER_IMAGE.bin',
        'MY_V1':     B + r'\v2000_kosher_build\out_fw\EXEC_USER_IMAGE.bin',
        'KOSHER_V09': B + r'\scratch\fw_kosher\EXEC_USER_IMAGE.bin',
    },
    'kernel': {
        'STOCK_V05': B + r'\scratch\fw_b28b\EXEC_KERNEL_IMAGE.bin',
        'MY_V1':     B + r'\v2000_kosher_build\out_fw\EXEC_KERNEL_IMAGE.bin',
        'KOSHER_V09': B + r'\scratch\fw_kosher\EXEC_KERNEL_IMAGE.bin',
    },
    'mmires': {
        'STOCK_V05': B + r'\scratch\fw_b28b\mmi_res_240X320.bin',
        'MY_V1':     B + r'\v2000_kosher_build\out_fw\mmi_res_240X320.bin',
        'KOSHER_V09': B + r'\scratch\fw_kosher\mmi_res_240X320.bin',
    },
}
dumpfiles = {'userimg': BK + r'\userimg_COM11.bin', 'kernel': BK + r'\kernel_COM11.bin', 'mmires': BK + r'\mmires_COM11.bin'}

for part, dpath in dumpfiles.items():
    dump = open(dpath, 'rb').read()
    print('=' * 90)
    print('%s dump: %d bytes, sha256=%s' % (part, len(dump), hashlib.sha256(dump).hexdigest()[:16]))
    for name, p in cands[part].items():
        img = open(p, 'rb').read()
        n = min(len(img), len(dump))
        # count mismatching bytes in the overlap
        a = img[:n]; b = dump[:n]
        if a == b:
            print('  vs %-11s (%9d B): IDENTICAL prefix (dump has %d trailing bytes)' % (name, len(img), len(dump) - len(img)))
            tail = dump[len(img):]
            if tail:
                print('     tail: unique byte values = %s, first 16 = %s' % (sorted(set(tail))[:6], tail[:16].hex()))
            continue
        first = next(i for i in range(n) if a[i] != b[i])
        # approximate mismatch count by chunks
        mism = sum(1 for i in range(0, n, 4096) if a[i:i+4096] != b[i:i+4096])
        print('  vs %-11s (%9d B): DIFFERENT, first mismatch @0x%x, mismatching 4K-chunks=%d of %d' % (
            name, len(img), first, mism, (n + 4095) // 4096))
    # tail stats of dump
    tailpad = 0
    for i in range(len(dump) - 1, -1, -1):
        if dump[i] in (0xFF,):
            tailpad += 1
        else:
            break
    print('  dump trailing 0xFF run = %d bytes -> payload ends around 0x%x' % (tailpad, len(dump) - tailpad))
    tailpad0 = 0
    for i in range(len(dump) - 1, -1, -1):
        if dump[i] == 0:
            tailpad0 += 1
        else:
            break
    print('  dump trailing 0x00 run = %d bytes' % tailpad0)
