import sys, os, re, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fwlib
from fwlib import *

d = open(fwlib.PATHS['r5'], 'rb').read()
print('mmi_res stock size', len(d))
print('first 0x40:', d[:0x40].hex())
w = struct.unpack_from('<24I', d, 0)
print('first 24 words:', [hex(x) for x in w])

# Hypothesis: header = magic, count, then table of (name[N], offset, size) records.
# dump region around 'logo' @0x11c
print('\nregion 0x80..0x1c0:')
for o in range(0x80, 0x1c0, 16):
    print('  0x%04x: %s   %s' % (o, d[o:o + 16].hex(' '), ''.join(chr(c) if 32 <= c < 127 else '.' for c in d[o:o + 16])))

# find ascii names at the start (first 0x2000 bytes)
names = [(m.start(), m.group(0).decode()) for m in re.finditer(rb'[A-Za-z_][A-Za-z0-9_\.]{2,}', d[:0x4000])]
print('\nASCII tokens in first 16KB:', names[:60])
