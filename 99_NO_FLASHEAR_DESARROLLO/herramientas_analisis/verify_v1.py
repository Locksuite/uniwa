import sys, os, re, struct, hashlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fwlib
from fwlib import *
import pac_info

# ---------- A. DHTB header: is there a hash of the payload? ----------
print('=== A. DHTB header analysis ===')
for key in ('u5', 'u1', 'u9', 'k5', 'k9'):
    d = open(fwlib.PATHS[key], 'rb').read()
    magic, ver = struct.unpack_from('<II', d, 0)
    psize = struct.unpack_from('<I', d, 0x30)[0]
    payload = d[0x200:0x200 + psize]
    sha = hashlib.sha256(payload).digest()
    sha_all = hashlib.sha256(d[0x200:]).digest()
    sha_hdr = d[8:0x28]
    found = None
    for name, h in (('sha256(payload=0x200..+size)', sha), ('sha256(file[0x200:])', sha_all)):
        i = d[:0x200].find(h)
        if i >= 0:
            found = (name, i)
    nz = [(o, d[o:o + 4].hex()) for o in range(0, 0x200, 4) if d[o:o + 4] != b'\0\0\0\0']
    print('%s: magic=%08x ver=%d payload_size_field=0x%x (file 0x%x => hdr+payload=%s) hash_in_header=%s' % (
        key, magic, ver, psize, len(d), 'OK' if 0x200 + psize == len(d) else 'MISMATCH (%d vs %d)' % (0x200 + psize, len(d)), found))
    print('    non-zero header words:', nz[:12])

# ---------- B. V1 vs stock: list changed regions in user image and mmi_res ----------
def diff_regions(a, b, gap=64):
    n = min(len(a), len(b))
    regs = []
    i = 0
    # fast path: compare in 4KB chunks, then refine
    for off in range(0, n, 4096):
        if a[off:off + 4096] != b[off:off + 4096]:
            end = min(off + 4096, n)
            j = off
            while j < end:
                if a[j] != b[j]:
                    k = j
                    last = j
                    while k < end and (k - last) <= gap:
                        if a[k] != b[k]:
                            last = k
                        k += 1
                    regs.append((j, last + 1))
                    j = last + 1
                else:
                    j += 1
    # merge adjacent
    merged = []
    for s, e in regs:
        if merged and s - merged[-1][1] <= gap:
            merged[-1] = (merged[-1][0], e)
        else:
            merged.append((s, e))
    return merged

for tag, ka, kb in (('USER IMAGE', 'u5', 'u1'), ('MMI RES', 'r5', 'r1')):
    a = open(fwlib.PATHS[ka], 'rb').read()
    b = open(fwlib.PATHS[kb], 'rb').read()
    regs = diff_regions(a, b)
    base = U_BASE if tag == 'USER IMAGE' else 0
    print('\n=== B. %s: stock %d B -> V1 %d B; %d changed regions in overlap; appended %d B ===' % (tag, len(a), len(b), len(regs), len(b) - len(a)))
    tot = sum(e - s for s, e in regs)
    print('   changed bytes in overlap: %d' % tot)
    for s, e in regs[:60]:
        print('   0x%08x..0x%08x (%d B)  VA=0x%08x' % (s, e, e - s, base + s))

# ---------- C. PAC V1 payloads == out_fw files? ----------
print('\n=== C. V1 PAC payloads vs out_fw folder ===')
o = pac_info.parse(B.replace('99_NO_FLASHEAR_DESARROLLO', '') + r'01_FLASHEAR_AQUI\CT16S_V2000_B28B_KOSHER_AR_V1.pac')
for e in o['ents']:
    if e['name'] and e['size']:
        p = os.path.join(B, 'v2000_kosher_build', 'out_fw', e['name'])
        if os.path.exists(p):
            same = open(p, 'rb').read() == e['data']
            print('   %-48s %s' % (e['name'], 'identical to out_fw' if same else 'DIFFERENT'))
        else:
            print('   %-48s (not in out_fw)' % e['name'])
