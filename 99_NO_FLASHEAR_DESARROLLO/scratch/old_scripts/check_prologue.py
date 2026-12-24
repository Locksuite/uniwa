with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

sub = data[6102300:6102550]
idx = sub.find(b'\x70\xb5')
print("Offset in sub:", idx)
full_offset = 6102300 + idx
print(f"Full offset of MMIBROWSER_Init prologue: {full_offset} (0x{full_offset:x})")
print("Bytes at full_offset:", data[full_offset:full_offset+16].hex())
