import sys, os, struct, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fwlib import *

B2 = r'C:\V2000\99_NO_FLASHEAR_DESARROLLO\scratch'
NVS = {
    'pac_nvitem_stock': B2 + r'\fw_b28b\ums9117_240X320BAR_48MB_CAT1_rel_nvitem.bin',
    'pac_nvitem_V09':   B2 + r'\fw_kosher\ums9117_240X320BAR_48MB_CAT1_rel_nvitem.bin',
    'phone_nv_full':    r'C:\V2000\03_MI_BACKUP_CELULAR\nv_full_COM11.bin',
    'phone_nv_imei_cali': r'C:\V2000\03_MI_BACKUP_CELULAR\nv_imei_cali_COM11.bin',
}


def parse_nv(d, align=1):
    """container: [4B head][ {u16 id, u16 len, data[len], pad to align} ... ]"""
    items = []
    p = 4
    while p + 4 <= len(d):
        iid, ln = struct.unpack_from('<HH', d, p)
        if iid == 0xFFFF and ln == 0xFFFF:
            break
        if p + 4 + ln > len(d):
            return items, p, 'overrun'
        items.append((iid, ln, p + 4))
        p += 4 + ln
        if align > 1:
            p = (p + align - 1) & ~(align - 1)
    return items, p, 'ok'


for name, path in NVS.items():
    d = open(path, 'rb').read()
    print('=' * 90)
    print(name, len(d), 'head4 =', d[:4].hex())
    for al in (1, 4):
        items, endp, st = parse_nv(d, al)
        print('  align=%d -> %d items, stopped at 0x%x (%s) of 0x%x' % (al, len(items), endp, st, len(d)))
    items, endp, st = parse_nv(d, 4)
    ids = [i for i, _, _ in items]
    print('  id range: 0x%x .. 0x%x; sorted? %s; dup ids: %d' % (min(ids), max(ids), ids == sorted(ids), len(ids) - len(set(ids))))
    c = collections.Counter(ln for _, ln, _ in items)
    print('  most common lengths:', c.most_common(6))
    sms = [(i, ln) for i, ln, _ in items if 0xC380 <= i < 0xC380 + 1600]
    print('  items with id in SMS range 0xC380..+1600:', len(sms), sms[:3], '...', sms[-2:] if sms else '')
    big = sorted(items, key=lambda t: -t[1])[:6]
    print('  largest items:', [('0x%x' % i, ln) for i, ln, _ in big])
    # what is after the last item (tail)
    tail = d[endp:endp + 32]
    print('  tail after parse:', tail.hex())
