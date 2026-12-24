import sys, os, re, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fwlib import *

u = Img('u5')
NAMES = {0x8809e1fc: 'SCI_ALLOCA', 0x8809e444: 'SCI_FREE', 0x8809e484: 'SCI_MEMCPY', 0x8809e434: 'SCI_TRACE',
         0x885fac34: 'MMINV_READ', 0x885fad18: 'MMINV_WRITE', 0x8809e45c: 'SCI_MEMSET', 0x8809e1b4: 'EFS_NvitemRead?', 0x8809de04: 'EFS_NvitemWrite?'}

print('=== mmisms_nv.c region (stock) 0x88aae34a .. 0x88aae4b0 ===')
u.dis(0x88aae34a, 0x170, NAMES)

print('\n=== callers of the stock MMISMS entry (EnterSMSMainMenuWin 0x88b72ce6) ===')
cs = u.callers(0x88b72ce6)
print('  BL/B.W callers:', [(hex(s), k) for s, k in cs])
for ref in u.find_all(struct.pack('<I', 0x88b72ce7)):
    print('  function-pointer ref at 0x%08x' % ref)

print('\n=== MainMenu[5] hook site 0x883e53a0.. (stock bytes) ===')
u.dis(0x883e5390, 0x40, NAMES)

print('\n=== other callers of entry points that open the SMS inbox/new-message popup ===')
for nm, va in (('MMISMS_EnterMessageBoxWin?', 0x8838b124), ('EnterSmsCorrespondingMenu', 0x88b72e1c)):
    print('  %s @0x%08x callers: %s' % (nm, va, [hex(s) for s, k in u.callers(va)][:12]))
