with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    hdr = f.read(64)
    print("UserImg hex header:", hdr.hex())
    print("UserImg repr header:", hdr)
