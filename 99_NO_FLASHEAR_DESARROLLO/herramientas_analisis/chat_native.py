import sys, os, re, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from fwlib import *

u = Img('u5')
d = u.d

# 1) all debug strings that mention chat
print('=== strings mentioning chat in STOCK V05 user image ===')
seen = set()
chat_strs = []
for m in re.finditer(rb'[\x20-\x7e]{6,160}', d):
    s = m.group(0)
    if b'chat' in s.lower() or b'CHAT' in s:
        va = u.base + m.start()
        if (va) in seen:
            continue
        seen.add(va)
        chat_strs.append((va, s.decode()))
for va, s in chat_strs:
    print('  0x%08x  %s' % (va, s))
print('count', len(chat_strs))

# 2) functions that reference those strings (via literal-pool words or adr)
print('\n=== referencing sites for chat strings ===')
funcs = {}
for va, s in chat_strs:
    pat = struct.pack('<I', va)
    for ref in u.find_all(pat):
        users = u.users_of_literal(ref)
        for us in users:
            fs = u.func_start(us)
            funcs.setdefault(fs, []).append((us, s[:70]))
    # adr users: scan a window before string
    for back in range(0, 0x400, 2):
        site = (va - back) & ~1
        h = u.u16(site) if u.inside(site) else 0
        if (h & 0xF800) == 0xA000:
            tgt = ((site + 4) & ~3) + (h & 0xFF) * 4
            if tgt == (va & ~3) or tgt == va:
                fs = u.func_start(site)
                funcs.setdefault(fs, []).append((site, s[:70]))
for fs in sorted(k for k in funcs if k):
    print('  func ~0x%08x  callers=%d' % (fs, len(u.callers(fs))))
    for site, s in funcs[fs][:3]:
        print('      @0x%08x  "%s"' % (site, s))
