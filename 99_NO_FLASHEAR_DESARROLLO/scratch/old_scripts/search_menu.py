import re

with open('scratch/fw_b28b/EXEC_USER_IMAGE.bin', 'rb') as f:
    u_data = f.read()

# Search for main menu items
# Look for identifiers starting with MAINMENU or MENU
matches = set(re.findall(rb'MAINMENU_[A-Z0-9_]+', u_data))
print("MAINMENU identifiers:", len(matches))
for m in sorted(matches)[:30]:
    print(" ", m.decode())

# Look for MENU_ID or similar
menu_ids = set(re.findall(rb'MENU_ID_[A-Z0-9_]+', u_data))
print("\nMENU_ID identifiers:", len(menu_ids))
for m in sorted(menu_ids)[:30]:
    print(" ", m.decode())
