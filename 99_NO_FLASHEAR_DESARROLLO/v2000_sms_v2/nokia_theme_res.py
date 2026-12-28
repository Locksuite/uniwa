"""Nokia S30+ (3210 4G) visual theme & asset generator for UNIWA V05 mmi_res_240X320.bin.

Purely visual redesign: patches the 55-entry theme color palette (mod[0] sec[6]),
rebuilds UI chrome, statusbar/title/softkey bars, list highlights, checkboxes/radios,
idle & keylock clock digits, main menu 3x3 icons, dark wallpapers (mod[42]),
and boot logo (logo) while keeping exact section/module offsets so V4 APNs, T1
Spanish strings, and total file size (11,598,348 B) stay invariant.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT_DIR = Path(__file__).resolve().parent
THEME_JSON_PATH = ROOT_DIR / "theme_nokia.json"
THEME_GEN_H_PATH = ROOT_DIR / "include" / "sms_v2_theme_gen.h"


def parse_hex_rgb(hex_str: str) -> tuple[int, int, int]:
    s = hex_str.strip().lstrip("#")
    if len(s) != 6:
        raise ValueError(f"Expected #RRGGBB hex color, got {hex_str!r}")
    return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16))


def parse_hex_rgb888(hex_str: str) -> int:
    r, g, b = parse_hex_rgb(hex_str)
    return (r << 16) | (g << 8) | b


def load_theme(path: Path = THEME_JSON_PATH) -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def theme_color(theme: dict, key: str) -> tuple[int, int, int]:
    colors = theme["colors"]
    if key not in colors:
        raise KeyError(f"Unknown semantic color key {key!r} in theme_nokia.json")
    return parse_hex_rgb(colors[key])


def rgb_to_rgb565(r: int, g: int, b: int) -> int:
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def rgb565_from_tuple(rgb: tuple[int, int, int]) -> int:
    return rgb_to_rgb565(rgb[0], rgb[1], rgb[2])


def get_fw_color_patch_565(theme: dict, patch_name: str) -> int:
    entry = theme["fw_color_patches"][patch_name]
    return rgb565_from_tuple(theme_color(theme, entry["color"]))


def render_c_theme_header(theme: dict) -> str:
    colors = theme["colors"]
    tokens_565 = theme["c_tokens"]["rgb565"]
    tokens_888 = theme["c_tokens"]["rgb888"]
    lines = [
        "/* AUTO-GENERATED from theme_nokia.json by nokia_theme_res.py -- DO NOT EDIT BY HAND */",
        "#ifndef SMS_V2_THEME_GEN_H",
        "#define SMS_V2_THEME_GEN_H",
        "",
        '#include "v2000_sdk_strict.h"',
        "",
        "/* RGB565 surface & stroke tokens */",
    ]
    for macro, sem_key in tokens_565.items():
        hex_str = colors[sem_key]
        c565 = rgb565_from_tuple(parse_hex_rgb(hex_str))
        lines.append(f"#define {macro}_RAW 0x{c565:04X}u /* {hex_str} ({sem_key}) */")
        lines.append(f"#define {macro} COLOR565_RAW({macro}_RAW)")
    lines.append("")
    lines.append("/* RGB888 text & semantic foreground tokens */")
    for macro, sem_key in tokens_888.items():
        hex_str = colors[sem_key]
        c888 = parse_hex_rgb888(hex_str)
        lines.append(f"#define {macro}_RAW 0x{c888:06X}u /* {hex_str} ({sem_key}) */")
        lines.append(f"#define {macro} COLOR888_RAW({macro}_RAW)")
    lines.extend(["", "#endif /* SMS_V2_THEME_GEN_H */", ""])
    return "\n".join(lines)


def generate_c_theme_header(
    theme_path: Path = THEME_JSON_PATH,
    out_path: Path = THEME_GEN_H_PATH,
) -> Path:
    theme = load_theme(theme_path)
    content = render_c_theme_header(theme)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    if not out_path.is_file() or out_path.read_text(encoding="utf-8") != content:
        out_path.write_text(content, encoding="utf-8", newline="\n")
    return out_path


THEME = load_theme()
_RADII = THEME["geometry"]["radii"]

# Nokia S30+ / 3210 4G Unified Palette (loaded from theme_nokia.json)
C_BG_DARK = theme_color(THEME, "bg_dark")
C_STATUSBAR_BG = theme_color(THEME, "statusbar_bg")
C_SURFACE = theme_color(THEME, "surface")
C_CARD = theme_color(THEME, "card")
C_CARD_HI = theme_color(THEME, "card_hi")
C_BORDER = theme_color(THEME, "border")
C_NOKIA_BLUE = theme_color(THEME, "accent_primary")
C_NOKIA_CYAN = theme_color(THEME, "accent_bright")
C_NOKIA_DEEP = theme_color(THEME, "focus_bg")
C_WHITE = theme_color(THEME, "text_primary")
C_OFFWHITE = theme_color(THEME, "text_offwhite_res")
C_MUTED = theme_color(THEME, "text_secondary")
C_GREEN = theme_color(THEME, "status_ok")
C_RED = theme_color(THEME, "status_error")
C_AMBER = theme_color(THEME, "status_warning")
C_PURPLE = theme_color(THEME, "media_purple")
C_TEAL = theme_color(THEME, "accent_teal")
C_KEYLOCK_CARD_BG = theme_color(THEME, "keylock_card_bg")
C_KEYLOCK_CARD_BORDER = theme_color(THEME, "keylock_card_border")
C_KEYLOCK_TIPS_BG = theme_color(THEME, "keylock_tips_bg")
C_SELECT_RING_FILL = theme_color(THEME, "select_ring_fill")
C_SIGNAL_INACTIVE = theme_color(THEME, "signal_inactive")
C_RADIO_DISABLED = theme_color(THEME, "radio_disabled")
C_RADIO_UNSELECTED = theme_color(THEME, "radio_unselected")
C_SCROLLBAR_INACTIVE = theme_color(THEME, "scrollbar_inactive")
C_BOOT_BG = theme_color(THEME, "boot_bg")
C_BOOT_BOX_BG = theme_color(THEME, "boot_box_bg")


# ==============================================================================
# Spreadtrum Image Encoders (ABMR / ABMP+sabm / BMP 0x1003 RLE16)
# ==============================================================================

def encode_bmp_1003(im: Image.Image) -> bytes:
    """Encode an opaque RGB/RGBA PIL image to Spreadtrum RLE16 BMP (comp=0x1003)."""
    im = im.convert("RGB")
    w, h = im.size
    px = im.load()
    rle = bytearray()
    # Bottom-up rows (standard positive height BMP as in slot[35], slot[36], logo)
    for y in range(h - 1, -1, -1):
        row = [rgb_to_rgb565(*px[x, y]) for x in range(w)]
        x = 0
        while x < w:
            # Check repeat run of >= 2 identical pixels
            run_v = row[x]
            rep = 1
            while x + rep < w and row[x + rep] == run_v and rep < 255:
                rep += 1
            if rep >= 2:
                rle.append(0)
                rle.append(rep)
                rle.extend(struct.pack("<H", run_v))
                x += rep
            else:
                # Literal run until next >=2 repeat or 255 limit
                lit_start = x
                lit = 0
                while x + lit < w and lit < 255:
                    if x + lit + 2 <= w and row[x + lit] == row[x + lit + 1]:
                        # Peek if >= 3 repeat or worthwhile break (save >= 2B if >=2 after lit)
                        break
                    lit += 1
                if lit == 0:
                    lit = 1
                rle.append(lit)
                rle.append(0)
                for k in range(lit):
                    rle.extend(struct.pack("<H", row[lit_start + k]))
                x += lit
        rle.extend(b"\x00\x00")
    doff = 66  # 14 file hdr + 40 info hdr + 12 RGB565 bitfields (matches Stock 0x42!)
    file_sz = doff + len(rle)
    hdr = struct.pack(
        "<2sIHHI IiiHHIIiiII 3I",
        b"BM", file_sz, 0, 0, doff,
        40, w, h, 1, 16, 0x1003, len(rle), 2834, 2834, 0, 0,
        0xF800, 0x07E0, 0x001F,
    )
    return hdr + bytes(rle)


def encode_abmr(im: Image.Image, alpha_thresh: int = 24, max_colors: int = 192) -> bytes:
    """Encode RGBA PIL image to Spreadtrum ABMR format (matched to V05 mod[0] spec).

    Pixels with alpha < alpha_thresh become transparent (skip runs); remaining colors are
    encoded with crisp pre-blended opaque palette (n2=0) when max_colors<=254, ensuring
    exact 100% decoder compatibility and compact file size.
    """
    im = im.convert("RGBA")
    w, h = im.size
    # Quantize RGB palette cleanly preserving transparency mask
    mask = [[im.getpixel((x, y))[3] >= alpha_thresh for x in range(w)] for y in range(h)]
    rgb_only = im.convert("RGB")
    q = rgb_only.quantize(colors=max_colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert("RGB")
    px = q.load()

    grid = []
    c2idx: dict[int, int] = {}
    palette: list[int] = []
    for y in range(h):
        row_idx = []
        for x in range(w):
            if not mask[y][x]:
                row_idx.append(0)
            else:
                c565 = rgb_to_rgb565(*px[x, y])
                if c565 not in c2idx:
                    c2idx[c565] = len(palette) + 1
                    palette.append(c565)
                row_idx.append(c2idx[c565])
        grid.append(row_idx)

    # Guarantee >= 2 palette entries if fully transparent or single color so bpp>=1 & standard decoding!
    if len(palette) == 0:
        palette.append(0x0000)
    if len(palette) == 1:
        # Ensure normal multi-index pixel stream (pal_cnt >= 2 -> n1=3) avoids special solid-1-color edge mode
        palette.append(palette[0] ^ 0x0001 if palette[0] != 0xFFFF else 0xFFFE)

    n1 = len(palette) + 1
    n2 = 0
    pal_cnt = len(palette)
    bpp = max(1, pal_cnt.bit_length())

    spans = bytearray()
    bit_buf = bytearray()
    bitpos = 0

    def push_bits(val: int) -> None:
        nonlocal bitpos
        for b in range(bpp):
            bi = bitpos >> 3
            while len(bit_buf) <= bi:
                bit_buf.append(0)
            if (val >> b) & 1:
                bit_buf[bi] |= (1 << (bitpos & 7))
            bitpos += 1

    for y in range(h):
        row = grid[y]
        x = 0
        while x < w:
            # Check repeat run of length >= 2 (or transparent run of >= 1!)
            ci0 = row[x]
            rep = 1
            while x + rep < w and row[x + rep] == ci0 and rep < 255:
                rep += 1
            if ci0 == 0 or rep >= 3:
                spans.append(0)
                spans.append(rep)
                push_bits(ci0)
                x += rep
            else:
                # Collect literals until transparent or repeat >= 3
                lit_start = x
                lit = 0
                while x + lit < w and lit < 255:
                    cur = row[x + lit]
                    if cur == 0:
                        break
                    # Look ahead for run >= 3
                    if x + lit + 3 <= w and row[x + lit] == row[x + lit + 1] == row[x + lit + 2]:
                        break
                    lit += 1
                if lit == 0:
                    lit = 1
                x += lit
                # Optionally attach trailing repeat run if adjacent & beneficial
                run_c = 0
                run_ci = 0
                if x < w and (row[x] == 0 or (x + 2 <= w and row[x] == row[x + 1])):
                    run_ci = row[x]
                    run_c = 1
                    while x + run_c < w and row[x + run_c] == run_ci and run_c < 255:
                        run_c += 1
                    x += run_c
                spans.append(lit)
                spans.append(run_c)
                for k in range(lit):
                    push_bits(row[lit_start + k])
                if run_c > 0:
                    push_bits(run_ci)
        spans.extend(b"\x00\x00")

    hdr = bytearray()
    hdr.extend(b"ABMR")
    hdr.extend(struct.pack(">HHHH", w, h, n1, n2))
    hdr.extend(b"\x00\x00\x00\x00")
    for c565 in palette:
        hdr.extend(struct.pack(">H", c565))
    # n2 == 0 => len(hdr) is even, no 1-byte pad needed!
    assert (len(hdr) % 2) == 0
    hdr.extend(struct.pack("<I", len(spans)))
    hdr.extend(spans)
    hdr.extend(bit_buf)
    if len(hdr) % 2 != 0:
        hdr.append(0)
    return bytes(hdr)


def encode_sabm_abmr(im: Image.Image, sabm_flag: int = 8, max_colors: int = 128) -> bytes:
    """Wrap an ABMR stream with the 12-byte sabm sprite header."""
    w, h = im.size
    abmr = encode_abmr(im, alpha_thresh=16, max_colors=max_colors)
    return struct.pack(">4sBBBBHH", b"sabm", sabm_flag, 1, 1, 0, w, h) + abmr


def encode_sabm_solid_1xh(h: int, rgb: tuple[int, int, int], sabm_flag: int = 2) -> bytes:
    """Exact 1bpp solid-color 1xH sabm+ABMP sprite (matches slot[33]/slot[345]/slot[30])."""
    c565 = rgb565_from_tuple(rgb)
    # Match exact V05 slot[345] & slot[30] format: 1xH ABMP n1=2 n2=0 c565 + all 1s
    nbytes = (h + 7) // 8
    # Keep even halfword count when matching V05 slot[33]/[345]/[30]
    if nbytes % 2 != 0:
        nbytes += 1
    rem = h % 8
    pix = bytearray([0xFF] * ((h // 8)))
    if h % 8 != 0:
        pix.append((1 << rem) - 1)
    while len(pix) < nbytes:
        pix.append(0)
    abmp = struct.pack(">4sHHHH4sH", b"ABMP", 1, h, 2, 0, b"\x00\x00\x00\x00", c565) + bytes(pix)
    return struct.pack(">4sBBBBHH", b"sabm", sabm_flag, 1, 1, 0, 1, h) + abmp


# ==============================================================================
# High-Resolution Vector Graphics Renderers (4x Supersampled -> Crisp Nokia S30+)
# ==============================================================================

def _ss_new(w: int, h: int, bg=(0, 0, 0, 0), s: int = 4):
    im = Image.new("RGBA", (w * s, h * s), bg)
    return im, ImageDraw.Draw(im), s


def _ss_finish(im: Image.Image, w: int, h: int, preblend_bg: tuple[int, int, int] | None = None) -> Image.Image:
    small = im.resize((w, h), Image.Resampling.LANCZOS)
    if preblend_bg is None:
        return small
    px = small.load()
    br, bg_g, bb = preblend_bg
    for y in range(h):
        for x in range(w):
            r, g, b, a = px[x, y]
            if a < 48:
                px[x, y] = (0, 0, 0, 0)
            elif a < 255:
                rr = (r * a + br * (255 - a)) // 255
                gg = (g * a + bg_g * (255 - a)) // 255
                bb_v = (b * a + bb * (255 - a)) // 255
                px[x, y] = (rr, gg, bb_v, 255)
    return small


def make_theme_bg() -> Image.Image:
    """240x320 dark Nokia obsidian background with ultra-subtle top-left navy glow."""
    im = Image.new("RGB", (240, 320), C_BG_DARK)
    px = im.load()
    for y in range(320):
        # Smooth subtle vertical charcoal-navy tone, easy to compress in RLE/ABMR
        t = y / 319.0
        r = int(16 + 4 * (1.0 - t)) & ~7
        g = int(20 + 6 * (1.0 - t)) & ~3
        b = int(28 + 8 * (1.0 - t)) & ~7
        for x in range(240):
            px[x, y] = (r, g, b)
    return im


def make_title_bar() -> Image.Image:
    """240x32 clean dark Nokia S30+ header bar with 1px slate bottom divider."""
    im = Image.new("RGB", (240, 32), C_SURFACE)
    d = ImageDraw.Draw(im)
    d.line([(0, 31), (239, 31)], fill=C_BORDER)
    return im


def make_softkey_down_1xh(h: int = 31) -> Image.Image:
    im = Image.new("RGBA", (1, h), C_NOKIA_BLUE + (255,))
    return im


def make_pubwin_card() -> Image.Image:
    """33x65 rounded dark popup card (9-sliceable sprite for Alert/Wait/Query)."""
    im, d, s = _ss_new(33, 65, (0, 0, 0, 0))
    rad = _RADII["pubwin_card"] * s
    d.rounded_rectangle([1 * s, 1 * s, 32 * s - 1, 64 * s - 1], radius=rad,
                        fill=C_CARD + (255,), outline=C_NOKIA_BLUE + (255,), width=int(1.2 * s))
    return _ss_finish(im, 33, 65, C_BG_DARK)


def make_popwin_card_wh(w: int, h: int, fill_c=C_CARD, edge_c=C_NOKIA_BLUE, top_bar: bool = False) -> Image.Image:
    """Custom WxH dark Nokia rounded 9-slice popup/dialog/button card."""
    im, d, s = _ss_new(w, h, (0, 0, 0, 0))
    rad = max(2, min(w, h) // 6) * s
    d.rounded_rectangle([1 * s, 1 * s, (w - 1) * s - 1, (h - 1) * s - 1], radius=rad,
                        fill=fill_c + (255,), outline=edge_c + (255,), width=s)
    if top_bar and h >= 40:
        d.line([4 * s, 26 * s, (w - 4) * s, 26 * s], fill=C_BORDER + (255,), width=s)
    return _ss_finish(im, w, h, C_BG_DARK)


def make_solid_abmr_wh(w: int, h: int, fill_c: tuple[int, int, int], edge_c: tuple[int, int, int] | None = None) -> Image.Image:
    im = Image.new("RGBA", (w, h), fill_c + (255,))
    if edge_c is not None and w >= 4 and h >= 4:
        d = ImageDraw.Draw(im)
        d.rectangle([0, 0, w - 1, h - 1], outline=edge_c + (255,))
    return im


def make_banner_pill(w: int = 120, h: int = 40) -> Image.Image:
    """Sleek Nokia Blue / Dark Card horizontal badge pill (slot[387])."""
    im, d, s = _ss_new(w, h, (0, 0, 0, 0))
    rad = _RADII["banner_pill"] * s
    d.rounded_rectangle([1 * s, 1 * s, (w - 1) * s - 1, (h - 1) * s - 1], radius=rad,
                        fill=C_CARD + (255,), outline=C_NOKIA_BLUE + (255,), width=int(1.5 * s))
    return _ss_finish(im, w, h, C_BG_DARK)


def make_keylock_time_bg() -> Image.Image:
    """240x69 dark glass Nokia lockscreen clock banner."""
    im, d, s = _ss_new(240, 69, (0, 0, 0, 0))
    rad = _RADII["keylock_time_bg"] * s
    d.rounded_rectangle([12 * s, 2 * s, 228 * s, 66 * s], radius=rad,
                        fill=C_KEYLOCK_CARD_BG + (255,), outline=C_KEYLOCK_CARD_BORDER + (255,), width=s)
    return _ss_finish(im, 240, 69, C_BG_DARK)


def make_keylock_tips_bg() -> Image.Image:
    """30x36 sleek pill badge background for lock notifications."""
    im, d, s = _ss_new(30, 36, (0, 0, 0, 0))
    rad = _RADII["keylock_tips_bg"] * s
    d.rounded_rectangle([1 * s, 2 * s, 28 * s, 33 * s], radius=rad,
                        fill=C_KEYLOCK_TIPS_BG + (255,), outline=C_NOKIA_BLUE + (255,), width=s)
    return _ss_finish(im, 30, 36, C_BG_DARK)


def make_mainmenu_text_bg() -> Image.Image:
    """36x13 active text pill backdrop in MainMenu."""
    im, d, s = _ss_new(36, 13, (0, 0, 0, 0))
    rad = _RADII["mainmenu_text_bg"] * s
    d.rounded_rectangle([0, 0, 36 * s - 1, 13 * s - 1], radius=rad, fill=C_SURFACE + (255,))
    return _ss_finish(im, 36, 13, C_BG_DARK)


def make_mainmenu_select_ring(w: int = 60, h: int = 60) -> Image.Image:
    """Nokia S30+ glowing rounded-squircle focus selector (drawn behind focused icon)."""
    im, d, s = _ss_new(w, h, (0, 0, 0, 0))
    pad = 2 * s
    rad = _RADII["mainmenu_select_ring"] * s
    d.rounded_rectangle([pad, pad, w * s - pad - 1, h * s - pad - 1],
                        radius=rad, fill=C_SELECT_RING_FILL + (255,),
                        outline=C_NOKIA_CYAN + (255,), width=int(2.2 * s))
    return _ss_finish(im, w, h, C_BG_DARK)


def make_battery_icon(level: int) -> Image.Image:
    """25x16 crisp minimalist Nokia battery icon (level 1..6; 1=low/empty, 6=full)."""
    im, d, s = _ss_new(25, 16, (0, 0, 0, 0))
    # Outer battery shell x=2..20, y=3..12, terminal nub x=21..22, y=6..9
    d.rounded_rectangle([2 * s, 3 * s, 21 * s, 13 * s], radius=2 * s,
                        fill=None, outline=C_WHITE + (255,), width=int(1.4 * s))
    d.rectangle([21 * s, 6 * s, 23 * s, 10 * s], fill=C_WHITE + (255,))
    fill_col = C_RED if level <= 1 else (C_GREEN if level >= 5 else C_WHITE)
    bars = max(0, min(5, level - 1))
    if level == 1:
        # 1 thin red sliver for low battery
        d.rectangle([4 * s, 5 * s, 7 * s, 11 * s], fill=C_RED + (255,))
    else:
        max_w = 14
        fill_w = max(3, (max_w * level) // 6)
        d.rectangle([4 * s, 5 * s, (4 + fill_w) * s, 11 * s], fill=fill_col + (255,))
    return _ss_finish(im, 25, 16, C_STATUSBAR_BG)


def make_signal_icon(level: int) -> Image.Image:
    """27x16 crisp minimalist Nokia signal bars (level 1..6; 1=no signal, 6=5 full bars)."""
    im, d, s = _ss_new(27, 16, (0, 0, 0, 0))
    active = level - 1  # 0..5 bars
    heights = [4, 6, 8, 10, 12]
    for i in range(5):
        bx = (2 + i * 5) * s
        bh = heights[i] * s
        by0 = 14 * s - bh
        col = C_WHITE if i < active else C_SIGNAL_INACTIVE
        d.rounded_rectangle([bx, by0, bx + 3 * s, 14 * s], radius=s, fill=col + (255,))
    if active == 0:
        # Clean red X on left
        d.line([2 * s, 3 * s, 7 * s, 8 * s], fill=C_RED + (255,), width=int(1.6 * s))
        d.line([7 * s, 3 * s, 2 * s, 8 * s], fill=C_RED + (255,), width=int(1.6 * s))
    return _ss_finish(im, 27, 16, C_STATUSBAR_BG)


def make_statusbar_badge(kind: str, w: int, h: int) -> Image.Image:
    """Small 14..17 x 16 statusbar glyphs in Nokia white/blue."""
    im, d, s = _ss_new(w, h, (0, 0, 0, 0))
    cx, cy = (w * s) // 2, (h * s) // 2
    if kind == "msg":
        d.rounded_rectangle([2 * s, 3 * s, (w - 2) * s, (h - 3) * s], radius=2 * s,
                            fill=C_NOKIA_CYAN + (255,))
        d.line([3 * s, 4 * s, cx, cy + s, (w - 3) * s, 4 * s], fill=C_SURFACE + (255,), width=int(1.5 * s))
    elif kind == "missed":
        d.line([3 * s, 11 * s, 7 * s, 5 * s, 11 * s, 9 * s], fill=C_RED + (255,), width=int(1.8 * s))
        d.line([7 * s, 5 * s, 4 * s, 5 * s], fill=C_RED + (255,), width=int(1.5 * s))
        d.line([7 * s, 5 * s, 7 * s, 8 * s], fill=C_RED + (255,), width=int(1.5 * s))
    elif kind == "alarm":
        r = 5 * s
        d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=C_WHITE + (255,), width=int(1.4 * s))
        d.line([cx, cy - 3 * s, cx, cy, cx + 3 * s, cy], fill=C_WHITE + (255,), width=int(1.3 * s))
    elif kind == "silent":
        d.polygon([4 * s, cy - 2 * s, 8 * s, cy - 2 * s, 12 * s, 3 * s, 12 * s, (h - 3) * s, 8 * s, cy + 2 * s, 4 * s, cy + 2 * s],
                  fill=C_WHITE + (255,))
        d.line([2 * s, 2 * s, (w - 2) * s, (h - 2) * s], fill=C_RED + (255,), width=int(1.6 * s))
    elif kind == "vibra":
        d.rounded_rectangle([5 * s, 3 * s, 11 * s, 13 * s], radius=s, fill=C_WHITE + (255,))
        d.line([2 * s, 5 * s, 3 * s, 8 * s, 2 * s, 11 * s], fill=C_NOKIA_CYAN + (255,), width=int(1.4 * s))
        d.line([14 * s, 5 * s, 13 * s, 8 * s, 14 * s, 11 * s], fill=C_NOKIA_CYAN + (255,), width=int(1.4 * s))
    return _ss_finish(im, w, h, C_STATUSBAR_BG)


def make_radio_check_icon(kind: str, selected: bool, size: int = 24, disabled: bool = False) -> Image.Image:
    """Modern Nokia Blue rounded checkbox / radio button (18x18 or 24x24)."""
    im, d, s = _ss_new(size, size, (0, 0, 0, 0))
    m = max(2, size // 6) * s
    x0, y0, x1, y1 = m, m, size * s - m, size * s - m
    col = C_RADIO_DISABLED if disabled else (C_NOKIA_BLUE if selected else C_RADIO_UNSELECTED)
    if kind == "radio":
        d.ellipse([x0, y0, x1, y1], fill=None, outline=col + (255,), width=int(1.8 * s))
        if selected:
            im_r = (x1 - x0) // 4
            cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
            d.ellipse([cx - im_r, cy - im_r, cx + im_r, cy + im_r], fill=col + (255,))
    else:
        rr = max(2, size // 6) * s
        if selected:
            d.rounded_rectangle([x0, y0, x1, y1], radius=rr, fill=col + (255,))
            # Clean crisp white check
            cx, cy = (x0 + x1) // 2, (y0 + y1) // 2
            d.line([x0 + 3 * s, cy, cx - 1 * s, y1 - 3 * s, x1 - 3 * s, y0 + 4 * s],
                   fill=C_WHITE + (255,), width=int(2.0 * s), joint="curve")
        else:
            d.rounded_rectangle([x0, y0, x1, y1], radius=rr, fill=None,
                                outline=col + (255,), width=int(1.6 * s))
    return _ss_finish(im, size, size, C_BG_DARK)


def _draw_squircle_base(d: ImageDraw.ImageDraw, size: int, s: int, top_col, bot_col, pad_px: int = 7):
    x0, y0 = pad_px * s, pad_px * s
    x1, y1 = (size - pad_px) * s, (size - pad_px) * s
    # Vertical smooth gradient inside rounded rect
    rad = int((size - 2 * pad_px) * 0.27 * s)
    d.rounded_rectangle([x0, y0, x1, y1], radius=rad, fill=top_col + (255,))
    # Subtle highlight top rim
    d.rounded_rectangle([x0, y0, x1, y1], radius=rad, fill=None,
                        outline=tuple(min(255, c + 30) for c in top_col) + (255,), width=s)
    return x0, y0, x1, y1


def make_mainmenu_icon(kind: str, size: int = 60) -> Image.Image:
    """Authentic Nokia 3210 4G vibrant squircle MainMenu icons."""
    im, d, s = _ss_new(size, size, (0, 0, 0, 0))
    cx = cy = (size * s) // 2
    pad = 7 if size >= 56 else 5
    u = (size - 2 * pad) * s  # inner width scaled

    themes = {
        k: (parse_hex_rgb(v["top"]), parse_hex_rgb(v["bottom"]))
        for k, v in THEME["mainmenu_icons"]["themes"].items()
    }
    tc, bc = themes.get(kind, themes["DEFAULT"])
    x0, y0, x1, y1 = _draw_squircle_base(d, size, s, tc, bc, pad)
    w_glyph = int(u * 0.52)
    r_w = max(2, int(size * 0.045 * s))

    if kind == "MESSAGE":
        # Rounded chat speech bubble + 2 crisp lines
        bw, bh = int(u * 0.56), int(u * 0.42)
        bx0, by0 = cx - bw // 2, cy - bh // 2 - 2 * s
        d.rounded_rectangle([bx0, by0, bx0 + bw, by0 + bh], radius=5 * s, fill=C_WHITE + (255,))
        d.polygon([bx0 + 5 * s, by0 + bh - 1, bx0 + 5 * s, by0 + bh + 6 * s, bx0 + 13 * s, by0 + bh - 1],
                  fill=C_WHITE + (255,))
        d.line([bx0 + 5 * s, by0 + bh // 3 + s, bx0 + bw - 5 * s, by0 + bh // 3 + s], fill=tc + (255,), width=r_w)
        d.line([bx0 + 5 * s, by0 + (bh * 2) // 3, bx0 + bw - 9 * s, by0 + (bh * 2) // 3], fill=tc + (255,), width=r_w)
    elif kind == "PB":
        # User head + shoulders inside clean contact silhouette
        hr = int(u * 0.14)
        d.ellipse([cx - hr, cy - int(u * 0.25), cx + hr, cy - int(u * 0.25) + 2 * hr], fill=C_WHITE + (255,))
        d.pieslice([cx - int(u * 0.27), cy + 1 * s, cx + int(u * 0.27), cy + int(u * 0.48)],
                   start=180, end=360, fill=C_WHITE + (255,))
    elif kind == "CL":
        # Clean handset receiver + small list lines
        d.arc([cx - int(u * 0.28), cy - int(u * 0.22), cx + int(u * 0.14), cy + int(u * 0.26)],
              start=135, end=315, fill=C_WHITE + (255,), width=int(4.5 * s))
        for k in range(3):
            yy = cy - int(u * 0.18) + k * int(u * 0.14)
            d.line([cx + 4 * s, yy, cx + int(u * 0.26), yy], fill=C_WHITE + (255,), width=r_w)
    elif kind == "SET":
        # Crisp vector gear: outer spokes + ring + center hole
        r_out = int(u * 0.30)
        r_mid = int(u * 0.21)
        r_in = int(u * 0.10)
        for deg in range(0, 360, 45):
            ang = math.radians(deg)
            tx = cx + int(math.cos(ang) * r_out)
            ty = cy + int(math.sin(ang) * r_out)
            d.line([cx, cy, tx, ty], fill=C_WHITE + (255,), width=int(4.8 * s))
        d.ellipse([cx - r_mid, cy - r_mid, cx + r_mid, cy + r_mid], fill=C_WHITE + (255,))
        d.ellipse([cx - r_in, cy - r_in, cx + r_in, cy + r_in], fill=tc + (255,))
    elif kind == "CALENDAR":
        cw, ch = int(u * 0.56), int(u * 0.52)
        cx0, cy0 = cx - cw // 2, cy - ch // 2 + 1 * s
        d.rounded_rectangle([cx0, cy0, cx0 + cw, cy0 + ch], radius=4 * s, fill=C_WHITE + (255,))
        d.rounded_rectangle([cx0, cy0, cx0 + cw, cy0 + int(ch * 0.30)], radius=4 * s, fill=(195, 224, 255, 255))
        # Calendar grid dots
        for r_i in range(2):
            for c_i in range(3):
                dx = cx0 + int(cw * (0.22 + c_i * 0.28))
                dy = cy0 + int(ch * (0.50 + r_i * 0.24))
                rr = max(2, int(2.2 * s))
                d.ellipse([dx - rr, dy - rr, dx + rr, dy + rr], fill=tc + (255,))
    elif kind == "ALARM":
        r = int(u * 0.25)
        d.ellipse([cx - r, cy - r + 2 * s, cx + r, cy + r + 2 * s],
                  fill=None, outline=C_WHITE + (255,), width=int(2.8 * s))
        d.line([cx, cy - int(r * 0.55) + 2 * s, cx, cy + 2 * s, cx + int(r * 0.5), cy + 2 * s],
               fill=C_WHITE + (255,), width=r_w)
        # Top bell ears
        d.line([cx - r, cy - r + 3 * s, cx - int(r * 0.5), cy - r - 2 * s], fill=C_WHITE + (255,), width=r_w)
        d.line([cx + r, cy - r + 3 * s, cx + int(r * 0.5), cy - r - 2 * s], fill=C_WHITE + (255,), width=r_w)
    elif kind in ("PLAYER", "AUDIO"):
        # Clean rounded Play triangle or music note
        pr = int(u * 0.22)
        d.polygon([cx - pr // 2 - 2 * s, cy - pr, cx + pr, cy, cx - pr // 2 - 2 * s, cy + pr],
                  fill=C_WHITE + (255,))
    elif kind == "TOOLS":
        # Toolbox / folder + wrench bar
        bw, bh = int(u * 0.56), int(u * 0.44)
        bx0, by0 = cx - bw // 2, cy - bh // 2 + 2 * s
        d.rounded_rectangle([bx0, by0, bx0 + bw, by0 + bh], radius=4 * s, fill=C_WHITE + (255,))
        d.rounded_rectangle([cx - bw // 4, by0 - 5 * s, cx + bw // 4, by0 + 2 * s],
                            radius=2 * s, fill=None, outline=C_WHITE + (255,), width=r_w)
        d.line([bx0 + 3 * s, cy + 2 * s, bx0 + bw - 3 * s, cy + 2 * s], fill=tc + (255,), width=r_w)
    elif kind == "ENV":
        # Equalizer / sound profile bars
        heights = [0.24, 0.48, 0.34, 0.54]
        for i, hf in enumerate(heights):
            bx = cx - int(u * 0.22) + i * int(u * 0.14)
            hh = int(u * hf * 0.5)
            d.rounded_rectangle([bx - int(2 * s), cy - hh, bx + int(2 * s), cy + hh], radius=2 * s, fill=C_WHITE + (255,))
    elif kind == "CALC":
        cw, ch = int(u * 0.48), int(u * 0.56)
        cx0, cy0 = cx - cw // 2, cy - ch // 2
        d.rounded_rectangle([cx0, cy0, cx0 + cw, cy0 + ch], radius=4 * s, fill=C_WHITE + (255,))
        d.rectangle([cx0 + 4 * s, cy0 + 4 * s, cx0 + cw - 4 * s, cy0 + int(ch * 0.32)], fill=tc + (255,))
        for r_i in range(2):
            for c_i in range(2):
                dx = cx0 + int(cw * (0.30 + c_i * 0.40))
                dy = cy0 + int(ch * (0.55 + r_i * 0.24))
                d.ellipse([dx - 3 * s, dy - 3 * s, dx + 3 * s, dy + 3 * s], fill=tc + (255,))
    elif kind == "CAM":
        bw, bh = int(u * 0.56), int(u * 0.40)
        bx0, by0 = cx - bw // 2, cy - bh // 2 + 2 * s
        d.rounded_rectangle([bx0, by0, bx0 + bw, by0 + bh], radius=4 * s, fill=C_WHITE + (255,))
        d.ellipse([cx - int(u * 0.12), cy - int(u * 0.10), cx + int(u * 0.12), cy + int(u * 0.14)],
                  fill=tc + (255,))
    elif kind == "PIC":
        bw, bh = int(u * 0.56), int(u * 0.44)
        bx0, by0 = cx - bw // 2, cy - bh // 2
        d.rounded_rectangle([bx0, by0, bx0 + bw, by0 + bh], radius=4 * s, fill=C_WHITE + (255,))
        d.polygon([bx0 + 4 * s, by0 + bh - 3 * s, cx - 2 * s, by0 + 9 * s, bx0 + bw - 4 * s, by0 + bh - 3 * s],
                  fill=tc + (255,))
    elif kind == "HEBCAL":
        # Rounded calendar frame with white Magen David inside
        cw, ch = int(u * 0.58), int(u * 0.54)
        x0, y0 = cx - cw // 2, cy - ch // 2 + 1 * s
        d.rounded_rectangle([x0, y0, x0 + cw, y0 + ch], radius=5 * s, outline=C_WHITE + (255,), width=r_w)
        # Top binding tabs + divider bar
        d.line([x0 + 3 * s, y0 + int(ch * 0.25), x0 + cw - 3 * s, y0 + int(ch * 0.25)],
               fill=C_WHITE + (255,), width=r_w)
        for tx in (x0 + int(cw * 0.30), x0 + int(cw * 0.70)):
            d.line([tx, y0 - 4 * s, tx, y0 + 4 * s], fill=C_WHITE + (255,), width=max(2, r_w))
        # White Magen David centered in lower calendar body
        my = y0 + int(ch * 0.62)
        mr = int(u * 0.16)
        dy_t = int(mr * 0.52)
        dx_t = int(mr * 0.88)
        tri_up = [(cx, my - mr), (cx - dx_t, my + dy_t), (cx + dx_t, my + dy_t)]
        tri_dn = [(cx, my + mr), (cx - dx_t, my - dy_t), (cx + dx_t, my - dy_t)]
        d.polygon(tri_up, outline=C_WHITE + (255,), width=max(2, int(2.0 * s)))
        d.polygon(tri_dn, outline=C_WHITE + (255,), width=max(2, int(2.0 * s)))
    elif kind == "ZMANIM":
        # Rising golden sun with crisp rays over curved horizon + subtle time arc
        import math
        sun_y = cy + int(u * 0.05)
        sr = int(u * 0.15)
        hy = cy + int(u * 0.11)
        # Rays (5 upper rays)
        for ang_deg in (-65, -32, 0, 32, 65):
            rad = math.radians(ang_deg - 90)
            r0 = sr + int(3.5 * s)
            r1 = sr + int(9.5 * s)
            x1 = cx + int(round(math.cos(rad) * r0))
            y1 = sun_y + int(round(math.sin(rad) * r0))
            x2 = cx + int(round(math.cos(rad) * r1))
            y2 = sun_y + int(round(math.sin(rad) * r1))
            d.line([x1, y1, x2, y2], fill=(255, 224, 128, 255), width=max(2, int(2.2 * s)))
        # Half-sun disc (filled gold/white) clipped above horizon
        d.pieslice([cx - sr, sun_y - sr, cx + sr, sun_y + sr], 180, 360, fill=C_WHITE + (255,))
        # Horizon line + lower water/time bars
        hx = int(u * 0.30)
        d.line([cx - hx, hy, cx + hx, hy], fill=C_WHITE + (255,), width=r_w)
        d.line([cx - int(u * 0.21), hy + int(7 * s), cx + int(u * 0.21), hy + int(7 * s)],
               fill=(208, 245, 240, 255), width=max(2, int(2.0 * s)))
        d.line([cx - int(u * 0.12), hy + int(13 * s), cx + int(u * 0.12), hy + int(13 * s)],
               fill=(170, 232, 224, 255), width=max(2, int(2.0 * s)))
    elif kind == "READER":
        # Open book with two crisp white pages, spine crease, and text lines
        bw = int(u * 0.62)
        bh = int(u * 0.46)
        bx0, by0 = cx - bw // 2, cy - bh // 2 + 1 * s
        gap = max(2, int(1.5 * s))
        # Left page
        d.rounded_rectangle([bx0, by0, cx - gap, by0 + bh], radius=3 * s, fill=C_WHITE + (255,))
        # Right page
        d.rounded_rectangle([cx + gap, by0, bx0 + bw, by0 + bh], radius=3 * s, fill=C_WHITE + (255,))
        # Center spine strip
        d.line([cx, by0 + 2 * s, cx, by0 + bh + 1 * s], fill=C_WHITE + (255,), width=max(2, int(2.2 * s)))
        # Subtle text lines on both pages
        for li in range(3):
            ly = by0 + int(bh * (0.28 + li * 0.24))
            d.line([bx0 + 3 * s, ly, cx - gap - 3 * s, ly], fill=tc + (255,), width=max(2, int(1.8 * s)))
            d.line([cx + gap + 3 * s, ly, bx0 + bw - 3 * s, ly], fill=tc + (255,), width=max(2, int(1.8 * s)))
    elif kind == "GAMES":
        # Classic rounded gamepad silhouette with D-pad and two action buttons
        gw = int(u * 0.66)
        gh = int(u * 0.42)
        gx0, gy0 = cx - gw // 2, cy - gh // 2 + 1 * s
        d.rounded_rectangle([gx0, gy0, gx0 + gw, gy0 + gh], radius=int(gh * 0.48), fill=C_WHITE + (255,))
        # Left D-pad cross
        dx, dy = gx0 + int(gw * 0.29), cy + 1 * s
        arm = int(u * 0.085)
        dw = max(2, int(2.8 * s))
        d.line([dx - arm, dy, dx + arm, dy], fill=tc + (255,), width=dw)
        d.line([dx, dy - arm, dx, dy + arm], fill=tc + (255,), width=dw)
        # Right A/B buttons
        br = max(2, int(3.0 * s))
        bx1, by1 = gx0 + int(gw * 0.68), cy - int(u * 0.04)
        bx2, by2 = gx0 + int(gw * 0.78), cy + int(u * 0.06)
        d.ellipse([bx1 - br, by1 - br, bx1 + br, by1 + br], fill=tc + (255,))
        d.ellipse([bx2 - br, by2 - br, bx2 + br, by2 + br], fill=tc + (255,))
    else:
        # Clean rounded glyph circle
        r = int(u * 0.22)
        d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=C_WHITE + (255,), width=r_w)

    return _ss_finish(im, size, size, C_BG_DARK)


def _get_sans_font(px_size: int):
    for p in (r"C:\Windows\Fonts\segoeuil.ttf", r"C:\Windows\Fonts\segoeui.ttf",
              r"C:\Windows\Fonts\arial.ttf", r"C:\Windows\Fonts\calibri.ttf"):
        try:
            return ImageFont.truetype(p, px_size)
        except Exception:
            pass
    return ImageFont.load_default()


def make_clock_glyph(ch: str, w: int, h: int, bg_hint: tuple[int, int, int]) -> Image.Image:
    """Sleek modern Nokia thin geometric sans clock digits (Idle 40x53 & Keylock 25x34)."""
    im, d, s = _ss_new(w, h, (0, 0, 0, 0))
    if ch in (":",):
        r = max(2, w // 5) * s
        cx = (w * s) // 2
        d.ellipse([cx - r, int(h * 0.30 * s) - r, cx + r, int(h * 0.30 * s) + r], fill=C_NOKIA_CYAN + (255,))
        d.ellipse([cx - r, int(h * 0.68 * s) - r, cx + r, int(h * 0.68 * s) + r], fill=C_NOKIA_CYAN + (255,))
        return _ss_finish(im, w, h, bg_hint)
    fsize = int(h * 0.88 * s) if len(ch) == 1 else int(h * 0.42 * s)
    font = _get_sans_font(fsize)
    bbox = d.textbbox((0, 0), ch, font=font)
    tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
    tx = (w * s - tw) // 2 - bbox[0]
    ty = (h * s - th) // 2 - bbox[1]
    col = C_OFFWHITE if len(ch) == 1 else C_MUTED
    d.text((tx, ty), ch, font=font, fill=col + (255,))
    return _ss_finish(im, w, h, bg_hint)


def make_nokia_wallpaper(variant: int) -> Image.Image:
    """240x320 authentic Nokia 3210 4G dark AMOLED geometric-wave wallpaper."""
    im = Image.new("RGB", (240, 320), C_BOOT_BG)
    px = im.load()
    palettes = [
        (parse_hex_rgb(w["base"]), parse_hex_rgb(w["mid"]), parse_hex_rgb(w["hi"]))
        for w in THEME["wallpapers"]
    ]
    c_base, c_mid, c_hi = palettes[variant % len(palettes)]
    # Quantize stepped horizontal bands slightly so ABMR compresses cleanly (< 20 KB!)
    for y in range(320):
        vy = y / 319.0
        wave1 = 0.5 + 0.5 * math.sin(vy * math.pi * 1.4 + variant * 0.9)
        for x in range(240):
            vx = x / 239.0
            d_curve = abs((vy - (0.42 + 0.20 * math.sin(vx * math.pi * 1.3 + variant))))
            glow = max(0.0, 1.0 - d_curve * 2.8) ** 2.1
            d_curve2 = abs((vy - (0.66 - 0.16 * math.cos(vx * math.pi * 1.1 + variant))))
            glow2 = max(0.0, 1.0 - d_curve2 * 3.4) ** 2.3
            t_mid = min(1.0, glow * 0.80 + 0.12 * wave1)
            r = int(c_base[0] * (1 - t_mid) + c_mid[0] * t_mid + c_hi[0] * glow2 * 0.45)
            g = int(c_base[1] * (1 - t_mid) + c_mid[1] * t_mid + c_hi[1] * glow2 * 0.45)
            b = int(c_base[2] * (1 - t_mid) + c_mid[2] * t_mid + c_hi[2] * glow2 * 0.45)
            r = min(255, (r // 12) * 12)
            g = min(255, (g // 8) * 8)
            b = min(255, (b // 12) * 12)
            px[x, y] = (r, g, b)
    return im


def make_boot_logo() -> Image.Image:
    """240x320 dark sleek Nokia startup splash in BMP 0x1003 (kept < 11,694 B)."""
    bl = THEME["boot_logo"]
    im = Image.new("RGB", (240, 320), theme_color(THEME, bl["bg"]))
    d = ImageDraw.Draw(im)
    # Iconic clean geometric Nokia midnight wordmark + cyan accent bar (high RLE16 ratio)
    d.rounded_rectangle(
        [54, 128, 186, 190],
        radius=bl["radius"],
        fill=theme_color(THEME, bl["box_fill"]),
        outline=theme_color(THEME, bl["box_border"]),
        width=2,
    )
    font = _get_sans_font(26)
    txt = bl["text"]
    bb = d.textbbox((0, 0), txt, font=font)
    tx = (240 - (bb[2] - bb[0])) // 2 - bb[0]
    ty = 159 - (bb[3] - bb[1]) // 2 - bb[1]
    d.text((tx, ty), txt, font=font, fill=theme_color(THEME, bl["text_color"]))
    d.rectangle([82, 204, 158, 207], fill=theme_color(THEME, bl["accent_bar"]))
    return im


# ==============================================================================
# mmi_res_240X320.bin Palette + Module sec[0] Repacker
# ==============================================================================

# Verified mod[0] sec[6] (@0x3411d8, 55 slots, 0x40000001 + slot):
COLOR_PATCHES: dict[int, tuple[int, int, int]] = {
    int(slot_k): theme_color(THEME, entry["color"])
    for slot_k, entry in THEME["mmi_res_palette"].items()
}


def build_mod0_replacements() -> dict[int, tuple[int, int, int, bytes]]:
    """Build (w, h, flg, blob) map for mod[0] slots in mmi_res_240X320.bin."""
    rep: dict[int, tuple[int, int, int, bytes]] = {}

    def put_bmp(idx: int, im: Image.Image) -> None:
        w, h = im.size
        rep[idx] = (w, h, 0x001, encode_bmp_1003(im))

    def put_abmr(idx: int, im: Image.Image, max_c: int = 128) -> None:
        w, h = im.size
        rep[idx] = (w, h, 0x316, encode_abmr(im, alpha_thresh=24, max_colors=max_c))

    def put_sabm_solid(idx: int, h: int, rgb: tuple[int, int, int], sflag: int = 2) -> None:
        rep[idx] = (1, h, 0x31A, encode_sabm_solid_1xh(h, rgb, sabm_flag=sflag))

    def put_sabm_abmr(idx: int, im: Image.Image, sflag: int = 8, max_c: int = 64) -> None:
        w, h = im.size
        rep[idx] = (w, h, 0x31A, encode_sabm_abmr(im, sabm_flag=sflag, max_colors=max_c))

    # 1. Core global bars & backgrounds
    put_abmr(411, make_theme_bg(), max_c=32)                      # IMAGE_THEME_BG (240x320)
    put_sabm_abmr(410, make_theme_bg(), sflag=4, max_c=32)        # 240x320 sabm bg
    put_bmp(35, make_title_bar())                                 # IMAGE_TITLE_BAR alt (240x32)
    put_bmp(36, make_title_bar())                                 # IMAGE_TITLE_BAR (240x32)
    put_sabm_solid(33, 18, C_STATUSBAR_BG, sflag=2)              # IMAGE_STATUS_BAR (1x18)
    put_sabm_solid(34, 18, C_STATUSBAR_BG, sflag=2)              # IMAGE_IDLE_STATUS_BAR (1x18)
    put_sabm_solid(37, 72, C_SURFACE, sflag=2)                    # IMAGE_TITLE_BAR2 (1x72)
    put_sabm_solid(345, 45, C_SURFACE, sflag=2)                   # IMAGE_SOFTKEY_BG (1x45)
    put_sabm_solid(383, 32, C_SURFACE, sflag=2)                   # Softkey alt bg (1x32)
    put_sabm_solid(385, 32, C_SURFACE, sflag=2)                   # Softkey alt bg 2 (1x32)
    put_abmr(386, make_solid_abmr_wh(2, 30, C_SURFACE), max_c=8)  # 2x30 dark softkey divider
    put_abmr(387, make_banner_pill(120, 40), max_c=32)            # 120x40 banner/pill (dark card + blue edge)
    for idx in (378, 379, 380):                                   # IMAGE_SOFTKEY_BG_DOWN (1x31)
        put_sabm_solid(idx, 31, C_NOKIA_BLUE, sflag=2)
    put_sabm_solid(30, 144, C_NOKIA_BLUE, sflag=8)                # IMAGE_COMMON_SELECTED_BAR (1x144)
    # Complete PopMenu / PubWin / Dialog 9-slice card family [269..274] & [283]
    put_sabm_abmr(269, make_popwin_card_wh(33, 45, C_CARD, C_NOKIA_BLUE, top_bar=True), sflag=2, max_c=32)
    put_sabm_abmr(270, make_popwin_card_wh(33, 56, C_CARD, C_BORDER), sflag=2, max_c=32)
    put_sabm_abmr(271, make_popwin_card_wh(33, 21, C_SURFACE, C_BORDER), sflag=2, max_c=32)
    put_sabm_abmr(272, make_popwin_card_wh(9, 30, C_CARD_HI, C_BORDER), sflag=2, max_c=24)
    put_sabm_abmr(273, make_popwin_card_wh(9, 30, C_SURFACE, C_BORDER), sflag=2, max_c=24)
    put_sabm_abmr(274, make_popwin_card_wh(9, 30, C_NOKIA_BLUE, C_NOKIA_CYAN), sflag=2, max_c=24)
    put_sabm_abmr(283, make_pubwin_card(), sflag=8, max_c=48)      # IMAGE_PUBWIN_BG (33x65)
    # Scrollbar thumbs & rails [249..253, 262..263]
    put_sabm_abmr(249, make_solid_abmr_wh(11, 8, C_NOKIA_BLUE), sflag=8, max_c=8)
    put_sabm_abmr(250, make_solid_abmr_wh(11, 8, C_SCROLLBAR_INACTIVE), sflag=8, max_c=8)
    put_abmr(252, make_solid_abmr_wh(16, 260, C_SURFACE, C_BORDER), max_c=8)
    put_abmr(253, make_solid_abmr_wh(240, 16, C_SURFACE, C_BORDER), max_c=8)
    put_bmp(263, make_solid_abmr_wh(240, 16, C_SURFACE).convert("RGB"))
    put_sabm_solid(251, 9, C_NOKIA_BLUE, sflag=8)                 # Scrollbar thumb
    put_sabm_solid(262, 9, C_NOKIA_BLUE, sflag=8)                 # Scrollbar thumb 2

    # 2. Keylock & idle dark cards + mainmenu text backdrop & focus squircle
    put_sabm_abmr(164, make_keylock_time_bg(), sflag=2, max_c=32) # IMAGE_IDLE_KEYLOCK_TIME_BG
    put_sabm_abmr(167, make_keylock_tips_bg(), sflag=8, max_c=32) # IMAGE_IDLE_KEYLOCK_TIPS_BG
    put_abmr(188, make_mainmenu_text_bg(), max_c=16)              # IMAGE_MAINMENU_ITEM_TEXT_BG
    put_abmr(217, make_mainmenu_select_ring(60, 60), max_c=32)    # IMAGE_MAINMENU_ICON_SELECT
    put_abmr(394, make_keylock_time_bg().resize((240, 60), Image.Resampling.BILINEAR), max_c=32)
    put_abmr(397, make_keylock_time_bg().resize((240, 76), Image.Resampling.BILINEAR), max_c=32)

    # 3. Battery [52..57] & Signal [107..112] + key status icons
    for k in range(6):
        put_abmr(52 + k, make_battery_icon(k + 1), max_c=32)
        put_abmr(107 + k, make_signal_icon(k + 1), max_c=32)
    put_abmr(93, make_statusbar_badge("msg", 16, 16), max_c=32)
    put_abmr(97, make_statusbar_badge("missed", 14, 16), max_c=32)
    put_abmr(60, make_statusbar_badge("alarm", 14, 16), max_c=32)
    put_abmr(102, make_statusbar_badge("silent", 16, 16), max_c=32)
    put_abmr(103, make_statusbar_badge("vibra", 16, 16), max_c=32)

    # 4. Radio & Checkbox controls ([156..161] 18x18 and [225..238] 24x24)
    put_abmr(156, make_radio_check_icon("radio", True, 18), max_c=32)
    put_abmr(157, make_radio_check_icon("radio", False, 18), max_c=32)
    put_abmr(158, make_radio_check_icon("check", True, 18), max_c=32)
    put_abmr(159, make_radio_check_icon("check", False, 18), max_c=32)
    put_abmr(160, make_radio_check_icon("check", False, 18, disabled=True), max_c=32)
    put_abmr(161, make_radio_check_icon("check", False, 18, disabled=True), max_c=32)
    # 24x24 list radio/check set referenced by MMITHEME_GetListStyle (0x400000e2..0x400000f5 -> idx 225..244)
    for idx in range(225, 245):
        if idx in (225, 227, 229, 232, 234, 236, 239, 241, 243):
            kind = "radio" if idx in (225, 227, 234) else "check"
            put_abmr(idx, make_radio_check_icon(kind, True, 24), max_c=32)
        else:
            kind = "radio" if idx in (226, 228, 235) else "check"
            put_abmr(idx, make_radio_check_icon(kind, False, 24, disabled=(idx >= 238)), max_c=32)

    # 5. Idle big clock digits [120..132] & Keylock clock digits [168..180] + [398..408]
    for d_i in range(10):
        ch = str(d_i)
        put_abmr(120 + d_i, make_clock_glyph(ch, 40, 53, C_BG_DARK), max_c=32)
        im_kl = make_clock_glyph(ch, 25, 34, C_KEYLOCK_CARD_BG)
        enc_kl = encode_abmr(im_kl, alpha_thresh=24, max_colors=32)
        rep[168 + d_i] = (25, 34, 0x316, enc_kl)
        rep[398 + d_i] = (25, 34, 0x316, enc_kl)
    put_abmr(130, make_clock_glyph(":", 16, 53, C_BG_DARK), max_c=24)
    put_abmr(131, make_clock_glyph("AM", 20, 53, C_BG_DARK), max_c=24)
    put_abmr(132, make_clock_glyph("PM", 20, 53, C_BG_DARK), max_c=24)
    im_kl_col = make_clock_glyph(":", 8, 34, C_KEYLOCK_CARD_BG)
    enc_kl_col = encode_abmr(im_kl_col, alpha_thresh=24, max_colors=24)
    rep[178] = (8, 34, 0x316, enc_kl_col)
    rep[408] = (8, 34, 0x316, enc_kl_col)
    put_abmr(179, make_clock_glyph("AM", 36, 18, C_KEYLOCK_CARD_BG), max_c=24)
    put_abmr(180, make_clock_glyph("PM", 36, 18, C_KEYLOCK_CARD_BG), max_c=24)

    # Keylock SMS & Missed Call 32x32 notification glyphs
    put_abmr(165, make_mainmenu_icon("MESSAGE", 32), max_c=48)
    put_abmr(166, make_mainmenu_icon("CL", 32), max_c=48)

    # 6. Main Menu icons (all 9 active 60x60 icons + secondary 48x48 icons)
    mm_slots_60 = {int(k): v for k, v in THEME["mainmenu_icons"]["slots_60"].items()}
    for idx, kind in mm_slots_60.items():
        put_abmr(idx, make_mainmenu_icon(kind, 60), max_c=64)

    mm_slots_48 = {int(k): v for k, v in THEME["mainmenu_icons"]["slots_48"].items()}
    for idx, kind in mm_slots_48.items():
        put_abmr(idx, make_mainmenu_icon(kind, 48), max_c=48)

    return rep


def _repack_mod_sec0(res: bytearray, mod_1based: int, replacements: dict[int, tuple[int, int, int, bytes]]) -> tuple[int, int]:
    """Repack sec[0] images inside a single tres0001 module keeping total sec[0] size exact."""
    tpos = res.find(b"tres0001")
    assert tpos == 0x140
    mrel = struct.unpack_from("<I", res, tpos + 0x10 + mod_1based * 4)[0]
    mbase = tpos + mrel
    sec0_off, cnt, old_sec0_sz, sec1_off = struct.unpack_from("<4I", res, mbase)
    assert sec0_off == 0x60 and sec0_off + old_sec0_sz == sec1_off, (
        f"mod[{mod_1based}] unexpected layout: 0x{sec0_off:x}+0x{old_sec0_sz:x} vs 0x{sec1_off:x}"
    )

    meta_rel = 0x68
    doff_rel = 0x68 + cnt * 12
    data_start = doff_rel + cnt * 4
    old_meta = bytes(res[mbase + meta_rel : mbase + doff_rel])
    old_doffs = struct.unpack_from(f"<{cnt}I", res, mbase + doff_rel)

    new_meta = bytearray(cnt * 12)
    new_doffs = [0] * cnt
    new_blobs = bytearray()
    cur_rel = data_start
    max_rel = sec1_off

    for idx in range(cnt):
        w, h, flg, dsz = struct.unpack_from("<HHII", old_meta, idx * 12)
        old_rel = old_doffs[idx]
        if idx in replacements:
            nw, nh, nflg, blob = replacements[idx]
            new_doffs[idx] = cur_rel
            struct.pack_into("<HHII", new_meta, idx * 12, nw, nh, nflg, len(blob))
            new_blobs.extend(blob)
            cur_rel += len(blob)
            while (cur_rel % 4) != 0:
                new_blobs.append(0)
                cur_rel += 1
        elif old_rel == 0 or dsz == 0:
            new_doffs[idx] = 0
            struct.pack_into("<HHII", new_meta, idx * 12, w, h, flg, dsz)
        else:
            blob = bytes(res[mbase + old_rel : mbase + old_rel + dsz])
            new_doffs[idx] = cur_rel
            struct.pack_into("<HHII", new_meta, idx * 12, w, h, flg, dsz)
            new_blobs.extend(blob)
            cur_rel += len(blob)
            while (cur_rel % 4) != 0:
                new_blobs.append(0)
                cur_rel += 1

    assert cur_rel <= max_rel, (
        f"mod[{mod_1based}] sec[0] overflow: need 0x{cur_rel:x} > max 0x{max_rel:x} (+{cur_rel - max_rel} B)"
    )
    slack = max_rel - cur_rel
    new_blobs.extend(b"\x00" * slack)

    # Write updated sec[0] header, meta, doffs, blobs back into mmi_res
    res[mbase + meta_rel : mbase + doff_rel] = new_meta
    res[mbase + doff_rel : mbase + data_start] = struct.pack(f"<{cnt}I", *new_doffs)
    res[mbase + data_start : mbase + max_rel] = new_blobs
    return cur_rel - data_start, max_rel - data_start


def apply_nokia_theme_to_res(res: bytearray) -> None:
    """Apply Nokia S30+ color palette, UI chrome, icons, wallpapers & splash to mmi_res."""
    orig_len = len(res)

    # 1. Patch 55-entry color palette (mod[0] sec[6] @ 0x3411d8)
    for slot_idx, rgb in COLOR_PATCHES.items():
        off = 0x3411D8 + slot_idx * 8
        c565 = rgb565_from_tuple(rgb)
        struct.pack_into("<I", res, off, c565)

    # 2. Repack mod[0] sec[0] UI chrome & icons
    mod0_rep = build_mod0_replacements()
    used0, cap0 = _repack_mod_sec0(res, 1, mod0_rep)
    print(f"  [NOKIA RES] mod[0] sec[0]: {len(mod0_rep)} slots replaced, {used0:,} / {cap0:,} B ({cap0 - used0:,} B free)")

    # 2b. Repack mod[6] sub-bars (0x4005...) to dark Nokia Blue/Surface (eliminate orange/white bars)
    m6_rep = {
        4: (1, 40, 0x31A, encode_sabm_solid_1xh(40, C_SURFACE, sabm_flag=2)),
        5: (31, 26, 0x31A, encode_sabm_abmr(make_popwin_card_wh(31, 26, C_NOKIA_BLUE, C_NOKIA_CYAN), sabm_flag=2, max_colors=24)),
        6: (11, 26, 0x31A, encode_sabm_abmr(make_popwin_card_wh(11, 26, C_NOKIA_BLUE, C_NOKIA_CYAN), sabm_flag=2, max_colors=24)),
        8: (12, 20, 0x31A, encode_sabm_abmr(make_solid_abmr_wh(12, 20, C_CARD_HI, C_BORDER), sabm_flag=2, max_colors=16)),
        9: (1, 36, 0x31A, encode_sabm_solid_1xh(36, C_SURFACE, sabm_flag=2)),
        11: (11, 28, 0x31A, encode_sabm_abmr(make_solid_abmr_wh(11, 28, C_CARD, C_BORDER), sabm_flag=2, max_colors=16)),
        12: (11, 28, 0x31A, encode_sabm_abmr(make_solid_abmr_wh(11, 28, C_CARD_HI, C_BORDER), sabm_flag=2, max_colors=16)),
    }
    used6, cap6 = _repack_mod_sec0(res, 6, m6_rep)
    print(f"  [NOKIA RES] mod[6] sec[0]: {len(m6_rep)} bars replaced, {used6:,} / {cap6:,} B")

    # 2c. Repack mod[24] Calendar orange focus frame (0x40170005, 0x4017000c) -> Nokia Blue frame
    im_cal_f = Image.new("RGBA", (46, 45), (0, 0, 0, 0))
    d_cf = ImageDraw.Draw(im_cal_f)
    d_cf.rounded_rectangle(
        [1, 1, 44, 43],
        radius=_RADII["calendar_focus"],
        fill=C_SELECT_RING_FILL + (255,),
        outline=C_NOKIA_CYAN + (255,),
        width=2,
    )
    m24_rep = {
        4: (33, 40, 0x316, encode_abmr(make_solid_abmr_wh(33, 40, C_NOKIA_BLUE, C_NOKIA_CYAN), alpha_thresh=16, max_colors=8)),
        11: (46, 45, 0x316, encode_abmr(im_cal_f, alpha_thresh=32, max_colors=8)),
    }
    used24, cap24 = _repack_mod_sec0(res, 24, m24_rep)
    print(f"  [NOKIA RES] mod[24] sec[0]: {len(m24_rep)} calendar highlights -> Nokia Blue, {used24:,} / {cap24:,} B")

    # 3. Repack mod[42] (4 dark AMOLED Nokia wallpapers 240x320 via compact ABMR)
    wp_rep = {}
    for wi in range(len(THEME["wallpapers"])):
        wp_abmr = encode_abmr(make_nokia_wallpaper(wi).convert("RGBA"), alpha_thresh=0, max_colors=36)
        wp_rep[wi] = (240, 320, 0x316, wp_abmr)
    used42, cap42 = _repack_mod_sec0(res, 42, wp_rep)
    print(f"  [NOKIA RES] mod[42] wallpapers: {len(wp_rep)}/{len(wp_rep)} replaced, {used42:,} / {cap42:,} B ({cap42 - used42:,} B free)")

    # 4. Replace boot logo @0xb08234 (max 0x2dae = 11,694 B)
    logo_off, logo_max = struct.unpack_from("<II", res, 0x120)
    assert logo_off == 0xB08234 and logo_max == 0x2DAE
    logo_bmp = encode_bmp_1003(make_boot_logo())
    assert len(logo_bmp) <= logo_max, f"Boot logo too big: {len(logo_bmp)} > {logo_max}"
    res[logo_off : logo_off + logo_max] = logo_bmp + b"\x00" * (logo_max - len(logo_bmp))
    struct.pack_into("<I", res, 0x124, len(logo_bmp))
    print(f"  [NOKIA RES] boot logo: {len(logo_bmp):,} / {logo_max:,} B")

    assert len(res) == orig_len, "mmi_res length changed unexpectedly"


def apply_fox_new_app_icons_to_res(res: bytearray) -> None:
    """Injects 60x60 MainMenu icons for Calendario Hebreo (189), Zmanim (196), Lector (205),
    and Juegos (206) into FOX_S30's mmi_res_240X320.bin while preserving exact file size."""
    orig_len = len(res)
    assert orig_len == 11598348, f"Unexpected mmi_res length: {orig_len}"
    specs = [
        (189, "HEBCAL", "Calendario Hebreo"),
        (196, "ZMANIM", "Zmanim"),
        (205, "READER", "Lector"),
        (206, "GAMES",  "Juegos"),
    ]
    reps: dict[int, tuple[int, int, int, bytes]] = {}
    for slot, kind, label in specs:
        col_hex = THEME["mainmenu_icons"]["themes"].get(kind, {}).get("top", "#1080F8")
        im = make_mainmenu_icon(kind, size=60)
        enc = encode_abmr(im, alpha_thresh=16, max_colors=32)
        reps[slot] = (60, 60, 0x0316, enc)
        print(f"  [FOX_S30+ ICON] mod[1] slot[{slot}] {label} ({kind}, {col_hex}): 60x60, {len(enc)} B")
    used1, cap1 = _repack_mod_sec0(res, 1, reps)
    print(f"  [FOX_S30+ RES] mod[1] sec[0]: +{len(specs)} icons, {used1:,} / {cap1:,} B")
    assert len(res) == orig_len, "mmi_res length changed unexpectedly"


def main() -> int:
    ap = argparse.ArgumentParser(description="Nokia S30+ theme generator & C header compiler")
    ap.add_argument("--gen-header", action="store_true", help="Generate include/sms_v2_theme_gen.h from theme_nokia.json")
    args = ap.parse_args()
    if args.gen_header:
        out = generate_c_theme_header()
        print(f"Generated {out}")
        return 0
    ap.print_help()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
