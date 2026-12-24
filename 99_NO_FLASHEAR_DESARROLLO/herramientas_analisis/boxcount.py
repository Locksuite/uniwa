import sys, os, re, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fwlib import *

u = Img('u5')

def tbb_cases(tbb_va, ncases, label):
    pc = tbb_va + 4
    print('--- %s: tbb @0x%08x, table @0x%08x ---' % (label, tbb_va, pc))
    tab = [u.u8(pc + i) for i in range(ncases)]
    print('   raw table bytes:', tab)
    tgts = [pc + 2 * b for b in tab]
    for i, t in enumerate(tgts):
        print('  case %d -> 0x%08x' % (i, t))
        u.dis(t, 0x14)
    return tgts

print('SMS_GetBoxCount (0x88b3cdc0) prologue:')
u.dis(0x88b3cdc0, 0x30)
tbb_cases(0x88b3cde6, 7, 'GetBoxCount')
print('\ncommon tail 0x88b3ce26..0x88b3ce50:')
u.dis(0x88b3ce26, 0x40)

print('\n\nGetOrderByBox tbb @0x88b3be38 (6 cases):')
tbb_cases(0x88b3be38, 6, 'GetOrderByBox')
