"""Phase 4: Display Framebuffer (RGB565/UILAYER), Screen Recording Feasibility (MJPEG/JPEG/Audio/Timers/Threads), mmi_res_240X320.bin Reverse Engineering (Fonts/Hebrew/Images), Themes/DarkMode, and Stock Features Inventory.
Read-only analysis. Run: python -I 04_display_ui_media_audit.py > logs/04_display_ui_media.txt"""
import os, sys, struct, re, collections
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from fwlib import Img, U_BASE, K_BASE

u5 = Img('u5')
k5 = Img('k5')
r5 = Img('r5', 0)


def dump_section(title):
    print('\n' + '=' * 100)
    print(title)


def audit_display_lcd():
    dump_section('1) DISPLAY FRAMEBUFFER, LCD PRIMITIVES & UILAYER AUDIT')
    for pat in (
        rb'GUILCD_[A-Za-z0-9_]+',
        rb'UILAYER_[A-Za-z0-9_]+',
        rb'GUISTR_[A-Za-z0-9_]+',
        rb'GUIRES_[A-Za-z0-9_]+',
        rb'LCD_FillRect|LCD_Draw|LCD_Get|LCD_Invalidate|GUIBLOCK_[A-Za-z0-9_]+',
    ):
        hits = collections.OrderedDict()
        for m in re.finditer(pat, u5.d):
            s = m.group(0).decode('latin1')
            if s not in hits:
                hits[s] = u5.base + m.start()
        print(f'  Pattern {pat.decode()}: {len(hits)} unique')
        for s, va in list(hits.items())[:25]:
            print(f'    0x{va:08x}: {s}')

    # Trace GUILCD / UILAYER / LCD functions
    print('\n  --- Tracing GUILCD_GetMainLcdBuf / UILAYER / LCD_InvalidateRect ---')
    for key in (b'GUILCD', b'UILAYER', b'LCD_Invalidate', b'GUIBLOCK'):
        for m in re.finditer(rb'[A-Za-z0-9_]*' + key + rb'[A-Za-z0-9_]*', u5.d):
            sva = u5.base + m.start()
            # backtrack to null
            off = m.start()
            while off > 0 and u5.d[off-1] != 0:
                off -= 1
            zva = u5.base + off
            refs = u5.find_all(struct.pack('<I', zva))
            if refs:
                s = u5.cstr(zva, 80)
                if s and len(s) < 75:
                    for r in refs[:1]:
                        for u in u5.users_of_literal(r, 0x300)[:1]:
                            fs = u5.func_start(u)
                            if fs:
                                print(f'    0x{fs:08x} (callers={len(u5.callers(fs)):2d}) <- {s!r}')

    # Check kernel LCD driver strings (lcdc_drv_ums9117.c, lcd.c)
    print('\n  --- Kernel LCD driver (RGB565 / 240x320 / SPI) ---')
    for m in re.finditer(rb'[\x20-\x7e]{4,80}\x00', k5.d):
        s = m.group(0)[:-1].decode('latin1')
        if any(k in s.lower() for k in ('lcdc', 'lcd_', 'rgb565', '240', '320', 'spi_lcd', 'lcm_')):
            if any(k in s.lower() for k in ('lcd', 'rgb', 'spi', '240x320')):
                print(f'    K 0x{k5.base+m.start():08x}: {s}')


def audit_screen_recording_and_media():
    dump_section('2) SCREENSHOT / SCREEN RECORDER / MULTIMEDIA & RTOS TIMERS/THREADS')
    for topic, pat in [
        ('JPEG/MJPEG Encoder', rb'(?:JPEG|MJPG|JPG)_[A-Za-z0-9_]+|mjpg_enc|jpegenc_[a-z_]+|AVI_[A-Za-z0-9_]+'),
        ('Audio Record / Voice', rb'(?:MMIRECORD|MMISRVAUD|AMR|ADPCM|AUD_)[A-Za-z0-9_]+'),
        ('RTOS Timer / Thread / Tick', rb'SCI_CreateThread|SCI_CreateTimer|SCI_GetTickCount|MMK_CreateTimerCallback|MMK_StartTimer'),
    ]:
        hits = collections.OrderedDict()
        for img, tag in ((u5, 'U'), (k5, 'K')):
            for m in re.finditer(pat, img.d, re.I):
                s = m.group(0).decode('latin1')
                if (tag, s) not in hits:
                    hits[(tag, s)] = img.base + m.start()
        print(f'\n  --- {topic} ({len(hits)}) ---')
        for (tag, s), va in list(hits.items())[:40]:
            print(f'    [{tag}] 0x{va:08x}: {s}')

    # Locate User->Kernel veneers for SCI_GetTickCount, SCI_CreateThread, SCI_Sleep, MMK_CreateTimerCallback
    print('\n  --- Locating SCI / MMK Timer & Thread VAs ---')
    for s in (b'MMK_CreateTimer', b'SCI_CreateThread', b'SCI_GetTickCount', b'JPEG_Encode', b'MJPG_', b'MMIAPIDC_'):
        for m in re.finditer(re.escape(s), u5.d):
            off = m.start()
            while off > 0 and u5.d[off-1] != 0:
                off -= 1
            zva = u5.base + off
            refs = u5.find_all(struct.pack('<I', zva))
            if refs:
                full = u5.cstr(zva, 70)
                for r in refs[:1]:
                    for u in u5.users_of_literal(r, 0x300)[:1]:
                        fs = u5.func_start(u)
                        if fs:
                            print(f'    0x{fs:08x} <- {full!r}')


def audit_mmi_res_and_themes():
    dump_section('3) REVERSE ENGINEERING mmi_res_240X320.bin (sres0001, Fonts, Hebrew/Nikud, Images, Themes)')
    buf = r5.d
    print(f'  Total mmi_res size: {len(buf):,} B (0x{len(buf):x})')
    print(f'  Header magic: {buf[:8]!r}, hdr words[0..15]:', ' '.join(f'{struct.unpack_from("<I", buf, i*4)[0]:08x}' for i in range(16)))

    # Parse sres0001 directory entries: starts at 0x20 or 0x10?
    # Note in build_v2000_kosher_ar.py: `buf[0x11c:0x120] == b"logo"` followed by `<II` (offset, size) = 12B per entry!
    # Let's scan directory starting from 0x10 or 0x20 where 4-char ASCII tags appear!
    print('\n  --- sres0001 Directory Entries ---')
    pos = 0x10
    entries = []
    while pos + 12 <= 0x1000:
        tag = buf[pos:pos+4]
        off, sz = struct.unpack_from('<II', buf, pos + 4)
        if all(32 <= b < 127 for b in tag) and off < len(buf) and sz <= len(buf):
            entries.append((pos, tag.decode('ascii'), off, sz))
            pos += 12
        else:
            if entries:
                break
            pos += 4
    if not entries:
        # Scan 0x00..0x800 for `logo` and work backwards/forwards in 12B stride
        lidx = buf.find(b'logo', 0, 0x800)
        start = lidx
        while start >= 12 and all(32 <= b < 127 for b in buf[start-12:start-8]):
            start -= 12
        pos = start
        while pos + 12 <= 0x1000:
            tag = buf[pos:pos+4]
            if not all(32 <= b < 127 for b in tag):
                break
            off, sz = struct.unpack_from('<II', buf, pos + 4)
            entries.append((pos, tag.decode('ascii'), off, sz))
            pos += 12

    for dir_off, tag, off, sz in entries:
        head = buf[off:off+8]
        print(f'    @0x{dir_off:03x} tag={tag!r:<6s} off=0x{off:07x} size={sz:8,d}B (end=0x{off+sz:07x}) head={head!r}')

    # Count image tags (ABMP, ABMR, JPEG \xff\xd8\xff, PNG \x89PNG, BMP BM) in mmi_res
    abmp = len(re.findall(b'ABMP', buf))
    abmr = len(re.findall(b'ABMR', buf))
    tres = len(re.findall(b'tres0001', buf))
    pngs = len(re.findall(b'\x89PNG\r\n\x1a\n', buf))
    jpgs = len(re.findall(b'\xff\xd8\xff\xe0|\xff\xd8\xff\xe1|\xff\xd8\xff\xdb', buf))
    print(f'\n  Resource signatures: tres0001={tres}, ABMP={abmp}, ABMR={abmr}, PNG={pngs}, JPG={jpgs}')

    # Check fonts in mmi_res (look for font tables / spml_font / BDF / FNT / TTF / Unicode glyph ranges)
    print('\n  --- Font & Bidi Engine Audit (u5 & r5) ---')
    for m in re.finditer(rb'(?:SPML|GUIFONT|MMITHEME_Get|MMITHEME_Set)[A-Za-z0-9_]+', u5.d):
        s = m.group(0).decode('latin1')
        sva = u5.base + m.start()
        if any(k in s.lower() for k in ('bidi', 'font', 'color', 'theme', 'dark', 'bg', 'text', 'style')):
            print(f'    0x{sva:08x}: {s}')

    # Check Hebrew translation strings in r5 and font data
    # Find language table entry `lang` in entries
    for _, tag, off, sz in entries:
        if tag == 'lang':
            print(f'\n  --- Language Table (`lang` @0x{off:x}, {sz}B) ---')
            # Dump strings in lang section
            chunk = buf[off:off+min(sz, 1024)]
            for m in re.finditer(rb'[A-Za-z0-9_ ]{3,32}', chunk):
                print(f'    +0x{m.start():03x}: {m.group(0).decode()}')


def audit_stock_features_vs_android():
    dump_section('4) STOCK FEATURES & HIDDEN CAPABILITIES INVENTORY')
    checks = [
        ('Call Recording (AUTO_RECORD / CC Record)', rb'AUTO_RECORD|MMICC_.*RECORD|record.*call|call.*record'),
        ('Call Blacklist / Firewall', rb'blacklist|black_list|white_list|call_bar|reject_unknown|MMISET_CALL.*BLACK|MMICC_.*BLACK'),
        ('Torch / Flashlight', rb'torch|flashlight|flash_light|MMI.*TORCH|LED_FLASH'),
        ('FM Radio', rb'MMIFM_|fm_radio|MMIAPIFM'),
        ('E-Book Reader', rb'MMIEBOOK_|MMIAPIEBOOK'),
        ('Unit Conversion', rb'MMIUNITCONVERSION|unitconversion'),
        ('Calculator', rb'MMICALC_|MMIAPICALC'),
        ('Stopwatch / Timer / Countdown', rb'stopwatch|count_?down|MMI.*STOPWATCH|MMI.*COUNTDOWN'),
        ('World Clock', rb'worldclock|world_clock|MMIWT|MMIAPIWT'),
        ('Notes / Memo', rb'memo|notepad|MMINOTE|MMIMEMO'),
        ('T9 / Predictive Input (cstar)', rb'mmiim_cstar|cstar|predictive|multitap|spml_ime'),
        ('SOS / Emergency', rb'MMISOS|SOS_entry|sos_call'),
        ('TTS / Voice Broadcast / Talking Dial', rb'tts|voice_broadcast|speak_num|MMITTS|HERO_TTS'),
        ('Speed Dial', rb'speeddial|MMICC_SPEED'),
        ('Power Saving / Flight Mode', rb'flight_mode|fly_mode|power_sav|MMISET_.*FLY'),
        ('Lock / Privacy Pin', rb'privacy_protect|app_lock|MMISET_.*LOCK|pin_lock'),
        ('Games', rb'MMIGAME_|sokoban|tetris|snake|boxman'),
    ]
    for label, pat in checks:
        rx = re.compile(pat, re.I)
        uhits = sorted(set(m.group(0).decode('latin1', 'ignore') for m in rx.finditer(u5.d)))
        khits = sorted(set(m.group(0).decode('latin1', 'ignore') for m in rx.finditer(k5.d)))
        print(f'  {label:<42s}: U={len(uhits):3d} {uhits[:6]} | K={len(khits):2d} {khits[:4]}')


if __name__ == '__main__':
    audit_display_lcd()
    audit_screen_recording_and_media()
    audit_mmi_res_and_themes()
    audit_stock_features_vs_android()
