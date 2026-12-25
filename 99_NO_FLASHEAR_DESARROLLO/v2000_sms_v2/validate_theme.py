#!/usr/bin/env python3
"""WCAG 2.1 / RGB565 contrast validator & visual contact sheet for theme_nokia.json."""

from __future__ import annotations

import argparse
import os
import struct
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT_DIR = Path(__file__).resolve().parent
if str(ROOT_DIR) not in sys.path:
    sys.path.insert(0, str(ROOT_DIR))

import nokia_theme_res

THEME_JSON_PATH = ROOT_DIR / "theme_nokia.json"
OUT_DIR = ROOT_DIR / "out"
OUT_MMI_RES = OUT_DIR / "mmi_res_240X320.bin"
STOCK_MMI_RES = Path(__file__).resolve().parents[1] / "scratch" / "fw_b28b" / "mmi_res_240X320.bin"
SHEET_PATH = OUT_DIR / "preview_theme_sheet.png"


def rgb565_to_rgb888(c565: int) -> tuple[int, int, int]:
    r = ((c565 >> 11) & 0x1F) * 255 // 31
    g = ((c565 >> 5) & 0x3F) * 255 // 63
    b = (c565 & 0x1F) * 255 // 31
    return (r, g, b)


def quantize_rgb565_to_rgb888(rgb: tuple[int, int, int]) -> tuple[int, int, int]:
    return rgb565_to_rgb888(nokia_theme_res.rgb565_from_tuple(rgb))


def _srgb_luminance(rgb: tuple[int, int, int]) -> float:
    def ch(v: int) -> float:
        s = v / 255.0
        return s / 12.92 if s <= 0.03928 else ((s + 0.055) / 1.055) ** 2.4

    r, g, b = rgb
    return 0.2126 * ch(r) + 0.7152 * ch(g) + 0.0722 * ch(b)


def wcag_contrast_ratio(rgb_a: tuple[int, int, int], rgb_b: tuple[int, int, int]) -> float:
    qa = quantize_rgb565_to_rgb888(rgb_a)
    qb = quantize_rgb565_to_rgb888(rgb_b)
    l1 = _srgb_luminance(qa)
    l2 = _srgb_luminance(qb)
    hi, lo = max(l1, l2), min(l1, l2)
    return (hi + 0.05) / (lo + 0.05)


def extract_mod_slot(res: bytes, mod_1based: int, slot: int) -> tuple[int, int, int, bytes]:
    tpos = res.find(b"tres0001")
    if tpos < 0:
        raise ValueError("Missing tres0001 header in mmi_res")
    mrel = struct.unpack_from("<I", res, tpos + 0x10 + mod_1based * 4)[0]
    mbase = tpos + mrel
    _, cnt, _, sec1_off = struct.unpack_from("<4I", res, mbase)
    if slot >= cnt:
        raise IndexError(f"Slot {slot} >= count {cnt} in mod[{mod_1based}]")
    w, h, flg, dsz = struct.unpack_from("<HHII", res, mbase + 0x68 + slot * 12)
    doff = struct.unpack_from("<I", res, mbase + 0x68 + cnt * 12 + slot * 4)[0]
    if doff + dsz > sec1_off:
        raise ValueError(f"Slot {slot} overflows sec1_off in mod[{mod_1based}]")
    return w, h, flg, res[mbase + doff : mbase + doff + dsz]


def decode_res_sprite(blob: bytes) -> Image.Image:
    """Decode Spreadtrum 1003 BMP, ABMR, ABMP, or sabm sprite (including raw RGBA)."""
    sabm_wh: tuple[int, int] | None = None
    if blob[:4] == b"sabm":
        _, _sflag, _b1, _b2, _b3, sw, sh = struct.unpack_from(">4sBBBBHH", blob, 0)
        sabm_wh = (sw, sh)
        blob = blob[12:]
    if blob[:2] == b"BM":
        w, h, _, bpp, comp = struct.unpack_from("<iiHHI", blob, 18)
        doff = struct.unpack_from("<I", blob, 10)[0]
        im = Image.new("RGBA", (w, abs(h)), (0, 0, 0, 255))
        px = im.load()
        if comp == 0x1003 and bpp == 16:
            p = doff
            for r_idx in range(abs(h)):
                y = (abs(h) - 1 - r_idx) if h > 0 else r_idx
                x = 0
                while p + 1 < len(blob):
                    a, b = blob[p], blob[p + 1]
                    p += 2
                    if a == 0 and b == 0:
                        break
                    if a == 0:
                        c565 = struct.unpack_from("<H", blob, p)[0]
                        p += 2
                        rgb = rgb565_to_rgb888(c565) + (255,)
                        for _ in range(b):
                            if x < w:
                                px[x, y] = rgb
                            x += 1
                    else:
                        for _ in range(a):
                            c565 = struct.unpack_from("<H", blob, p)[0]
                            p += 2
                            if x < w:
                                px[x, y] = rgb565_to_rgb888(c565) + (255,)
                            x += 1
        return im
    if blob[:4] == b"ABMP":
        w, h, _n1, _n2 = struct.unpack_from(">HHHH", blob, 4)
        c565 = struct.unpack_from(">H", blob, 16)[0]
        return Image.new("RGBA", (w, h), rgb565_to_rgb888(c565) + (255,))
    if sabm_wh is not None and blob[:4] != b"ABMR":
        sw, sh = sabm_wh
        if sw > 0 and sh > 0 and len(blob) == sw * sh * 4:
            return Image.frombytes("RGBA", (sw, sh), blob)
    if blob[:4] != b"ABMR":
        raise ValueError(f"Unsupported sprite magic: {blob[:4]!r}")
    w, h, n1, n2 = struct.unpack_from(">HHHH", blob, 4)
    pal_cnt = max(0, n1 - 1)
    pal_off = 16
    pal = [rgb565_to_rgb888(struct.unpack_from(">H", blob, pal_off + i * 2)[0]) for i in range(pal_cnt)]
    pos = pal_off + pal_cnt * 2 + (1 if (n2 != 0 and (pal_cnt & 1)) else 0)
    span_len = struct.unpack_from("<I", blob, pos)[0]
    spans = blob[pos + 4 : pos + 4 + span_len]
    bit_buf = blob[pos + 4 + span_len :]
    bpp = max(1, pal_cnt.bit_length())
    bit_pos = [0]

    def read_idx() -> int:
        v = 0
        for bi in range(bpp):
            byte_i = bit_pos[0] >> 3
            if byte_i < len(bit_buf) and ((bit_buf[byte_i] >> (bit_pos[0] & 7)) & 1):
                v |= (1 << bi)
            bit_pos[0] += 1
        return v

    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    px = im.load()
    si = 0
    x, y = 0, 0
    while si + 1 < len(spans) and y < h:
        a, b = spans[si], spans[si + 1]
        si += 2
        if a == 0 and b == 0:
            x = 0
            y += 1
            continue
        if a == 0:
            ci = read_idx()
            col = (0, 0, 0, 0) if ci == 0 else pal[ci - 1] + (255,)
            for _ in range(b):
                if x < w and y < h:
                    px[x, y] = col
                x += 1
        else:
            for _ in range(a):
                ci = read_idx()
                col = (0, 0, 0, 0) if ci == 0 else pal[ci - 1] + (255,)
                if x < w and y < h:
                    px[x, y] = col
                x += 1
            if b > 0:
                ci = read_idx()
                col = (0, 0, 0, 0) if ci == 0 else pal[ci - 1] + (255,)
                for _ in range(b):
                    if x < w and y < h:
                        px[x, y] = col
                    x += 1
    return im


def sample_surface_rgb(res_bytes: bytes, spec: str) -> tuple[int, int, int]:
    mod_str, slot_str = spec.split(":", 1)
    mod_idx = int(mod_str.replace("mod", ""))
    slot_idx = int(slot_str)
    im = decode_res_sprite(extract_mod_slot(res_bytes, mod_idx, slot_idx)[3])
    w, h = im.size
    if mod_idx == 42:
        # Sample worst-case (90th percentile brightness) in the Idle clock region y=50..140
        samples = []
        for y in range(min(50, h - 1), min(140, h), 4):
            for x in range(min(20, w - 1), min(220, w), 4):
                r, g, b, _ = im.getpixel((x, y))
                samples.append((_srgb_luminance((r, g, b)), (r, g, b)))
        samples.sort(key=lambda item: item[0])
        return samples[int(len(samples) * 0.9)][1]
    cx, cy = w // 2, h // 2
    r, g, b, a = im.getpixel((cx, cy))
    if a >= 128:
        return (r, g, b)
    for y in range(h):
        for x in range(w):
            r, g, b, a = im.getpixel((x, y))
            if a >= 128:
                return (r, g, b)
    return (0, 0, 0)


def validate_theme_contrast(
    theme_path: Path = THEME_JSON_PATH,
    mmi_res_path: Path | None = OUT_MMI_RES,
    stock_mmi_res_path: Path | None = STOCK_MMI_RES,
) -> tuple[bool, list[dict], list[str]]:
    theme = nokia_theme_res.load_theme(theme_path)
    results: list[dict] = []
    warnings: list[str] = []
    all_ok = True

    # 1. C UI semantic pairs (quantized to RGB565)
    for rule in theme["contrast_rules"]["c_ui_pairs"]:
        fg_rgb = nokia_theme_res.theme_color(theme, rule["fg"])
        bg_rgb = nokia_theme_res.theme_color(theme, rule["bg"])
        ratio = wcag_contrast_ratio(fg_rgb, bg_rgb)
        passed = ratio >= float(rule["min_ratio"])
        if not passed:
            all_ok = False
        results.append({
            "group": "c_ui",
            "id": rule["id"],
            "fg": quantize_rgb565_to_rgb888(fg_rgb),
            "bg": quantize_rgb565_to_rgb888(bg_rgb),
            "ratio": ratio,
            "min_ratio": float(rule["min_ratio"]),
            "level": rule["level"],
            "passed": passed,
        })

    # 2. Live mmi_res_240X320.bin palette + decoded surface checks
    if mmi_res_path is not None and mmi_res_path.is_file():
        res = mmi_res_path.read_bytes()
        if len(res) != 11598348:
            all_ok = False
            warnings.append(f"mmi_res size {len(res)} != 11598348")

        pal_55 = [
            rgb565_to_rgb888(struct.unpack_from("<I", res, 0x3411D8 + i * 8)[0])
            for i in range(55)
        ]

        # Verify FOX_S30 / IPS palette white text slots 32..36 >= 0xAD55
        dark_unpatched = [
            i for i in range(32, 37)
            if struct.unpack_from("<I", res, 0x3411D8 + i * 8)[0] < 0xAD55
        ]
        if dark_unpatched:
            all_ok = False
            warnings.append(
                f"Stock palette slots {dark_unpatched} have low luminance (<0xAD55); "
                "calendar/call-log headers require bright white/light text in slots 32..36."
            )

        # Verify slot[217] ring has transparent center and Stock bullets [225..244] stay Stock
        _f217, _fl217, _o217, b217 = extract_mod_slot(res, 1, 217)
        im217 = decode_res_sprite(b217)
        cx, cy = im217.size[0] // 2, im217.size[1] // 2
        if im217.getpixel((cx, cy))[3] != 0:
            all_ok = False
            warnings.append("mod[1] slot[217] focus ring center is not transparent!")

        # Verify custom MainMenu slots 189 (HEBCAL) and 196 (ZMANIM) are valid 60x60 ABMR
        for custom_slot, custom_name in ((189, "HEBCAL"), (196, "ZMANIM")):
            _, _, flg_cs, blob_cs = extract_mod_slot(res, 1, custom_slot)
            im_cs = decode_res_sprite(blob_cs)
            if im_cs.size != (60, 60) or flg_cs != 0x0316:
                all_ok = False
                warnings.append(f"mod[1] slot[{custom_slot}] ({custom_name}) invalid size={im_cs.size} flg=0x{flg_cs:04x}")

        surf_cache: dict[str, tuple[int, int, int]] = {}
        for rule in theme["contrast_rules"]["mmi_res_pairs"]:
            if "fg_slot" in rule:
                fg_rgb = pal_55[int(rule["fg_slot"])]
            else:
                fg_rgb = nokia_theme_res.theme_color(theme, rule["fg"])

            if "bg_slot" in rule:
                bg_rgb = pal_55[int(rule["bg_slot"])]
            else:
                spec = rule["bg_surface"]
                if spec not in surf_cache:
                    surf_cache[spec] = sample_surface_rgb(res, spec)
                bg_rgb = surf_cache[spec]

            ratio = wcag_contrast_ratio(fg_rgb, bg_rgb)
            passed = ratio >= float(rule["min_ratio"])
            if not passed:
                all_ok = False
            results.append({
                "group": "mmi_res",
                "id": rule["id"],
                "fg": quantize_rgb565_to_rgb888(fg_rgb),
                "bg": quantize_rgb565_to_rgb888(bg_rgb),
                "ratio": ratio,
                "min_ratio": float(rule["min_ratio"]),
                "level": rule["level"],
                "passed": passed,
            })

        # Stock bullets slots [225..244] & Calendar protection check against Stock mmi_res
        if stock_mmi_res_path is not None and stock_mmi_res_path.is_file():
            stk = stock_mmi_res_path.read_bytes()
            bad_bullets = [
                sl for sl in range(225, 245)
                if extract_mod_slot(res, 1, sl) != extract_mod_slot(stk, 1, sl)
            ]
            if bad_bullets:
                all_ok = False
                warnings.append(f"Stock bullet slots {bad_bullets} modified vs Stock!")
            for cslot in theme["bars_and_chrome"]["calendar_protected_slots"]:
                if extract_mod_slot(res, 24, int(cslot)) != extract_mod_slot(stk, 24, int(cslot)):
                    all_ok = False
                    warnings.append(f"Protected Calendar mod[24] slot[{cslot}] modified vs Stock!")

    return all_ok, results, warnings


def _load_fonts() -> dict[int, ImageFont.ImageFont]:
    cache: dict[int, ImageFont.ImageFont] = {}
    font_path = r"C:\Windows\Fonts\segoeui.ttf"
    if not os.path.exists(font_path):
        font_path = r"C:\Windows\Fonts\arial.ttf"
    if not os.path.exists(font_path):
        font_path = "DejaVuSans.ttf"
    for sz in (9, 10, 11, 12, 13, 14, 15, 18):
        try:
            cache[sz] = ImageFont.truetype(font_path, sz)
        except Exception:
            cache[sz] = ImageFont.load_default()
    return cache


def _rgb_hex(rgb: tuple[int, int, int]) -> str:
    return f"#{rgb[0]:02X}{rgb[1]:02X}{rgb[2]:02X}"


def render_theme_contact_sheet(
    theme: dict,
    res_bytes: bytes,
    results: list[dict],
    out_path: Path = SHEET_PATH,
) -> Path:
    fonts = _load_fonts()
    W, H = 1080, 820
    sheet = Image.new("RGB", (W, H), (10, 13, 18))
    d = ImageDraw.Draw(sheet)

    # Top header bar
    d.rectangle([0, 0, W - 1, 46], fill=(20, 25, 33))
    d.line([(0, 46), (W - 1, 46)], fill=(44, 52, 64))
    d.text((16, 12), "UNIWA V2000 — Nokia S30+ Theme & Contrast Contact Sheet", fill=(255, 255, 255), font=fonts[15])

    passed_cnt = sum(1 for r in results if r["passed"])
    aa_ratios = [r["ratio"] for r in results if r["level"] == "AA"]
    min_aa = min(aa_ratios) if aa_ratios else 0.0
    badge_col = (34, 197, 94) if passed_cnt == len(results) else (239, 68, 68)
    badge_txt = f"WCAG PASS {passed_cnt}/{len(results)}  |  Min AA: {min_aa:.2f}:1  |  mmi_res: {len(res_bytes):,} B"
    d.rounded_rectangle([620, 10, W - 16, 36], radius=6, fill=(24, 34, 48), outline=badge_col, width=1)
    d.text((634, 15), badge_txt, fill=(238, 242, 246), font=fonts[12])

    # 6 card grid: 3 cols x 2 rows
    cols_x = [15, 370, 725]
    rows_y = [60, 440]
    cw, ch = 340, 366

    def draw_panel(col_i: int, row_i: int, title: str) -> tuple[int, int]:
        x0, y0 = cols_x[col_i], rows_y[row_i]
        d.rounded_rectangle([x0, y0, x0 + cw, y0 + ch], radius=8, fill=(18, 22, 28), outline=(44, 52, 64), width=1)
        d.rectangle([x0 + 1, y0 + 1, x0 + cw - 1, y0 + 28], fill=(24, 28, 34))
        d.line([(x0 + 1, y0 + 28), (x0 + cw - 1, y0 + 28)], fill=(44, 52, 64))
        d.text((x0 + 10, y0 + 6), title, fill=(238, 242, 246), font=fonts[12])
        return x0, y0 + 34

    # Panel 1: Semantic Palette + 55-slot strip + Contrast Audit
    px0, py0 = draw_panel(0, 0, "1. Semantic Palette, 55 Slots & WCAG Audit")
    sw_keys = [
        ("bg_dark", "bg_dark"),
        ("surface", "surface"),
        ("card", "card"),
        ("focus_bg", "focus_bg"),
        ("accent_primary", "accent_pri"),
        ("accent_bright", "accent_bri"),
        ("tx_bubble_bg", "tx_bubble"),
        ("text_primary", "txt_pri"),
        ("text_secondary", "txt_sec"),
        ("status_ok", "ok"),
        ("status_warning", "warn"),
        ("status_error", "error"),
    ]
    for i, (ckey, label) in enumerate(sw_keys):
        col = i % 2
        row = i // 2
        sx = px0 + 10 + col * 162
        sy = py0 + 2 + row * 24
        rgb = nokia_theme_res.theme_color(theme, ckey)
        c565 = nokia_theme_res.rgb565_from_tuple(rgb)
        d.rounded_rectangle([sx, sy, sx + 22, sy + 18], radius=3, fill=rgb, outline=(70, 82, 98))
        d.text((sx + 28, sy + 2), f"{label} 0x{c565:04X}", fill=(210, 220, 232), font=fonts[10])

    # 55-slot strip (mod[0] sec[6])
    d.text((px0 + 10, py0 + 150), "mmi_res mod[0] sec[6] (55 slots @ 0x3411D8):", fill=(160, 172, 186), font=fonts[10])
    for i in range(55):
        c565 = struct.unpack_from("<I", res_bytes, 0x3411D8 + i * 8)[0]
        rgb = rgb565_to_rgb888(c565)
        sx = px0 + 10 + (i % 19) * 17
        sy = py0 + 166 + (i // 19) * 14
        d.rectangle([sx, sy, sx + 14, sy + 11], fill=rgb, outline=(52, 62, 76))

    # Top 6 contrast highlights
    d.text((px0 + 10, py0 + 214), "WCAG RGB565 Key Pairs:", fill=(0, 168, 255), font=fonts[11])
    sample_ids = [
        "ui_primary_on_bg",
        "ui_secondary_on_card",
        "ui_accent_on_focus",
        "ui_primary_on_blue_badge",
        "res_idle_time_on_wp0",
        "res_text_on_pubwin283",
    ]
    by_id = {r["id"]: r for r in results}
    for idx, rid in enumerate(sample_ids):
        r = by_id.get(rid)
        if not r:
            continue
        ry = py0 + 232 + idx * 16
        st_col = (34, 197, 94) if r["passed"] else (239, 68, 68)
        d.rectangle([px0 + 10, ry + 2, px0 + 20, ry + 12], fill=r["fg"], outline=(80, 90, 105))
        d.rectangle([px0 + 22, ry + 2, px0 + 32, ry + 12], fill=r["bg"], outline=(80, 90, 105))
        d.text((px0 + 38, ry), f"{rid[:24]:24s} {r['ratio']:5.2f}:1", fill=(226, 232, 240), font=fonts[10])
        d.text((px0 + 286, ry), "PASS" if r["passed"] else "FAIL", fill=st_col, font=fonts[10])

    # Panel 2: MainMenu 3x3 Live Decoded
    px1, py1 = draw_panel(1, 0, "2. MainMenu 3x3 (Live Decoded mod[1])")
    mm_im = Image.new("RGB", (240, 320), (18, 22, 28))
    md = ImageDraw.Draw(mm_im)
    bg3 = decode_res_sprite(extract_mod_slot(res_bytes, 1, 411)[3])
    sb = decode_res_sprite(extract_mod_slot(res_bytes, 1, 33)[3]).resize((240, 18))
    tb = decode_res_sprite(extract_mod_slot(res_bytes, 1, 36)[3])
    sk = decode_res_sprite(extract_mod_slot(res_bytes, 1, 345)[3]).resize((240, 32))
    ring = decode_res_sprite(extract_mod_slot(res_bytes, 1, 217)[3])
    mm_im.paste(bg3.convert("RGB"), (0, 0))
    mm_im.paste(sb, (0, 0), sb)
    mm_im.paste(tb, (0, 18), tb)
    md.text((88, 24), "Menu Principal (11)", fill=(255, 255, 255), font=fonts[15])
    mm_icons = [208, 212, 211, 192, 213, 199, 200, 194, 215, 189, 196]
    mm_lbls = ["Registro", "Contactos", "Mensajes", "Calendario", "Musica", "Perfiles",
               "Alarma", "Camara", "Ajustes", "Cal. Heb", "Zmanim"]
    for idx, sl in enumerate(mm_icons):
        col_i, row_i = idx % 3, idx // 3
        ix = 22 + col_i * 72
        iy = 52 + row_i * 58
        ic = decode_res_sprite(extract_mod_slot(res_bytes, 1, sl)[3]).resize((46, 46), Image.Resampling.LANCZOS)
        if idx == 10:
            ring46 = ring.resize((52, 52), Image.Resampling.LANCZOS)
            mm_im.paste(ring46, (ix - 3, iy - 3), ring46)
        mm_im.paste(ic, (ix, iy), ic)
        md.text((ix - 2, iy + 47), mm_lbls[idx][:9], fill=(255, 255, 255) if idx == 10 else (200, 212, 224), font=fonts[10])
    mm_im.paste(sk, (0, 288), sk)
    md.text((12, 294), "Elegir", fill=(255, 255, 255), font=fonts[14])
    md.text((194, 294), "Atras", fill=(255, 255, 255), font=fonts[14])
    mm_thumb = mm_im.resize((228, 304), Image.Resampling.LANCZOS)
    sheet.paste(mm_thumb, (px1 + 56, py1 + 10))

    # Panel 3: Boot Logo, 4 Wallpapers (mod[42]) & Clock Digits
    px2, py2 = draw_panel(2, 0, "3. Boot Logo, Wallpapers & Clock Digits")
    logo_off, logo_sz = struct.unpack_from("<II", res_bytes, 0x120)
    im_logo = decode_res_sprite(res_bytes[logo_off : logo_off + logo_sz]).convert("RGB")
    sheet.paste(im_logo.resize((120, 160), Image.Resampling.LANCZOS), (px2 + 12, py2 + 6))
    d.text((px2 + 16, py2 + 170), f"Boot BMP ({logo_sz}B)", fill=(160, 172, 186), font=fonts[10])

    # 4 wallpapers in 2x2 grid
    for wi in range(4):
        wp = decode_res_sprite(extract_mod_slot(res_bytes, 42, wi)[3]).convert("RGB")
        wx = px2 + 148 + (wi % 2) * 90
        wy = py2 + 6 + (wi // 2) * 96
        sheet.paste(wp.resize((78, 86), Image.Resampling.LANCZOS), (wx, wy))
        d.rectangle([wx, wy, wx + 77, wy + 85], outline=(44, 52, 64))
    d.text((px2 + 148, py2 + 196), "mod[42] 4 Wallpapers", fill=(160, 172, 186), font=fonts[10])

    # Clock digits 14:25 over wp[0] strip
    wp0 = decode_res_sprite(extract_mod_slot(res_bytes, 42, 0)[3]).convert("RGB").crop((0, 48, 240, 128))
    cx = 32
    for cslot, cw_d in ((121, 40), (124, 40), (130, 16), (122, 40), (125, 40)):
        dg = decode_res_sprite(extract_mod_slot(res_bytes, 1, cslot)[3])
        wp0.paste(dg, (cx, 12), dg)
        cx += cw_d
    sheet.paste(wp0.resize((312, 104), Image.Resampling.LANCZOS), (px2 + 14, py2 + 216))
    d.rectangle([px2 + 14, py2 + 216, px2 + 325, py2 + 319], outline=(44, 52, 64))

    # Panel 4: Popups, PubWin & Dialog Chrome
    px3, py3 = draw_panel(0, 1, "4. Popups, PubWin & Dialog Chrome")
    pub = decode_res_sprite(extract_mod_slot(res_bytes, 1, 283)[3]).resize((280, 106))
    sheet.paste(pub, (px3 + 30, py3 + 12), pub)
    d.text((px3 + 48, py3 + 28), "PubWin Alert (slot[283])", fill=(255, 255, 255), font=fonts[14])
    d.text((px3 + 48, py3 + 56), "Texto primario #FFFFFF sobre #1C222B", fill=(238, 242, 238), font=fonts[12])
    d.text((px3 + 48, py3 + 78), "Subtitulo / metadata #A0ACBA", fill=(160, 172, 186), font=fonts[11])

    pop = decode_res_sprite(extract_mod_slot(res_bytes, 1, 269)[3]).resize((160, 84))
    sheet.paste(pop, (px3 + 20, py3 + 132), pop)
    d.text((px3 + 34, py3 + 140), "PopMenu [269]", fill=(255, 255, 255), font=fonts[11])
    d.text((px3 + 34, py3 + 168), "Opcion 1", fill=(238, 242, 238), font=fonts[11])

    banner = decode_res_sprite(extract_mod_slot(res_bytes, 1, 387)[3]).resize((130, 44))
    sheet.paste(banner, (px3 + 194, py3 + 132), banner)
    d.text((px3 + 214, py3 + 146), "Pill [387]", fill=(255, 255, 255), font=fonts[11])

    sk_dn = decode_res_sprite(extract_mod_slot(res_bytes, 1, 378)[3]).resize((130, 30))
    sheet.paste(sk_dn, (px3 + 194, py3 + 186), sk_dn)
    d.text((px3 + 208, py3 + 194), "Softkey Down [378]", fill=(0, 168, 255), font=fonts[10])

    kl_bg = decode_res_sprite(extract_mod_slot(res_bytes, 1, 164)[3]).resize((300, 68))
    sheet.paste(kl_bg, (px3 + 20, py3 + 238), kl_bg)
    d.text((px3 + 42, py3 + 260), "Keylock Card [164]  14:25", fill=(238, 242, 246), font=fonts[14])

    # Panel 5: Lists, Radios/Checks & Calendar
    px4, py4 = draw_panel(1, 1, "5. Lists, Controls & Calendar (mod[24])")
    sel_bar = decode_res_sprite(extract_mod_slot(res_bytes, 1, 30)[3]).resize((308, 34))
    sheet.paste(sel_bar, (px4 + 16, py4 + 10), sel_bar)
    d.text((px4 + 28, py4 + 19), "Selected List Bar (slot[30] #0075F6)", fill=(255, 255, 255), font=fonts[13])

    d.text((px4 + 16, py4 + 58), "18x18 [156..161] & 24x24 [225..230]:", fill=(160, 172, 186), font=fonts[10])
    for idx, sl in enumerate(range(156, 162)):
        ic = decode_res_sprite(extract_mod_slot(res_bytes, 1, sl)[3])
        sheet.paste(ic, (px4 + 18 + idx * 34, py4 + 78), ic)
    for idx, sl in enumerate(range(225, 231)):
        ic = decode_res_sprite(extract_mod_slot(res_bytes, 1, sl)[3])
        sheet.paste(ic, (px4 + 18 + idx * 38, py4 + 108), ic)

    d.text((px4 + 16, py4 + 150), "Calendar Focus [4, 11] + Protected [10,12..15]:", fill=(160, 172, 186), font=fonts[10])
    cal4 = decode_res_sprite(extract_mod_slot(res_bytes, 24, 4)[3])
    cal11 = decode_res_sprite(extract_mod_slot(res_bytes, 24, 11)[3])
    cal10 = decode_res_sprite(extract_mod_slot(res_bytes, 24, 10)[3]).resize((48, 22))
    sheet.paste(cal4, (px4 + 22, py4 + 174), cal4)
    d.text((px4 + 31, py4 + 186), "03", fill=(255, 255, 255), font=fonts[12])
    sheet.paste(cal11, (px4 + 74, py4 + 172), cal11)
    d.text((px4 + 90, py4 + 186), "04", fill=(255, 255, 255), font=fonts[12])
    sheet.paste(cal10, (px4 + 140, py4 + 182), cal10)
    d.text((px4 + 146, py4 + 185), "Lun", fill=(0, 0, 0), font=fonts[11])
    d.text((px4 + 16, py4 + 236), "Note: mod[24] header slots stay Stock light", fill=(34, 197, 94), font=fonts[10])
    d.text((px4 + 16, py4 + 252), "so Stock black weekday text stays legible.", fill=(160, 172, 186), font=fonts[10])

    # Panel 6: StatusBar Glyphs & SMS V2 UI Tokens Preview
    px5, py5 = draw_panel(2, 1, "6. StatusBar Glyphs & SMS V2 UI Tokens")
    sb_bar = decode_res_sprite(extract_mod_slot(res_bytes, 1, 33)[3]).resize((312, 22))
    sheet.paste(sb_bar, (px5 + 14, py5 + 8), sb_bar)
    for i in range(6):
        sig = decode_res_sprite(extract_mod_slot(res_bytes, 1, 107 + i)[3])
        bat = decode_res_sprite(extract_mod_slot(res_bytes, 1, 52 + i)[3])
        sheet.paste(sig, (px5 + 18 + i * 30, py5 + 36), sig)
        sheet.paste(bat, (px5 + 18 + i * 30, py5 + 58), bat)
    for i, sl in enumerate((93, 97, 60, 102, 103)):
        bdg = decode_res_sprite(extract_mod_slot(res_bytes, 1, sl)[3])
        sheet.paste(bdg, (px5 + 214 + i * 22, py5 + 46), bdg)

    # Mini SMS V2 UI preview using exact C tokens
    c_bg = nokia_theme_res.theme_color(theme, "bg_dark")
    c_hdr = nokia_theme_res.theme_color(theme, "surface")
    c_rx = nokia_theme_res.theme_color(theme, "rx_bubble_bg")
    c_rxb = nokia_theme_res.theme_color(theme, "rx_bubble_border")
    c_tx = nokia_theme_res.theme_color(theme, "tx_bubble_bg")
    c_txb = nokia_theme_res.theme_color(theme, "tx_bubble_border")
    c_foc = nokia_theme_res.theme_color(theme, "focus_bg")
    c_acc = nokia_theme_res.theme_color(theme, "accent_bright")
    c_sec = nokia_theme_res.theme_color(theme, "text_secondary")
    c_ok = nokia_theme_res.theme_color(theme, "status_ok")
    c_warn = nokia_theme_res.theme_color(theme, "status_warning")

    ux, uy = px5 + 16, py5 + 88
    d.rounded_rectangle([ux, uy, ux + 308, uy + 230], radius=6, fill=c_bg, outline=(44, 52, 64))
    d.rectangle([ux + 1, uy + 1, ux + 307, uy + 28], fill=c_hdr)
    d.text((ux + 10, uy + 6), "Mama", fill=(255, 255, 255), font=fonts[13])
    d.rounded_rectangle([ux + 234, uy + 5, ux + 298, uy + 23], radius=4, fill=(0, 117, 246), outline=c_acc)
    d.text((ux + 248, uy + 7), "SIM 1", fill=(255, 255, 255), font=fonts[10])

    # RX Bubble
    d.rounded_rectangle([ux + 10, uy + 38, ux + 240, uy + 82], radius=5, fill=c_rx, outline=c_rxb)
    d.text((ux + 18, uy + 44), "Hola! Cuando llegas hoy?", fill=(255, 255, 255), font=fonts[12])
    d.text((ux + 18, uy + 64), "14:20  S1", fill=c_sec, font=fonts[10])

    # TX Bubble
    d.rounded_rectangle([ux + 68, uy + 92, ux + 298, uy + 138], radius=5, fill=c_tx, outline=c_txb)
    d.text((ux + 76, uy + 98), "Salgo en 15 min!", fill=(255, 255, 255), font=fonts[12])
    d.text((ux + 196, uy + 118), "14:22 S1 Entr", fill=c_ok, font=fonts[10])

    # Mode bar + compose box
    d.rounded_rectangle([ux + 10, uy + 150, ux + 68, uy + 166], radius=3, fill=c_foc, outline=c_acc)
    d.text((ux + 18, uy + 151), "#:Abc", fill=c_acc, font=fonts[10])
    d.text((ux + 226, uy + 151), "GSM 160/1", fill=c_warn, font=fonts[10])
    d.rounded_rectangle([ux + 10, uy + 170, ux + 298, uy + 198], radius=4, fill=c_rx, outline=c_acc)
    d.text((ux + 18, uy + 177), "Escribir mensaje...", fill=c_sec, font=fonts[11])
    d.rectangle([ux + 1, uy + 204, ux + 307, uy + 229], fill=c_hdr)
    d.text((ux + 10, uy + 209), "Opciones", fill=(238, 242, 246), font=fonts[11])
    d.text((ux + 128, uy + 209), "Plantilla", fill=c_acc, font=fonts[11])
    d.text((ux + 260, uy + 209), "Atras", fill=(238, 242, 246), font=fonts[11])

    out_path.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(out_path)
    return out_path


def main() -> int:
    ap = argparse.ArgumentParser(description="Validate theme_nokia.json WCAG/RGB565 contrast & render contact sheet.")
    ap.add_argument("--no-sheet", action="store_true", help="Skip generating out/preview_theme_sheet.png")
    ap.add_argument("--quiet", action="store_true", help="Only print summary and errors")
    args = ap.parse_args()

    ok, results, warnings = validate_theme_contrast(THEME_JSON_PATH, OUT_MMI_RES, STOCK_MMI_RES)
    if not args.quiet:
        for r in results:
            tag = "PASS" if r["passed"] else "FAIL"
            print(
                f"  [{tag}] {r['group']:7s} {r['id']:28s} "
                f"{_rgb_hex(r['fg'])} on {_rgb_hex(r['bg'])} -> {r['ratio']:5.2f}:1 "
                f"(min {r['min_ratio']:.1f}:1 {r['level']})"
            )
    for w in warnings:
        print(f"  [WARN] {w}")

    if not args.no_sheet and OUT_MMI_RES.is_file():
        theme = nokia_theme_res.load_theme(THEME_JSON_PATH)
        out_p = render_theme_contact_sheet(theme, OUT_MMI_RES.read_bytes(), results, SHEET_PATH)
        print(f"Generated contact sheet: {out_p}")

    passed_cnt = sum(1 for r in results if r["passed"])
    print(f"THEME CONTRAST: {passed_cnt}/{len(results)} pairs passed.")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
