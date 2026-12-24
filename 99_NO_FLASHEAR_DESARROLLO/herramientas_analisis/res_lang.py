import sys, os, re, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fwlib
from fwlib import *

for key in ('r5', 'r9'):
    d = open(fwlib.PATHS[key], 'rb').read()
    print('=' * 80)
    print(key, len(d))
    # directory entries at 0x11c.. : 12 bytes each name[4] off size
    p = 0x11C
    ents = []
    while p + 12 <= 0x140:
        nm = d[p:p + 4]
        if not all(32 <= c < 127 for c in nm):
            break
        off, sz = struct.unpack_from('<II', d, p + 4)
        ents.append((nm.decode(), off, sz))
        p += 12
    print('directory:', [(n, hex(o), s) for n, o, s in ents])
    for n, o, s in ents:
        if n == 'lang':
            blob = d[o:o + s]
            print('lang blob (%d B):' % s)
            print(blob.hex(' ')[:1500])
            # try utf-16 and ascii decode
            for enc in ('ascii', 'utf-16le'):
                txt = blob.decode(enc, 'replace')
                toks = re.findall(r'[A-Za-z֐-׿؀-ۿ ]{2,}', txt)
                print('  %s tokens: %s' % (enc, toks[:40]))
        if n == 'cscs':
            blob = d[o:o + s]
            print('cscs blob first 96 B:', blob[:96].hex(' '))

# Count Hebrew / Arabic letters (UTF-16LE) inside resources and code, stock vs kosher
def count_script(buf, lo, hi):
    arr = struct.unpack_from('<%dH' % (len(buf) // 2), buf, 0) if len(buf) % 2 == 0 else struct.unpack_from('<%dH' % (len(buf) // 2), buf[:-1], 0)
    return sum(1 for c in arr if lo <= c <= hi)

import numpy as np
for key in ('r5', 'r9', 'u5', 'u9'):
    d = open(fwlib.PATHS[key], 'rb').read()
    for parity in (0, 1):
        a = np.frombuffer(d[parity:parity + ((len(d) - parity) // 2) * 2], dtype='<u2')
        heb = int(((a >= 0x05D0) & (a <= 0x05EA)).sum())
        arab = int(((a >= 0x0627) & (a <= 0x064A)).sum())
        print('%s parity%d: hebrew letters=%d arabic letters=%d' % (key, parity, heb, arab))
