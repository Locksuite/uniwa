with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    data = f.read()

sub = data[3597400:3597650]
print("Around mmigame_wintab.c:")
# let's find PUSH {..., LR} in this region
for i in range(0, len(sub)-4, 2):
    b0, b1 = sub[i], sub[i+1]
    if (b1 & 0xF6) == 0xB4: # PUSH
        print(f"PUSH at relative {i} (abs {3597400+i}): {sub[i:i+4].hex()}")
