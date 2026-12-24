import struct, os

def test_repack():
    orig_pac = 'CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac'
    with open(orig_pac, 'rb') as f:
        orig_data = f.read()

    # Read header
    hdr = orig_data[:2124]
    n_files, dw_offset = struct.unpack_from('<II', hdr, 52+1024)
    print(f"Header: n_files={n_files}, dw_offset={dw_offset}")

    entries = []
    for i in range(n_files):
        entry_offset = dw_offset + i * 2580
        entry = bytearray(orig_data[entry_offset:entry_offset+2580])
        file_id = entry[4:4+512].decode('utf-16le').strip('\x00')
        file_name = entry[516:516+512].decode('utf-16le').strip('\x00')
        size = struct.unpack_from('<I', entry, 1540)[0]
        offset = struct.unpack_from('<I', entry, 1552)[0]
        entries.append({
            'index': i,
            'entry': entry,
            'file_id': file_id,
            'file_name': file_name,
            'size': size,
            'offset': offset
        })
        if size > 0:
            print(f"[{i:2d}] {file_id:<15} {file_name:<30} size={size:<10} offset={offset}")

test_repack()
