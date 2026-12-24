with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

# Let's find references to the string '[BRW]MMIBROWSER_Init:begin'
str_idx = data.find(b'[BRW]MMIBROWSER_Init:begin')
print(f"String at {str_idx}")

# In ARM Thumb, literal pool references the string address.
# Let's search for references to str_idx or similar offsets
# The image has 512 bytes DHTB header.
# Virtual address base for UserImg:
# Let's search for literal pool loading around str_idx
# Often code is close before the string or in the text section!
# Let's inspect code before 6102553:
chunk = data[6102300:6102560]
print("Code before string:")
print(chunk.hex())
