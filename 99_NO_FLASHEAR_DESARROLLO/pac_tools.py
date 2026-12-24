import struct, os, hashlib

def repack_pac(src_pac_path, out_pac_path, replaced_files={}):
    print(f"Reading base PAC: {src_pac_path}")
    with open(src_pac_path, 'rb') as f:
        src_data = f.read()

    hdr = bytearray(src_data[:2124])
    n_files, dw_offset = struct.unpack_from('<II', hdr, 52+1024)
    print(f"Original files count: {n_files}, offset: {dw_offset}")

    # Read all file entries
    file_entries = []
    for i in range(n_files):
        entry_offset = dw_offset + i * 2580
        entry = bytearray(src_data[entry_offset:entry_offset+2580])
        file_id = entry[4:4+512].decode('utf-16le').strip('\x00')
        file_name = entry[516:516+512].decode('utf-16le').strip('\x00')
        size = struct.unpack_from('<I', entry, 1540)[0]
        offset = struct.unpack_from('<I', entry, 1552)[0]
        
        # Check if file has data
        file_bytes = b''
        if size > 0 and offset > 0:
            file_bytes = src_data[offset:offset+size]

        file_entries.append({
            'index': i,
            'entry': entry,
            'file_id': file_id,
            'file_name': file_name,
            'orig_size': size,
            'orig_offset': offset,
            'data': file_bytes
        })

    # Apply replacements
    for fe in file_entries:
        fname = fe['file_name']
        fid = fe['file_id']
        key = fname if fname in replaced_files else (fid if fid in replaced_files else None)
        if key:
            print(f"Replacing [{fe['index']}] {fid} ({fname}) with data from {replaced_files[key]}...")
            with open(replaced_files[key], 'rb') as rep_f:
                new_data = rep_f.read()
            fe['data'] = new_data
            fe['new_size'] = len(new_data)
        else:
            fe['new_size'] = len(fe['data'])

    # Reconstruct PAC:
    # Header + 27 entries (2124 + 27 * 2580 = 71784 bytes)
    current_data_offset = dw_offset + n_files * 2580
    new_entries_block = bytearray()

    for fe in file_entries:
        entry = fe['entry']
        if fe['new_size'] > 0:
            struct.pack_into('<I', entry, 1540, fe['new_size'])
            struct.pack_into('<I', entry, 1552, current_data_offset)
            current_data_offset += fe['new_size']
        else:
            struct.pack_into('<I', entry, 1540, 0)
            struct.pack_into('<I', entry, 1552, 0)
        new_entries_block.extend(entry)

    total_pac_size = current_data_offset
    struct.pack_into('<I', hdr, 48, total_pac_size)
    print(f"Total new PAC size: {total_pac_size} bytes")

    # Write output PAC
    print(f"Writing {out_pac_path}...")
    with open(out_pac_path, 'wb') as out_f:
        out_f.write(hdr)
        out_f.write(new_entries_block)
        for fe in file_entries:
            if fe['new_size'] > 0:
                out_f.write(fe['data'])

    actual_size = os.path.getsize(out_pac_path)
    print(f"Done! Actual output size: {actual_size} bytes. Size match: {actual_size == total_pac_size}")

if __name__ == '__main__':
    repack_pac(
        'CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac',
        'test_repack.pac'
    )
    # verify md5
    h_orig = hashlib.md5(open('CT16S_LS01_240X320_B28B_V2000_IPS_V05_10222025.pac', 'rb').read()).hexdigest()
    h_new = hashlib.md5(open('test_repack.pac', 'rb').read()).hexdigest()
    print(f"MD5 original: {h_orig}")
    print(f"MD5 repacked: {h_new}")
    print(f"100% Identical bit-for-bit: {h_orig == h_new}")
    os.remove('test_repack.pac')
