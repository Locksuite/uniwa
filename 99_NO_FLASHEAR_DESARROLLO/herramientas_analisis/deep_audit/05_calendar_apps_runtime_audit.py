# -*- coding: utf-8 -*-
"""
Phase 5 Deep Audit: SFS APIs, Display/Framebuffer/LCD/Theme VAs, RTOS Timers/Threads/Keypad (Safe Boot),
Time/Date/Idle/Calendar/Alarm/BiDi/Hebrew Language/Fonts, MainMenu Jump Table, CAF/Dynamic Applets,
and Screen Recorder (RGB565 -> MJPEG/BMP -> SD) feasibility.
"""
import os
import re
import sys
import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from fwlib import Img

md_arm = Cs(CS_ARCH_ARM, CS_MODE_ARM)
md_thumb = Cs(CS_ARCH_ARM, CS_MODE_THUMB)


def disasm_lines(img, va, nbytes=0x60, thumb=True):
    o = va - img.base
    if o < 0 or o >= len(img.d):
        return []
    code = img.d[o:o + nbytes]
    cs = md_thumb if thumb else md_arm
    out = []
    for insn in cs.disasm(code, va):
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


def find_string_func_refs(img, substr, max_hits=8, kmap=None):
    """Find null-terminated strings matching substr, literal pool users & their enclosing func_starts."""
    b = substr.encode('ascii')
    res = []
    pos = 0
    seen_str = set()
    while len(res) < max_hits:
        idx = img.d.find(b, pos)
        if idx < 0:
            break
        s = idx
        while s > 0 and img.d[s - 1] != 0 and (idx - s) < 80:
            if 0x20 <= img.d[s - 1] < 0x7f:
                s -= 1
            else:
                break
        e = img.d.find(b'\x00', idx)
        if e < 0 or e - s > 180:
            pos = idx + len(b)
            continue
        sva = img.base + s
        if sva in seen_str:
            pos = idx + len(b)
            continue
        seen_str.add(sva)
        txt = img.d[s:e].decode('ascii', errors='replace')
        # 1) literal pool references to sva
        pools = img.find_all(struct.pack('<I', sva))
        sites = []
        for pva in pools[:12]:
            for u in img.users_of_literal(pva, back=0x600):
                sites.append(u)
            # ARM32 LDR Rn, [pc, #off] back check
            for off in range(max(img.base, pva - 0x1000) & ~3, pva, 4):
                w = img.u32(off)
                if (w & 0x0E5F0000) == 0x059F0000:
                    imm = w & 0xFFF
                    tgt = off + 8 + (imm if (w & 0x00800000) else -imm)
                    if tgt == pva:
                        sites.append(off)
        fstarts = []
        for u in sites:
            fs = img.func_start(u)
            if fs and fs not in fstarts:
                fstarts.append(fs)
        res.append((sva, txt, sites[:6], fstarts[:6]))
        pos = idx + len(b)
    return res


def scan_veneers(u5):
    kmap = {}
    d = u5.d
    for off in range(0, len(d) - 8, 4):
        w0, w1 = struct.unpack_from('<II', d, off)
        if w0 == 0xE51FF004 and (0x80A00000 <= w1 < 0x82000000):
            uva = u5.base + off
            kmap.setdefault(w1, []).append(uva)
    return kmap


def scan_thumb_bl_callees(img, func_va, max_bytes=0x260):
    o0 = (func_va & ~1) - img.base
    o1 = min(len(img.d) - 4, o0 + max_bytes)
    callees = []
    for p in range(o0, o1, 2):
        hw1, hw2 = struct.unpack_from('<HH', img.d, p)
        if p > o0 and ((hw1 & 0xFF00) == 0xB500 or hw1 == 0xE92D):
            break
        if (hw1 & 0xF800) == 0xF000 and (hw2 & 0xC000) == 0xC000:
            s = (hw1 >> 10) & 1
            j1 = (hw2 >> 13) & 1
            j2 = (hw2 >> 11) & 1
            i1 = (~(j1 ^ s)) & 1
            i2 = (~(j2 ^ s)) & 1
            imm = (s << 24) | (i1 << 23) | (i2 << 22) | ((hw1 & 0x3FF) << 12) | ((hw2 & 0x7FF) << 1)
            if s:
                imm -= (1 << 25)
            pc = img.base + p + 4
            if (hw2 & 0x5000) == 0x4000:
                tgt = (pc & ~3) + (imm & ~3)
            else:
                tgt = pc + imm
            if tgt not in callees:
                callees.append(tgt)
    return callees


def find_push_funcs_with_strs(img, start_va, end_va):
    d = img.d
    s_off = start_va - img.base
    e_off = end_va - img.base
    funcs = []
    off = s_off
    while off < e_off - 4:
        hw = struct.unpack_from('<H', d, off)[0]
        is_push = ((hw & 0xFF00) == 0xB500) or (hw == 0xE92D and (struct.unpack_from('<H', d, off + 2)[0] & 0x4000))
        if is_push:
            va = img.base + off
            nc = len(img.callers(va))
            callees = scan_thumb_bl_callees(img, va, 0x160)
            veneers = []
            for t in callees:
                if img.inside(t) and img.u32(t) == 0xE51FF004:
                    veneers.append(f"0x{t:08x}->K:0x{img.u32(t+4):08x}")
            strs = []
            for p in range(off, min(off + 0x160, len(d) - 4), 2):
                ins = struct.unpack_from('<H', d, p)[0]
                if (ins & 0xF800) == 0x4800:
                    pva = ((img.base + p + 4) & ~3) + (ins & 0xFF) * 4
                    val = img.u32(pva)
                    if val and img.inside(val):
                        cs = img.cstr(val)
                        if cs and len(cs) >= 3 and all(0x20 <= ord(ch) < 0x7f for ch in cs[:8]):
                            strs.append(cs[:45])
            funcs.append((va, nc, veneers, strs[:2]))
        off += 2
    return funcs


def main():
    u5 = Img('u5')
    k5 = Img('k5')
    u1 = Img('u1')
    u9 = Img('u9')
    r5 = Img('r5')
    kmap = scan_veneers(u5)
    print(f"Loaded u5, k5, u1, u9, r5. u5->k5 veneers={sum(len(v) for v in kmap.values())} ({len(kmap)} unique K targets)")

    # =========================================================================
    print("\n" + "=" * 95)
    print("1) SFS FILESYSTEM APIS AROUND 0x88351c00..0x88352e00")
    print("=" * 95)
    for kw in [
        "SFS_CreateFile", "SFS_CloseFile", "SFS_ReadFile", "SFS_WriteFile",
        "SFS_GetFileSize", "SFS_SetFilePointer", "SFS_DeleteFile", "SFS_CreateDirectory",
        "SFS_FindFirstFile", "SFS_FindNextFile", "SFS_FindClose", "SFS_GetDeviceFreeSpace"
    ]:
        uh = find_string_func_refs(u5, kw, 4)
        kh = find_string_func_refs(k5, kw, 4)
        if uh or kh:
            print(f"  [{kw}] U={len(uh)} K={len(kh)}")
            for sva, txt, sites, fstarts in uh[:2]:
                vens = []
                print(f"    U@0x{sva:08x}: '{txt[:68]}' funcs={[hex(x) for x in fstarts]}")
            for sva, txt, sites, fstarts in kh[:2]:
                vens = [hex(v) for f in fstarts for v in (kmap.get(f, []) + kmap.get(f | 1, []))]
                print(f"    K@0x{sva:08x}: '{txt[:68]}' kfuncs={[hex(x) for x in fstarts]} veneers={vens}")

    print("\n  --- All Thumb PUSH functions in u5 [0x88351c80..0x88352d20] ---")
    for va, nc, vens, strs in find_push_funcs_with_strs(u5, 0x88351c80, 0x88352d20):
        if nc >= 2 or vens or strs or va in (0x88351cf2, 0x88352700, 0x88352850, 0x88352b8e):
            print(f"    0x{va:08x} (callers={nc:3d}) veneers={vens} strs={strs}")

    print("\n  --- Check callers & callees of key SFS block functions (0x88352620..0x88352860) ---")
    for va, nc, vens, strs in find_push_funcs_with_strs(u5, 0x88352620, 0x88352860):
        print(f"    Func 0x{va:08x} callers={nc}:")
        for line in disasm_lines(u5, va, 0x44, thumb=True)[:14]:
            print(f"      {line}")

    # Also check what Kernel functions the SFS veneers point to!
    sfs_vens = set()
    for va, nc, vens, strs in find_push_funcs_with_strs(u5, 0x88351c80, 0x88352d20):
        for v in vens:
            sfs_vens.add((int(v.split('->')[0], 16), int(v.split('K:')[1], 16)))
    print("\n  --- Kernel targets reached by 0x88351c80..0x88352d20 veneers ---")
    for uva, kva in sorted(sfs_vens):
        k_off = (kva & ~1) - k5.base
        # look for strings in kernel function body
        kstrs = []
        if 0 <= k_off < len(k5.d) - 4:
            for p in range(k_off, min(k_off + 0x200, len(k5.d) - 4), 2):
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
                        kstrs.append(cs[:45])
        print(f"    U:0x{uva:08x} -> K:0x{kva:08x} kstrs={kstrs[:3]}")

    # =========================================================================
    print("\n" + "=" * 95)
    print("2) DISPLAY FRAMEBUFFER / LCD / UILAYER / MMITHEME / DRAWING APIS")
    print("=" * 95)
    for kw in [
        "UILAYER_", "GUILCD_", "GUISTR_", "GUIRES_", "GUIBLOCK_",
        "LCD_InvalidateRect", "LCD_Get", "mainlcd", "MMITHEME_"
    ]:
        uh = find_string_func_refs(u5, kw, 8)
        kh = find_string_func_refs(k5, kw, 6)
        print(f"  [{kw}] U={len(uh)} K={len(kh)}")
        for sva, txt, sites, fstarts in uh[:5]:
            nc_list = [f"0x{f:08x}(c={len(u5.callers(f))})" for f in fstarts[:3]]
            print(f"    U@0x{sva:08x}: '{txt[:62]}' funcs={nc_list}")
        for sva, txt, sites, fstarts in kh[:4]:
            vens = [hex(v) for f in fstarts for v in (kmap.get(f, []) + kmap.get(f | 1, []))]
            print(f"    K@0x{sva:08x}: '{txt[:62]}' kfuncs={[hex(x) for x in fstarts[:3]]} u_ven={vens}")

    # Inspect UILAYER functions around 0x88335800..0x88336500 & GUILCD around 0x88294600..0x88295200
    print("\n  --- UILAYER / GUILCD functions with high callers ---")
    for label, s_va, e_va in [("ui_layer.c area", 0x88334800, 0x88336600), ("guilcd area", 0x88294600, 0x88295200)]:
        print(f"  [{label}]")
        for va, nc, vens, strs in find_push_funcs_with_strs(u5, s_va, e_va):
            if nc >= 8 or vens or any("UILAYER" in s or "GUILCD" in s or "lcd" in s.lower() for s in strs):
                print(f"    0x{va:08x} (callers={nc:3d}) ven={vens} strs={strs}")

    # Disassemble UILAYER_SwitchMainLayer / UILAYER_CopyLcdToMainLayer or top callers in ui_layer
    for va, nc, vens, strs in find_push_funcs_with_strs(u5, 0x88335e00, 0x88336300):
        if strs:
            print(f"\n  Disasm UILAYER func 0x{va:08x} (callers={nc}) strs={strs}:")
            for line in disasm_lines(u5, va, 0x80, thumb=True)[:22]:
                print(f"    {line}")

    # Also check how V1 kosher_ar.c draws: inspect callers of 0x88351cf2 or check GUILCD/LCD_FillRect in u5!
    print("\n  --- Check high-caller functions in display region 0x88330000..0x88352000 for drawing/blitting ---")
    bl_idx = u5.build_bl_index()
    disp_high = [(len(v), k) for k, v in bl_idx.items() if 0x88330000 <= k < 0x88351c00 and len(v) >= 80]
    disp_high.sort(reverse=True)
    for cnt, k in disp_high[:20]:
        # extract strings in body
        strs = []
        o = k - u5.base
        for p in range(o, min(o + 0x160, len(u5.d) - 4), 2):
            ins = struct.unpack_from('<H', u5.d, p)[0]
            if (ins & 0xF800) == 0x4800:
                val = u5.u32(((u5.base + p + 4) & ~3) + (ins & 0xFF) * 4)
                if val and u5.inside(val):
                    cs = u5.cstr(val)
                    if cs and len(cs) >= 3 and all(0x20 <= ord(c) < 0x7f for c in cs[:8]):
                        strs.append(cs[:40])
        print(f"    0x{k:08x} callers={cnt:4d} strs={strs[:2]}")

    # =========================================================================
    print("\n" + "=" * 95)
    print("3) RTOS TIMERS, THREADS, TICKS, SLEEP, KEYPAD (SAFE BOOT)")
    print("=" * 95)
    for kw in ["SCI_CreateTimer", "SCI_ChangeTimer", "SCI_ActiveTimer", "SCI_DeleteTimer",
               "SCI_CreateThread", "SCI_GetTickCount", "SCI_Sleep",
               "MMK_CreateTimerCallback", "MMK_StartWinTimer", "MMK_StopTimer", "GPIO_GetValue", "KPD_"]:
        uh = find_string_func_refs(u5, kw, 4)
        kh = find_string_func_refs(k5, kw, 4)
        if uh or kh:
            print(f"  [{kw}] U={len(uh)} K={len(kh)}")
            for sva, txt, sites, fstarts in uh[:2]:
                print(f"    U@0x{sva:08x}: '{txt[:62]}' funcs={[hex(x) for x in fstarts[:3]]}")
            for sva, txt, sites, fstarts in kh[:2]:
                vens = [hex(v) for f in fstarts for v in (kmap.get(f, []) + kmap.get(f | 1, []))]
                print(f"    K@0x{sva:08x}: '{txt[:62]}' kfuncs={[hex(x) for x in fstarts[:3]]} u_ven={vens}")

    print("\n  --- Top 30 User->Kernel Veneers by caller count in u5 ---")
    vcounts = []
    for kva, uvas in kmap.items():
        for uva in uvas:
            c = len(u5.callers(uva))
            if c >= 25:
                vcounts.append((c, uva, kva))
    vcounts.sort(reverse=True)
    for c, uva, kva in vcounts[:30]:
        k_off = (kva & ~1) - k5.base
        kstrs = []
        if 0 <= k_off < len(k5.d) - 4:
            for p in range(k_off, min(k_off + 0x140, len(k5.d) - 4), 2):
                val = None
                if kva & 1:
                    ins = struct.unpack_from('<H', k5.d, p)[0]
                    if (ins & 0xF800) == 0x4800:
                        val = k5.u32(((k5.base + p + 4) & ~3) + (ins & 0xFF) * 4)
                elif (p & 3) == 0:
                    w = struct.unpack_from('<I', k5.d, p)[0]
                    if (w & 0x0FFF0000) == 0x059F0000:
                        val = k5.u32(k5.base + p + 8 + (w & 0xFFF))
                if val and k5.inside(val):
                    cs = k5.cstr(val)
                    if cs and len(cs) >= 3 and all(0x20 <= ord(ch) < 0x7f for ch in cs[:8]):
                        kstrs.append(cs[:42])
        print(f"    callers={c:5d} U:0x{uva:08x} -> K:0x{kva:08x} ({'T' if kva&1 else 'A'}) strs={kstrs[:2]}")

    print("\n  --- Boot / MMI Init & Keypad Scan for Safe Boot ---")
    for kw in ["APP_Init", "MMIAPIIDLE_OpenIdleWin", "Keypad", "kpd_drv", "KEYPAD_"]:
        uh = find_string_func_refs(u5, kw, 3)
        kh = find_string_func_refs(k5, kw, 3)
        print(f"  [{kw}] U={len(uh)} K={len(kh)}")
        for sva, txt, sites, fstarts in uh[:2]:
            print(f"    U@0x{sva:08x}: '{txt[:62]}' funcs={[hex(x) for x in fstarts[:3]]}")
        for sva, txt, sites, fstarts in kh[:2]:
            vens = [hex(v) for f in fstarts for v in (kmap.get(f, []) + kmap.get(f | 1, []))]
            print(f"    K@0x{sva:08x}: '{txt[:62]}' kfuncs={[hex(x) for x in fstarts[:3]]} u_ven={vens}")

    # =========================================================================
    print("\n" + "=" * 95)
    print("4) TIME/DATE VENEERS, IDLE, CALENDAR, ALARM, BIDI, HEBREW LANGUAGE & FONTS")
    print("=" * 95)
    for uva in [0x8809e204, 0x8809e20c, 0x8809e214, 0x8809dc74, 0x8809dc64]:
        if u5.inside(uva) and u5.u32(uva) == 0xE51FF004:
            kva = u5.u32(uva + 4)
            print(f"  Veneer 0x{uva:08x} -> K:0x{kva:08x} (u5 callers={len(u5.callers(uva))})")
            for line in disasm_lines(k5, kva & ~1, 0x38, thumb=bool(kva & 1))[:14]:
                print(f"    {line}")

    for kw in ["TM_GetSysDate", "TM_GetSysTime", "mmiidle", "mmicalendar", "MMIFEAST", "mmialarm", "spml_bidi", "SPML_"]:
        uh = find_string_func_refs(u5, kw, 6)
        kh = find_string_func_refs(k5, kw, 4)
        print(f"  [{kw}] U={len(uh)} K={len(kh)}")
        for sva, txt, sites, fstarts in uh[:4]:
            print(f"    U@0x{sva:08x}: '{txt[:65]}' funcs={[hex(x) for x in fstarts[:3]]}")
        for sva, txt, sites, fstarts in kh[:3]:
            vens = [hex(v) for f in fstarts for v in (kmap.get(f, []) + kmap.get(f | 1, []))]
            print(f"    K@0x{sva:08x}: '{txt[:65]}' kfuncs={[hex(x) for x in fstarts[:3]]} u_ven={vens}")

    print("\n  --- Hebrew Language Visibility: u5 (Stock) vs u1 (KOSHER_AR_V1) ---")
    for label, img in [("u5(stock)", u5), ("u1(kosher_v1)", u1)]:
        h_hits = find_string_func_refs(img, "HEBREW", 4) + find_string_func_refs(img, "Hebrew", 4)
        print(f"  {label}: hits={len(h_hits)}")
        for sva, txt, sites, fstarts in h_hits:
            print(f"    @0x{sva:08x}: '{txt[:60]}' sites={[hex(x) for x in sites]} funcs={[hex(x) for x in fstarts]}")

    # Check differences in language settings around Hebrew / Spanish between u5 and u1
    # Check lang table in r5 and font tables in u5/r5
    print("\n  --- mmi_res_240X320.bin Header/Directory Complete Table ---")
    r5d = r5.d
    hdr = struct.unpack_from('<16I', r5d, 0)
    print("  r5 hdr words[0..15]:", " ".join(f"{x:08x}" for x in hdr))
    for off in range(0x10, 0x160, 12):
        tag_b, f_off, f_sz = struct.unpack_from('<4sII', r5d, off)
        if any(tag_b) and f_sz > 0 and f_off + f_sz <= len(r5d):
            tag_s = ''.join(chr(b) if 0x20 <= b < 0x7f else '.' for b in tag_b)
            print(f"    @0x{off:03x} tag='{tag_s}' (hex={tag_b.hex()}) off=0x{f_off:07x} size={f_sz:10,d} B head={r5d[f_off:f_off+8].hex()}")

    # Check if font data is embedded in Kernel/User vs mmi_res (search SPML / VectorFont / BitmapFont / FontData)
    for kw in ["font", "FONT", "Hebrew", "Bidi", "Nikud"]:
        uh = find_string_func_refs(u5, kw, 4)
        print(f"  Font/Text query '{kw}' in u5: {len(uh)} xrefs")
        for sva, txt, sites, fstarts in uh[:2]:
            print(f"    @0x{sva:08x}: '{txt[:60]}' funcs={[hex(x) for x in fstarts[:2]]}")
    for label, data in [("r5(mmi_res)", r5.d), ("u5(EXEC_USER)", u5.d), ("k5(KERNEL)", k5.d)]:
        alef_cnt = len(re.findall(b'\xd0\x05', data))
        nikud_cnt = sum(len(re.findall(bytes([c, 0x05]), data)) for c in (0xB0, 0xB4, 0xB7, 0xB8, 0xBC, 0xC1, 0xC2))
        print(f"  UTF-16LE counts in {label:16s}: Alef(U+05D0)={alef_cnt:4d}, Nikud_sample={nikud_cnt:4d}")

    # =========================================================================
    print("\n" + "=" * 95)
    print("5) MAINMENU JUMP TABLE (0x883E5380..0x883E5440), CAF/APPLETS, EBOOK, GAMES, RECORDER")
    print("=" * 95)
    print("  --- Disasm 0x883e5380..0x883e5440 in u5 ---")
    for line in disasm_lines(u5, 0x883e5380, 0xc0, thumb=True):
        print(f"    {line}")
    print("\n  --- Compare 0x883e53a0..0x883e5430: u5 vs u1 ---")
    for off_va in range(0x883e53a0, 0x883e5430, 16):
        o = off_va - u5.base
        b5 = u5.d[o:o+16]
        b1 = u1.d[o:o+16]
        mark = "DIFF" if b5 != b1 else "SAME"
        print(f"    0x{off_va:08x} [{mark}]: u5={b5.hex()} | u1={b1.hex()}")

    for kw in ["mmk_applet", "mmk_module_manager", "MMI_RegAppletInfo", "CAF_", "MMIAPIEBOOK", "MMIGAME", "mjpg_enc", "avi_mux", "JPEG_HalEncode"]:
        uh = find_string_func_refs(u5, kw, 4)
        kh = find_string_func_refs(k5, kw, 4)
        print(f"  [{kw}] U={len(uh)} K={len(kh)}")
        for sva, txt, sites, fstarts in uh[:3]:
            print(f"    U@0x{sva:08x}: '{txt[:65]}' funcs={[hex(x) for x in fstarts[:3]]}")
        for sva, txt, sites, fstarts in kh[:3]:
            vens = [hex(v) for f in fstarts for v in (kmap.get(f, []) + kmap.get(f | 1, []))]
            print(f"    K@0x{sva:08x}: '{txt[:65]}' kfuncs={[hex(x) for x in fstarts[:3]]} u_ven={vens}")


if __name__ == "__main__":
    main()
