import sys, os, re, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fwlib import *

u = Img('u5')
NAMES = {
    0x8809e1fc: 'SCI_ALLOCA', 0x8809e444: 'SCI_FREE', 0x8809e484: 'SCI_MEMCPY', 0x8809e434: 'SCI_TRACE_LOW',
    0x885fa242: 'MMK_CloseWin', 0x88b2745c: 'MMK_CreateWin', 0x88b280e6: 'MMK_IsOpenWin?',
    0x88b3cdc0: 'SMS_GetBoxCount', 0x88b3be1a: 'SMS_GetOrderByBox',
    0x88390930: 'SMS_OpenShowMsg', 0x883909ac: 'MMISMS_OpenShowChatSmsWin', 0x8836f6d2: 'SMS_EnterClassic',
}

print('=== MMISMS_OpenShowChatSmsWin @ 0x883909ac ===')
u.dis(0x883909ac, 0x120, NAMES)

print('\n=== callers of 0x883909ac ===')
for site, kind in u.callers(0x883909ac):
    fs = u.func_start(site)
    print('  %s @0x%08x (func ~0x%08x)' % (kind, site, fs or 0))
    u.dis(site - 0x50, 0x80, NAMES)
    if fs:
        print('  -- function containing it: callers=%d' % len(u.callers(fs)))
        for s2, k2 in u.callers(fs)[:6]:
            print('     <- %s @0x%08x (func ~0x%08x)' % (k2, s2, u.func_start(s2) or 0))
