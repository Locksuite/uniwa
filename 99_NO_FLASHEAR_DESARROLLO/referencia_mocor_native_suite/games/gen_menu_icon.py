"""Main-menu icon for "משחקים", in the firmware's own "sabm" image format.

Format (used by the image override table): b"sabm", 01 01 00 00,
width/height as big-endian u16, then width*height BGRA pixels.
Style: the existing 60x60 main-menu icon (blue rounded tile, gloss) with its white
glyph removed and a white game-pad drawn instead, so Games looks like a native icon.
Input: path to a base .pac (argv[1]) and source icon VA (argv[2], hex). Output: menu_icon.sabm (+ menu_icon.png preview).
"""
import os, struct, sys
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
PAC = sys.argv[1] if len(sys.argv) > 1 else sys.exit("usage: gen_menu_icon.py <base.pac> <src_va_hex>")
SRC_VA = int(sys.argv[2], 16) if len(sys.argv) > 2 else sys.exit("usage: gen_menu_icon.py <base.pac> <src_va_hex>")
USERIMG_OFF, BASE_VA, W = 966872, 0x88000000, 60


def main():
    raw = open(PAC, "rb").read()
    o = USERIMG_OFF + SRC_VA - BASE_VA
    hdr = raw[o:o + 12]
    if hdr[:8] != b"sabm\x01\x01\x00\x00" or struct.unpack(">HH", hdr[8:12]) != (W, W):
        sys.exit(f"reference icon not found at {SRC_VA:#x}")
    px = raw[o + 12:o + 12 + W * W * 4]
    bg = [[list(px[(y * W + x) * 4:(y * W + x) * 4 + 4]) for x in range(W)] for y in range(W)]   # B,G,R,A

    # 1. erase the old white glyph: inside the tile, a near-white pixel is replaced by the
    #    row's background interpolated between the nearest non-glyph pixels left and right
    #    (the whole central area is rebuilt from the tile background left and right of the
    #    glyph, so no anti-aliased remnant of the old glyph survives)
    for y in range(5, 56):
        row = bg[y]
        l, r = row[11], row[48]
        for k in range(12, 48):
            t = (k - 11) / 37
            row[k] = [round(l[i] * (1 - t) + r[i] * t) for i in range(3)] + [row[k][3]]

    # 2. white game-pad, drawn 8x and downsampled (anti-aliased mask)
    S = 8
    m = Image.new("L", (W * S, W * S), 0)
    d = ImageDraw.Draw(m)
    s = lambda v: int(v * S)
    d.rounded_rectangle([s(12), s(21), s(48), s(38)], radius=s(8), fill=255)       # body
    d.ellipse([s(10), s(26), s(25), s(45)], fill=255)                             # left grip
    d.ellipse([s(35), s(26), s(50), s(45)], fill=255)                             # right grip
    d.rectangle([s(16.5), s(25), s(19.5), s(34)], fill=0)                         # D-pad (holes)
    d.rectangle([s(13.5), s(28), s(22.5), s(31)], fill=0)
    for cx, cy in ((42, 26.5), (42, 33), (38.7, 29.7), (45.3, 29.7)):              # A B X Y
        d.ellipse([s(cx - 1.8), s(cy - 1.8), s(cx + 1.8), s(cy + 1.8)], fill=0)
    d.rounded_rectangle([s(27), s(28.5), s(33), s(30.5)], radius=s(1), fill=0)      # select/start
    mask = m.resize((W, W), Image.LANCZOS)

    out = bytearray(b"sabm\x01\x01\x00\x00" + struct.pack(">HH", W, W))
    prev = Image.new("RGBA", (W, W))
    for y in range(W):
        for x in range(W):
            b, g, r, a = bg[y][x]
            k = mask.getpixel((x, y)) / 255 if a else 0
            # soft shadow under the pad (1 px down) keeps it readable on the gloss
            sh = mask.getpixel((x, y - 1)) / 255 * 0.25 if y and a and not k else 0
            r, g, b = (round(c * (1 - k) * (1 - sh) + 255 * k) for c in (r, g, b))
            out += bytes((b, g, r, a))
            prev.putpixel((x, y), (r, g, b, a))
    open(os.path.join(HERE, "menu_icon.sabm"), "wb").write(out)
    prev.resize((240, 240), Image.NEAREST).save(os.path.join(HERE, "menu_icon.png"))
    print("menu_icon.sabm", len(out), "bytes")


if __name__ == "__main__":
    main()
