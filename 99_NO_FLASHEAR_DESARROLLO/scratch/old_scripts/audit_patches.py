import struct

# 1. Check what LTE bands are actually calibrated in nvitem.bin!
# In Unisoc UMS9117, LTE band calibration items or LTE band list are in NV.
# Let's check NV items 0x09c4..0x0a50 and also check NV 0x195 and 0x002c.
# Wait: earlier we saw NV1 first 4 bytes = 84849b72, NV2 first 4 bytes = 80a6d037.
# Those are timestamps (or checksums) in Unisoc nvitem.bin! Let's check!
with open('scratch/fw_b28b/ums9117_240X320BAR_48MB_CAT1_rel_nvitem.bin', 'rb') as f:
    nv = f.read()

pos = 4
items = {}
while pos + 4 <= len(nv):
    iid, ilen = struct.unpack_from('<HH', nv, pos)
    pos += 4
    items[iid] = nv[pos:pos+ilen]
    pos += ilen + ((4 - (ilen % 4)) % 4)

# Check if bytes 0..4 is a CRC32 or timestamp
import zlib
crc = zlib.crc32(nv[4:]) & 0xffffffff
print(f"NV1 header: 0x{struct.unpack_from('<I', nv, 0)[0]:08x}, CRC32(nv[4:]): 0x{crc:08x}")
# Check if it's a Unix timestamp: 0x729b8484 -> big endian or little endian?
# LE: 0x729b8484 = 1922794628 (year 2030?) No, wait: 0x37d0a680 = 936420992. Not unix timestamp.
# Probably Spreadtrum NV checksum (sum of uint16 or custom hash)!

# 2. Check the two binary patches in build_kosher_firmware.py!
with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u = f.read()

print("\n=== Checking Patch A (offset 6102336) ===")
print("Bytes before (6102320..6102336):", u[6102320:6102336].hex())
print("Bytes AT     (6102336..6102360):", u[6102336:6102360].hex())
# Note: 6102336 starts with 70 b5 58 f1 61 f4
# 70 b5 = PUSH {r4, r5, r6, lr} (2 bytes)
# 58 f1 61 f4 = BL ... (4 bytes)
# If you overwrite 4 bytes (70 b5 58 f1) with 00 20 70 47 (MOVS R0, #0; BX LR),
# that actually IS valid because execution returns at BX LR and never reaches the leftover 2 bytes (61 f4)!
# HOWEVER: Is 6102336 actually MMIBROWSER_Init?!
# Let's check what literal pool / string it loads!
# 1e 4c = LDR R4, [PC, #120] -> (6102342 & ~3) + 4 + 120 = 6102464
# 1e 49 = LDR R1, [PC, #120] -> (6102348 & ~3) + 4 + 120 = 6102472
# Wait! Let's check what is at 6102464..6102560!
print("Literal pool (6102460..6102560):", repr(u[6102460:6102560]))

print("\n=== Checking Patch B (offset 3597608) ===")
print("Bytes before (3597592..3597608):", u[3597592:3597608].hex())
print("Bytes AT     (3597608..3597640):", u[3597608:3597640].hex())
print("Text before  (3597540..3597608):", repr(u[3597540:3597608]))
# LOOK AT 3597608:
# Before 3597608 is: mmigame_wintab.c\0\0\0\0mainmenu_style <= MMIMAINMENU_TYPE_MAX\0\0\xe8\xdb\x40\x88
# That's the literal pool of the PREVIOUS function (which was in mmigame_wintab.c)!
# So the function STARTING at 3597608 is the NEXT function in the binary (probably a completely different file, e.g. UTF-8 decoder)!
# Look at 3597608: f0 b5 00 25 29 b1 20 b1 4f f6 fd 77 4f f6 1f 76
# 4f f6 fd 77 = MOVW R7, #0xFFFD (Unicode replacement char U+FFFD!!)
# 4f f6 1f 76 = MOVW R6, #0xFEFF or #0xF61F!!
# OMG!! 3597608 IS A UNICODE/UTF-8 CONVERSION FUNCTION, NOT MMIGAME_WINTAB!!
