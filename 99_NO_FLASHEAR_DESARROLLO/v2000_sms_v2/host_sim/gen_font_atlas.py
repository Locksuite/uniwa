"""Genera font_atlas.bin (glifos antialiasados 8 bit) para el simulador host.

Solo aproxima la fuente del telefono (Inter/DejaVu en vez de la fuente de mmi_res):
los anchos de texto y saltos de linea pueden variar unos pixeles respecto al equipo.
Requiere ImageMagick (`convert`). Formato:
  'HFN1' u32 n_sizes | por tamano: u16 px, u16 alto, u16 n_glifos,
  luego n_glifos x (u16 codepoint, u8 ancho, u8 avance) y los pixeles (alto x ancho).
"""
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SIZES = [10, 11, 12, 13, 14, 15, 16]
FONTS = ["/usr/share/fonts/opentype/inter/Inter-Medium.otf",
         "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"]
CPS = list(range(0x20, 0x7F)) + list(range(0xA0, 0x100)) + [0x20AC] + list(range(0x5D0, 0x5EB))


def render(font, px, ch):
    txt = ch if ch not in ("\\", "@", "%") else "\\" + ch
    if ch == " ":
        txt = "\u00a0"
    out = subprocess.run(["convert", "-background", "black", "-fill", "white", "-font", font,
                          "-density", "72", "-pointsize", str(px), f"label:{txt}", "-depth", "8", "pgm:-"],
                         capture_output=True, check=True).stdout
    parts = out.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3][: w * h]


def main():
    font = next((f for f in FONTS if Path(f).is_file()), None)
    heb = FONTS[1] if Path(FONTS[1]).is_file() else font
    if not font:
        print("No hay fuente disponible", file=sys.stderr)
        return 1
    blob = bytearray(b"HFN1" + struct.pack("<I", len(SIZES)))
    for px in SIZES:
        glyphs = []
        h_ref = None
        for cp in CPS:
            f = heb if 0x5D0 <= cp <= 0x5EA else font
            w, h, pix = render(f, px, chr(cp))
            h_ref = h_ref or h
            if h != h_ref:  # normalizar alto (recorta/rellena abajo)
                rows = [pix[i * w:(i + 1) * w] for i in range(h)]
                rows = (rows + [bytes(w)] * h_ref)[:h_ref]
                pix = b"".join(rows)
            w = min(w, 255)
            glyphs.append((cp, w, pix))
        blob += struct.pack("<HHH", px, h_ref, len(glyphs))
        for cp, w, _ in glyphs:
            blob += struct.pack("<HBB", cp, w, w)
        for _, w, pix in glyphs:
            blob += pix
        print(f"  {px}px: alto {h_ref}, {len(glyphs)} glifos")
    (HERE / "font_atlas.bin").write_bytes(bytes(blob))
    print(f"font_atlas.bin: {len(blob)} B")
    return 0


if __name__ == "__main__":
    sys.exit(main())
