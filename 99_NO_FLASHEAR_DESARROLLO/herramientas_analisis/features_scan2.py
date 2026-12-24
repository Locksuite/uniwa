"""Segunda pasada: lector de e-books, tabla del menu principal, estadisticas de hebreo/nikud, formato de textos.
Solo lectura. Uso: python -I features_scan2.py"""
import sys, os, re, struct, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fwlib
from fwlib import *

u5 = Img('u5'); u9 = Img('u9'); r5 = Img('r5', 0); r9 = Img('r9', 0)


def ascii_strings(buf, minlen=4):
    for m in re.finditer(rb'[\x20-\x7e]{%d,160}' % minlen, buf):
        yield m.start(), m.group(0).decode('latin1')


def utf16_strings(buf, minlen=4):
    for m in re.finditer(rb'(?:[\x20-\x7e]\x00){%d,100}' % minlen, buf):
        yield m.start(), m.group(0).decode('utf-16le', 'replace')


print('=' * 100)
print('1) E-BOOK: rutas/archivos y codificaciones (imagen de usuario + recursos)')
rx_path = re.compile(r'ebook', re.I)
seen = collections.OrderedDict()
for im, nm in ((u5, 'user'), (r5, 'res')):
    for gen in (ascii_strings, utf16_strings):
        for off, s in gen(im.d):
            if rx_path.search(s) and re.search(r'[\\/:.]', s) and not s.startswith('ebook_time') and s not in seen:
                seen[s] = (nm, im.base + off)
for s, (nm, va) in list(seen.items())[:30]:
    print('   [%s] 0x%08x %s' % (nm, va, s[:100]))
print('   -- codificaciones / charset en recursos (ingles) --')
seen2 = collections.OrderedDict()
rx_enc = re.compile(r'utf-?8|unicode|gb2312|gbk|big5|ucs-?2|encod|charset|code ?(type|format)', re.I)
for gen in (ascii_strings, utf16_strings):
    for off, s in gen(r5.d):
        if rx_enc.search(s) and s not in seen2 and len(s) < 60:
            seen2[s] = off
for s, off in list(seen2.items())[:25]:
    print('   [res] 0x%08x %s' % (off, s))

print('=' * 100)
print('2) TABLA DE SALTOS DEL MENU PRINCIPAL (thunks b.w desde 0x883E53AC): destino y modulo cercano')
def module_near(img, va):
    o = va - img.base
    after = re.search(rb'([A-Za-z0-9_]{3,40}\.c)\x00', img.d[o:o + 0x3000])
    before = None
    for m in re.finditer(rb'([A-Za-z0-9_]{3,40}\.c)\x00', img.d[max(0, o - 0x3000):o]):
        before = m.group(1).decode()
    return (before or '?'), (after.group(1).decode() if after else '?')
va = 0x883E53A8
for i in range(0, 24):
    a = va + 4 * i
    hw1 = u5.u16(a); hw2 = u5.u16(a + 2)
    if (hw1 & 0xF800) == 0xF000 and (hw2 & 0xD000) == 0x9000:
        S = (hw1 >> 10) & 1; J1 = (hw2 >> 13) & 1; J2 = (hw2 >> 11) & 1
        I1 = (~(J1 ^ S)) & 1; I2 = (~(J2 ^ S)) & 1
        val = (S << 24) | (I1 << 23) | (I2 << 22) | ((hw1 & 0x3FF) << 12) | ((hw2 & 0x7FF) << 1)
        if S:
            val -= 1 << 25
        tgt = a + 4 + val
        b4, af = module_near(u5, tgt)
        print('   0x%08x  b.w -> 0x%08x   modulo antes=%-26s despues=%s' % (a, tgt, b4, af))
    else:
        print('   0x%08x  (no es b.w: %04x %04x)' % (a, hw1, hw2))

print('=' * 100)
print('3) ESTADISTICAS DE HEBREO: letras y nikud, UTF-16 y UTF-8, bloques contiguos grandes')
RX16 = re.compile(rb'(?:[\xd0-\xea]\x05|[\xb0-\xc7\xbe]\x05|[ \n\r.,:;()\-]\x00){40,}')
RX8 = re.compile(rb'(?:\xd7[\x90-\xaa]|\xd6[\xb0-\xbf]|\xd7[\x80-\x87]|[ \n\r.,:;()\-]){40,}')
for nm, im in (('stock user', u5), ('V09 user', u9), ('stock res', r5), ('V09 res', r9)):
    d = im.d
    n16 = sum(len(m.group(0)) for m in RX16.finditer(d))
    n8 = sum(len(m.group(0)) for m in RX8.finditer(d))
    big16 = sorted(((len(m.group(0)), im.base + m.start()) for m in RX16.finditer(d)), reverse=True)[:3]
    big8 = sorted(((len(m.group(0)), im.base + m.start()) for m in RX8.finditer(d)), reverse=True)[:3]
    # nikud code units
    nik16 = 0
    for par in (0, 1):
        a = np.frombuffer(d[par:par + ((len(d) - par) // 2) * 2], dtype='<u2')
        nik16 = max(nik16, int(((a >= 0x05B0) & (a <= 0x05C7)).sum()))
    nik8 = len(re.findall(rb'\xd6[\xb0-\xbf]|\xd7[\x80-\x87]', d))
    print('   %-11s utf16-hebreo(bloques>=40ch)=%8d B | utf8-hebreo=%8d B | nikud utf16=%6d utf8=%6d' % (nm, n16, n8, nik16, nik8))
    print('        mayores bloques utf16 (bytes, VA/off):', [(s, hex(v)) for s, v in big16])
    print('        mayores bloques utf8  (bytes, VA/off):', [(s, hex(v)) for s, v in big8])

print('=' * 100)
print('4) FORMATO DE TEXTOS EN RECURSOS: contexto de etiquetas de menu (UTF-16) en espanol/ingles')
for word in ('Navegador', 'Juegos', 'Calendario', 'Mensajes', 'Browser', 'Games', 'Calendar'):
    pat = word.encode('utf-16le')
    hits = [m.start() for m in re.finditer(re.escape(pat), r5.d)]
    print('   %-11s: %d apariciones; primeras:' % (word, len(hits)))
    for o in hits[:3]:
        pre = r5.d[max(0, o - 12):o]
        post = r5.d[o + len(pat):o + len(pat) + 8]
        full = r5.wstr(o, 40)
        print('        @0x%07x  antes=%s  texto=%r  despues=%s' % (o, pre.hex(' '), full, post.hex(' ')))
