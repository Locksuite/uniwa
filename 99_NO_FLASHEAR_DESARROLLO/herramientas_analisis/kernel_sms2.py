import sys, os, re, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fwlib import *

k = Img('k5')   # base 0x80a05e00
d = k.d

def cstart(off):
    s = off
    while s > 0 and d[s - 1] != 0:
        s -= 1
    return s

print('=== occurrences of MN_NEW_SMS_IN_NV_MAX_NUM (full C strings) ===')
for m in re.finditer(rb'MN_NEW_SMS_IN_NV_MAX_NUM', d):
    st = cstart(m.start())
    e = d.find(b'\x00', m.start())
    print('  string @0x%08x : %r' % (k.base + st, d[st:e].decode('latin1')))
    sva = k.base + st
    refs = k.find_all(struct.pack('<I', sva))
    print('     literal-pool refs:', [hex(r) for r in refs])
    for r in refs:
        users = k.users_of_literal(r, back=0x800)
        print('     users of literal 0x%08x: %s' % (r, [hex(u) for u in users]))
        for us in users[:2]:
            fs = k.func_start(us, 0x1800)
            print('       --- user at 0x%08x, func start ~0x%08x ---' % (us, fs or 0))
            k.dis((fs or us - 0x80), (us - (fs or us - 0x80)) + 0x60)

# nearby 'user_set_nv_sms_max_num' strings
print('\n=== user_set_nv_sms_max_num mentions ===')
for m in re.finditer(rb'user_set_nv_sms_max_num|nv_sms_max_num|SMS_IN_NV|MAX_SMS_NUM|sms_max', d):
    st = cstart(m.start())
    e = d.find(b'\x00', m.start())
    print('  @0x%08x : %r' % (k.base + st, d[st:e].decode('latin1')[:160]))
