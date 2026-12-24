import struct, hashlib, os

def inspect_dhtb(path):
    with open(path, 'rb') as f:
        data = f.read()
    magic = data[:4]
    if magic != b'DHTB':
        print(f"{os.path.basename(path)}: No DHTB header (magic={magic.hex()})")
        return
    ver = struct.unpack_from('<I', data, 4)[0]
    sha256_hdr = data[8:40]
    img_size = struct.unpack_from('<I', data, 48)[0]
    payload = data[512:512+img_size]
    calc_sha256 = hashlib.sha256(payload).digest()
    has_sig = any(b != 0 for b in data[512+img_size:])
    extra_len = len(data) - (512 + img_size)
    print(f"{os.path.basename(path)}: DHTB v{ver} | payload={img_size} | extra={extra_len} (nonzero={has_sig})")
    print(f"  HDR SHA256:  {sha256_hdr.hex()}")
    print(f"  CALC SHA256: {calc_sha256.hex()} | Match={sha256_hdr == calc_sha256}")

print("=== V05 (Original) DHTB check ===")
for f in ['fdl1.bin', 'fdl2.bin', 'boot0.bin', 'boot1.bin', 'EXEC_USER_IMAGE.bin', 'EXEC_KERNEL_IMAGE.bin', 'mmi_res_240X320.bin']:
    inspect_dhtb(f'scratch/fw_b28b/{f}')

print("\n=== V09 (Kosher) DHTB check ===")
for f in ['fdl1.bin', 'fdl2.bin', 'boot0.bin', 'boot1.bin', 'EXEC_USER_IMAGE.bin', 'EXEC_KERNEL_IMAGE.bin', 'mmi_res_240X320.bin']:
    inspect_dhtb(f'scratch/fw_kosher/{f}')
