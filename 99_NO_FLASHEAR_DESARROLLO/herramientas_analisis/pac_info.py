import struct, sys, hashlib, os
try:
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
except Exception:
    pass

def sprd_crc16(data: bytes) -> int:
    t0 = [0] * 256
    for i in range(256):
        c = i
        for _ in range(8):
            c = ((c >> 1) ^ 0xA001) if (c & 1) else (c >> 1)
        t0[i] = c
    t2 = [0] * 65536
    for i in range(65536):
        c1 = (i >> 8) ^ t0[i & 0xFF]
        t2[i] = (c1 >> 8) ^ t0[c1 & 0xFF]
    mv = memoryview(data)
    n = len(mv)
    crc = 0
    for w in mv[: (n // 2) * 2].cast("H"):
        crc = t2[crc ^ w]
    if n & 1:
        crc = (crc >> 8) ^ t0[(crc ^ mv[-1]) & 0xFF]
    return crc

def u16s(b):
    s = b.decode('utf-16le', 'replace')
    return s.split('\x00')[0]

def parse(path, verbose=True):
    d = open(path, 'rb').read()
    out = {}
    h = d[:2124]
    out['version'] = u16s(h[0:48])
    out['size_hdr'] = struct.unpack_from('<I', h, 48)[0]
    out['prd_name'] = u16s(h[52:52+512])
    out['prd_ver'] = u16s(h[564:564+512])
    nfiles, off = struct.unpack_from('<II', h, 0x434)
    out['nfiles'] = nfiles; out['entry_off'] = off
    # rest of header
    mode, flash, nand_strat, nv_backup, nand_page = struct.unpack_from('<IIIII', h, 0x43c)
    out['hdr_misc'] = dict(mode=mode, flash_type=flash, nand_strategy=nand_strat, is_nv_backup=nv_backup, nand_page_type=nand_page)
    alias = u16s(h[0x450:0x450+200])
    out['alias'] = alias
    magic = struct.unpack_from('<I', h, 0x848-4)[0] if False else None
    wcrc1, wcrc2 = struct.unpack_from('<HH', h, 0x848)
    out['wcrc1_hdr'] = wcrc1; out['wcrc2_hdr'] = wcrc2
    out['wcrc1_calc'] = sprd_crc16(bytes(h[:2120]))
    out['wcrc2_calc'] = sprd_crc16(d[2124:])
    out['file_len'] = len(d)
    ents = []
    for i in range(nfiles):
        eo = off + i * 2580
        e = d[eo:eo+2580]
        esz = struct.unpack_from('<I', e, 0)[0]
        fid = u16s(e[4:516]); fname = u16s(e[516:1028]); fver = u16s(e[1028:1540])
        size, flag, chk, doff, omit, addrnum = struct.unpack_from('<IIIIII', e, 1540)
        addrs = struct.unpack_from('<5I', e, 1564)
        data = d[doff:doff+size] if size and doff else b''
        ents.append(dict(i=i, esz=esz, id=fid, name=fname, ver=fver, size=size, flag=flag, chk=chk, off=doff,
                         omit=omit, addrnum=addrnum, addrs=addrs, sha=hashlib.sha256(data).hexdigest()[:12] if data else '-', data=data))
    out['ents'] = ents
    return out

if __name__ == '__main__':
    for p in sys.argv[1:]:
        o = parse(p)
        print('=' * 100)
        print(p)
        print({k: v for k, v in o.items() if k != 'ents'})
        for e in o['ents']:
            print('[%2d] id=%-14s name=%-46s size=%9d off=%9d flag=%d chk=%d omit=%d addrnum=%d addrs=%s sha=%s ver=%r' % (
                e['i'], e['id'], e['name'], e['size'], e['off'], e['flag'], e['chk'], e['omit'], e['addrnum'],
                [hex(a) for a in e['addrs'][:e['addrnum']]] if e['addrnum'] else [], e['sha'], e['ver']))
