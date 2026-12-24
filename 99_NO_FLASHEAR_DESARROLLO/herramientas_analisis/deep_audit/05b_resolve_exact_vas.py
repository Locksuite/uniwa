# -*- coding: utf-8 -*-
"""
Phase 5b Targeted VA Resolution:
1. Exact SFS function names from 0x887f91b1 string table + callers of 0x8835262c..0x88352860.
2. Full BLX index to u5->k5 veneers (SCI_GetTickCount, SCI_Sleep, SCI_CreateTimer, SCI_CreateThread,
   TM_GetSysDate/Time, KPD/GPIO Safe Boot, LCD_InvalidateRect, JPEG_HalEncode).
3. Display framebuffer / GUILCD / UILAYER / GUI_FillRect / MMITHEME colors & sres0001 header/fonts.
4. MainMenu table callers (0x883e53ac..0x883e53cc), mmicalendar_main, and MMISET Hebrew language filter.
"""
import os
import sys
import struct
import numpy as np
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from fwlib import Img

md_thumb = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
md_arm = Cs(CS_ARCH_ARM, CS_MODE_ARM)


def build_blx_index(img):
    hw = np.frombuffer(img.d, dtype='<u2')
    h1 = hw[:-1]
    h2 = hw[1:]
    # Thumb32 BLX to ARM: h1=11110 S imm10, h2=11 J1 0 J2 imm10H 0 -> (h2 & 0xD001) == 0xC000
    is_blx = ((h1 & 0xF800) == 0xF000) & ((h2 & 0xD000) == 0xC000)
    idx = np.nonzero(is_blx)[0]
    s = (h1[idx] >> 10) & 1
    j1 = (h2[idx] >> 13) & 1
    j2 = (h2[idx] >> 11) & 1
    i1 = (~(j1 ^ s)) & 1
    i2 = (~(j2 ^ s)) & 1
    val = (s.astype(np.int64) << 24) | (i1.astype(np.int64) << 23) | (i2.astype(np.int64) << 22) | ((h1[idx] & 0x3FF).astype(np.int64) << 12) | ((h2[idx] & 0x7FF).astype(np.int64) << 1)
    val = np.where(s == 1, val - (1 << 25), val)
    src = img.base + idx.astype(np.int64) * 2
    pc_aligned = (src + 4) & ~3
    tgt = (pc_aligned + val) & ~3
    res = {}
    for s_, t_ in zip(src.tolist(), tgt.tolist()):
        res.setdefault(t_, []).append(s_)
    return res


def disasm(img, va, nbytes=0x70, thumb=True):
    o = va - img.base
    cs = md_thumb if thumb else md_arm
    out = []
    for insn in cs.disasm(img.d[o:o+nbytes], va):
        extra = ""
        op = insn.op_str
        if insn.mnemonic.startswith('ldr') and '[pc,' in op:
            try:
                imm = int(op.split('#')[1].split(']')[0], 0)
                pva = ((insn.address + (4 if thumb else 8)) & ~3) + imm
                if img.inside(pva):
                    val = img.u32(pva)
                    extra = f"  ; =0x{val:08x}"
                    s = img.cstr(val) if img.inside(val) else None
                    if s:
                        extra += f" '{s[:48]}'"
            except Exception:
                pass
        out.append(f"0x{insn.address:08x}: {insn.mnemonic:<8s} {op}{extra}")
    return out


def main():
    u5 = Img('u5')
    k5 = Img('k5')
    r5 = Img('r5')
    blx_idx = build_blx_index(u5)

    # 1. Exact SFS names in 0x887f9070..0x887f9330 and wrappers
    print("=" * 95)
    print("1) SFS EXACT NAMES & SIGNATURES")
    print("=" * 95)
    for addr in [0x887f91b1 + off for off in (0, 0xc, 0x22, 0x37, 0x4d, 0x63, 0x7e, 0x99, 0xb1, 0xc9)]:
        print(f"  0x{addr:08x}: '{u5.cstr(addr)}'")
    print("  Checking 0x882ecfb4, 0x882ed01a, 0x882ed15c (wrapped by 0x883526aa, 0x88352700, 0x88352792):")
    for wva in [0x882ecfb4, 0x882ed01a, 0x882ed15c]:
        print(f"  -- 0x{wva:08x} (BL callers={len(u5.callers(wva))}) --")
        for l in disasm(u5, wva, 0x48, thumb=True):
            print("    " + l)

    # 2. All BLX User->Kernel veneers ranked by BLX caller count + matching strings in Kernel!
    print("\n" + "=" * 95)
    print("2) USER->KERNEL VENEERS (RANKED BY BLX CALLERS & KEYWORD SEARCH IN K5)")
    print("=" * 95)
    veneers = []
    for off in range(0, len(u5.d) - 8, 4):
        w0, w1 = struct.unpack_from('<II', u5.d, off)
        if w0 == 0xE51FF004 and (0x80A00000 <= w1 < 0x82000000):
            uva = u5.base + off
            c_blx = len(blx_idx.get(uva, []))
            c_bl = len(u5.callers(uva))
            veneers.append((c_blx + c_bl, uva, w1))
    veneers.sort(reverse=True)
    print(f"  Top 35 veneers out of {len(veneers)}:")
    for cnt, uva, kva in veneers[:35]:
        # inspect k5 first 16 bytes + any strings in first 0x100 bytes
        k_off = (kva & ~1) - k5.base
        kstrs = []
        if 0 <= k_off < len(k5.d) - 4:
            for p in range(k_off, min(k_off + 0x120, len(k5.d) - 4), 2):
                val = None
                if kva & 1:
                    h = struct.unpack_from('<H', k5.d, p)[0]
                    if (h & 0xF800) == 0x4800:
                        val = k5.u32(((k5.base + p + 4) & ~3) + (h & 0xFF) * 4)
                elif (p & 3) == 0:
                    w = struct.unpack_from('<I', k5.d, p)[0]
                    if (w & 0x0FFF0000) == 0x059F0000:
                        val = k5.u32(k5.base + p + 8 + (w & 0xFFF))
                if val and k5.inside(val):
                    cs = k5.cstr(val)
                    if cs and len(cs) >= 3 and all(0x20 <= ord(c) < 0x7f for c in cs[:8]):
                        kstrs.append(cs[:42])
        # also check called kernel sub-functions for tiny wrappers
        first_hex = k5.d[k_off:k_off+12].hex() if 0 <= k_off < len(k5.d)-12 else ""
        print(f"    calls={cnt:5d} U:0x{uva:08x} -> K:0x{kva:08x} ({'T' if kva&1 else 'A'}) code={first_hex} strs={kstrs[:2]}")

    # Search veneers whose kernel function mentions specific strings in k5
    print("\n  --- Specific Kernel Veneer Resolution (Timer / Tick / Sleep / Date / LCD / KPD) ---")
    kmap_rev = {}
    for _, uva, kva in veneers:
        kmap_rev.setdefault(kva & ~1, []).append((uva, len(blx_idx.get(uva, []))))
    for kw in [b"SCI_GetTickCount", b"SCI_Sleep", b"SCI_CreateTimer", b"SCI_ChangeTimer",
               b"SCI_CreateThread", b"TM_GetSysDate", b"TM_GetSysTime", b"LCD_InvalidateRect",
               b"KPD_", b"KEYPAD", b"JPEG_HalEncode", b"mjpg_enc", b"GUILCD"]:
        hits = []
        pos = 0
        while len(hits) < 4:
            idx = k5.d.find(kw, pos)
            if idx < 0:
                break
            sva = k5.base + idx
            # scan back to null
            while sva > k5.base and k5.d[sva - k5.base - 1] != 0 and (k5.base + idx - sva) < 60:
                sva -= 1
            pools = k5.find_all(struct.pack('<I', sva))
            for pva in pools[:4]:
                users = k5.users_of_literal(pva, back=0x500)
                for u in users:
                    fs = k5.func_start(u)
                    if fs:
                        vens = kmap_rev.get(fs, [])
                        # also check callers of fs inside k5!
                        kcalls = [k5.func_start(c[0]) for c in k5.callers(fs)[:5]]
                        kvens = [(kc, kmap_rev.get(kc, [])) for kc in kcalls if kc and kmap_rev.get(kc)]
                        hits.append((k5.cstr(sva)[:48], fs, vens, kvens[:2]))
            pos = idx + len(kw)
        if hits:
            print(f"  [{kw.decode('ascii')}]:")
            for s, fs, vens, kvens in hits[:4]:
                print(f"    str='{s}' KFunc=0x{fs:08x} direct_ven={vens} caller_vens={kvens}")

    # 3. Framebuffer / GUILCD / UILAYER / LCD buffer pointers & MMITHEME colors
    print("\n" + "=" * 95)
    print("3) DISPLAY FRAMEBUFFER, GUILCD, DRAWING APIS & MMI_RES HEADER")
    print("=" * 95)
    for addr in [0x8856c9b2, 0x8856cdd2, 0x883348c2, 0x883361d6, 0x883361b2, 0x88336258, 0x8834f6fa, 0x88345ae8]:
        print(f"  -- Func 0x{addr:08x} (BL={len(u5.callers(addr))}, BLX={len(blx_idx.get(addr, []))}) --")
        for l in disasm(u5, addr, 0x64, thumb=True)[:16]:
            print("    " + l)

    # Check high-caller functions in 0x88330000..0x88351c00 and UILAYER structs
    # Also inspect kernel s_lcd_ctrl or LCD_InvalidateRect to see LCD dimensions / RGB565 buffer
    print("\n  --- Searching U5 for Color / Rect fill functions (0x8806f000..0x88072000 MMITHEME) ---")
    for addr in [0x8806f220, 0x8806f244]:
        for pva in u5.find_all(struct.pack('<I', addr))[:2]:
            for u in u5.users_of_literal(pva):
                fs = u5.func_start(u)
                if fs:
                    print(f"  Func around MMITHEME string 0x{fs:08x}:")
                    for l in disasm(u5, fs, 0x60, thumb=True)[:16]:
                        print("    " + l)

    print("\n  --- mmi_res_240X320.bin Header & Language/Font Layout (0x00..0x150) ---")
    r5d = r5.d
    for off in range(0, 0x150, 16):
        chunk = r5d[off:off+16]
        asc = ''.join(chr(b) if 0x20 <= b < 0x7f else '.' for b in chunk)
        words = ' '.join(f"{x:08x}" for x in struct.unpack_from('<4I', chunk))
        print(f"    0x{off:03x}: {words}  |{asc}|")
    # Inspect 'lang' @0xb0aff0 & 'cscs' @0xb0b2c4 headers and check where 'tres0001' sits!
    tres_off = r5d.find(b'tres0001')
    print(f"  'tres0001' first offset in r5: 0x{tres_off:08x}")
    if tres_off >= 0:
        for off in range(max(0, tres_off - 0x10), tres_off + 0x50, 16):
            chunk = r5d[off:off+16]
            asc = ''.join(chr(b) if 0x20 <= b < 0x7f else '.' for b in chunk)
            print(f"    0x{off:07x}: {chunk.hex()}  |{asc}|")

    # 4. MainMenu table callers & Hebrew / Calendar
    print("\n" + "=" * 95)
    print("4) MAINMENU JUMP TABLE CALLERS, CALENDAR (0x88376090..), HEBREW LANGUAGE IN SETTINGS")
    print("=" * 95)
    for slot in range(0x883e53ac, 0x883e53d0, 4):
        print(f"  Slot 0x{slot:08x}: bl/bw callers={[(hex(c[0]), c[1]) for c in u5.callers(slot)]}")
    # Also find pointers to 0x883e53b0..0x883e53cc or references near MainMenu table!
    for tgt in [0x883e53ac, 0x883e53b0, 0x883e53b4, 0x883e53b8, 0x883e53bc, 0x883e53c0, 0x883e53c4, 0x883e53c8, 0x883e53cc]:
        ptrs = u5.find_all(struct.pack('<I', tgt | 1)) + u5.find_all(struct.pack('<I', tgt))
        if ptrs:
            print(f"  Data ptrs to 0x{tgt:08x}: {[hex(x) for x in ptrs[:6]]}")

    print("\n  --- mmicalendar_main functions ---")
    for cva in [0x88376090, 0x88376670, 0x88376f2c]:
        fs = u5.func_start(cva) or cva
        print(f"  Calendar func 0x{fs:08x} (callers={len(u5.callers(fs))}):")
        for l in disasm(u5, fs, 0x50, thumb=True)[:12]:
            print("    " + l)

    print("\n  --- MMISET Language Win / Hebrew visibility ---")
    # Search string 'MMISET_SET_LANGUAGE_WIN_ID' or nearby window table
    for pva in u5.find_all(struct.pack('<I', 0x883e53b0 | 1)):
        pass
    for kw in [b"MMISET_SET_LANGUAGE_WIN_ID", b"MMIAPISET_GetLanguageType", b"TXT_COMMON_HEBREW", b"InitLanguage"]:
        hits = u5.find_all(kw)
        print(f"  Pattern {kw}: hits={[hex(x) for x in hits[:5]]}")
        for h in hits[:2]:
            for pva in u5.find_all(struct.pack('<I', h))[:3]:
                print(f"    ptr @0x{pva:08x}, users={[hex(u) for u in u5.users_of_literal(pva)]}")

    # Check KPD / GPIO keypad state read in k5 and users in u5 (Safe Boot)
    print("\n  --- Keypad / Safe Boot: search 'HandleKeypadAutotest' & KPD kernel functions ---")
    kh = u5.find_all(b"HandleKeypadAutotest")
    for s in kh[:2]:
        for pva in u5.find_all(struct.pack('<I', s)):
            for u in u5.users_of_literal(pva):
                fs = u5.func_start(u)
                if fs:
                    print(f"  Keypad test func 0x{fs:08x}:")
                    for l in disasm(u5, fs, 0x70, thumb=True)[:18]:
                        print("    " + l)


if __name__ == "__main__":
    main()
