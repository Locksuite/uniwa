import os, re

def inspect_mmi_res():
    with open('scratch/fw_b28b/mmi_res_240X320.bin', 'rb') as f:
        r_b28 = f.read()
    with open('scratch/fw_kosher/mmi_res_240X320.bin', 'rb') as f:
        r_kosh = f.read()

    # Search for apps / menu items / features
    # Check games (Snake, Sokoban, Tetris, etc.), Browser (Opera, Mocor browser), Multimedia (FM radio, Camera, Video player, Audio player, Recorder), Kosher apps (Siddur, Tehillim, Zmanim, Chatzot, Luach)
    features = [
        'Browser', 'Opera', 'Internet', 'WAP', 'Facebook', 'WhatsApp', 'Twitter',
        'Camera', 'Video', 'Audio', 'Recorder', 'FM', 'Radio', 'Game', 'Snake',
        'Siddur', 'Tehillim', 'Zmanim', 'Tachanun', 'Torah', 'Luach', 'Chatzot',
        'Bluetooth', 'WLAN', 'WiFi', 'Calculator', 'Calendar', 'Alarm', 'Torch'
    ]
    print("=== Feature keyword search in MMI Resources ===")
    for feat in features:
        c1 = r_b28.count(feat.encode('utf-16le')) + r_b28.count(feat.encode('ascii'))
        c2 = r_kosh.count(feat.encode('utf-16le')) + r_kosh.count(feat.encode('ascii'))
        print(f"{feat:<15}: Original V05 = {c1:<4} | Kosher V09 = {c2:<4}")

inspect_mmi_res()
