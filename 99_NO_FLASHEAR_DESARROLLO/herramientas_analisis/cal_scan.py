import sys, os, re, struct, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fwlib
from fwlib import *

u = Img('u5')
d = u.d

# source-file names (the .c names compiled in) related to calendar / date / idle / sms / phonebook
files = collections.OrderedDict()
for m in re.finditer(rb'[A-Za-z0-9_]{3,40}\.c\x00', d):
    nm = m.group(0)[:-1].decode()
    files.setdefault(nm, u.base + m.start())
keys = ('calend', 'sched', 'lunar', 'idle', 'date', 'time', 'alarm', 'sms', 'pb', 'phonebook', 'msg', 'holiday', 'clock', 'worldtime', 'mainmenu', 'menu', 'font', 'lang', 'setting', 'set_', 'gui_', 'guilist', 'guitext', 'guiedit', 'guilabel', 'bidi', 'rtl', 'arabic', 'hebrew')
print('=== source files compiled into the user image (filtered) ===')
shown = 0
for nm, va in files.items():
    low = nm.lower()
    if any(k in low for k in keys):
        print('  0x%08x %s' % (va, nm))
        shown += 1
print('total .c names:', len(files), 'shown:', shown)

print('\n=== strings mentioning calendar/lunar/hijri/hebrew/jewish/holiday/festival ===')
seen = set()
for m in re.finditer(rb'[\x20-\x7e]{5,120}', d):
    s = m.group(0)
    sl = s.lower()
    if any(k in sl for k in (b'lunar', b'hijri', b'islamic', b'hebrew', b'jewish', b'holiday', b'festival', b'calendar', b'solar term', b'zodiac')):
        if s not in seen:
            seen.add(s)
            print('  0x%08x %s' % (u.base + m.start(), s.decode()[:110]))
    if len(seen) > 45:
        break
